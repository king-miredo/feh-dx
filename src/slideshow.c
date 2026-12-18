/* slideshow.c

Copyright (C) 1999-2003 Tom Gilbert.
Copyright (C) 2010-2024 Birte Kristina Friesel.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to
deal in the Software without restriction, including without limitation the
rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
sell copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies of the Software and its documentation and acknowledgment shall be
given in the documentation and software packages that this Software was
used.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
THE AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

*/

#include "feh.h"
#include "filelist.h"
#include "imagecache.h"
#include "load_job.h"
#include "thumbnail.h"
#include "timers.h"
#include "winwidget.h"
#include "options.h"
#include "signals.h"

static gib_list *preview_temp_node = NULL;
static int start_at_preview_pending = 0;
static double scan_preview_at = 0.0;

static gib_list *slideshow_resolve_start_at(gib_list * list)
{
	gib_list *l;

	if (!opt.start_list_at)
		return NULL;

	/*
	 * In theory, --start-at FILENAME is simple: Look for a file called
	 * FILENAME, start the filelist there, done.
	 *
	 * In practice, there are cases where this isn't sufficient. For instance,
	 * a user running 'feh --start-at hello.jpg /tmp' will expect feh to start
	 * at /tmp/hello.jpg, as if they had used
	 * 'feh --start-at /tmp/hello.jpg /tmp'. Similarly, XDG Desktop files
	 * may lead to the invocation 'feh --start-at /tmp/hello.jpg .' in /tmp,
	 * expecting the behaviour of 'feh --start-at ./hello.jpg .'.
	 *
	 * Since a good user experience is not about being technically correct, but
	 * about delivering the expected behaviour, we do some fuzzy matching
	 * here. In the worst case, this will cause --start-at to start at the
	 * wrong file.
	 */

	// Try finding an exact filename match first
	for (l = list; l && opt.start_list_at; l = l->next) {
		if (!strcmp(opt.start_list_at, FEH_FILE(l->data)->filename)) {
			free(opt.start_list_at);
			opt.start_list_at = NULL;
			return l;
		}
	}

	/*
	 * If it didn't work (opt.start_list_at is still set): Fall back to
	 * comparing just the filenames without directory prefixes. This may lead
	 * to false positives, but for now that's just the way it is.
	 */
	if (opt.start_list_at) {
		char *current_filename;
		char *start_at_filename = strrchr(opt.start_list_at, '/');
		if (start_at_filename) {
			start_at_filename++; // We only care about the part after the '/'
		} else {
			start_at_filename = opt.start_list_at;
		}
		for (l = list; l && opt.start_list_at; l = l->next) {
			current_filename = strrchr(FEH_FILE(l->data)->filename, '/');
			if (current_filename) {
				current_filename++; // We only care about the part after the '/'
			} else {
				current_filename = FEH_FILE(l->data)->filename;
			}
			if (!strcmp(start_at_filename, current_filename)) {
				free(opt.start_list_at);
				opt.start_list_at = NULL;
				return l;
			}
		}
	}

	// If that didn't work either, we're out of luck.
	if (opt.start_list_at)
		eprintf("--start-at %s: File not found in filelist",
				opt.start_list_at);

	return NULL;
}

enum slideshow_load_reason {
	LOAD_REASON_INITIAL,
	LOAD_REASON_NAV,
	LOAD_REASON_PREVIEW,
	LOAD_REASON_START_AT_PREVIEW,
	LOAD_REASON_RELOAD
};

/* Do not cancel a load until it has had this long to finish, so a quick
 * load can still flash by while the user holds down a navigation key. */
#define LOAD_CANCEL_GRACE 0.05
#define MAX_SKIPPED_SHOWN 3

static winwidget load_window = NULL;
static gib_list *load_target = NULL;
static int load_reason = LOAD_REASON_NAV;
static int load_step = FORWARD;
static int load_render = 1;
static int load_scan_complete_pending = 0;
static int load_preload_dir = -1;
static gib_list *load_standin = NULL;
static char *load_last_status = NULL;
static char *load_last_title = NULL;

/* A navigation requested while the current load is still in its grace period. */
static gib_list *load_pending_target = NULL;
static int load_pending_reason = LOAD_REASON_NAV;
static int load_pending_render = 1;
static int load_pending_step = FORWARD;
static int load_pending_preload_dir = -1;

/* Files whose loads were abandoned before they could be displayed. */
static char *skipped_names[MAX_SKIPPED_SHOWN];
static int skipped_shown = 0;
static int skipped_total = 0;

/* feh-dx: background preload of the next image in the current direction. */
static load_job *preload_job = NULL;
static gib_list *preload_target = NULL;
static winwidget preload_window = NULL;

/* feh-dx: background filelist rescan used by --reload in slideshow mode. */
static int reload_scan_pending = 0;
static winwidget reload_scan_window = NULL;
static char *reload_scan_name = NULL;

static void cb_scan_complete(winwidget w);
static void cb_load_poll(void *data);
static void cb_load_grace(void *data);
static void cb_skip_notice_clear(void *data);
static void slideshow_finish_load(winwidget w, load_job_state state);
static void slideshow_start_load_full(winwidget w, gib_list * node,
		int reason, int render, int step, int preload_dir);
static void slideshow_show_placeholder(winwidget w, gib_list * node,
		Imlib_Image im);
static void cb_preload_start(void *data);
static void cb_preload_poll(void *data);
static void cb_reload_scan_poll(void *data);
static void slideshow_start_reload_scan(winwidget w);
static void slideshow_try_preview(winwidget w);
static void slideshow_preload_schedule(winwidget w, gib_list * from, int dir);
static void slideshow_preload_cancel_internal(void);
static void slideshow_install(winwidget w, gib_list * node, Imlib_Image im,
		feh_anim * anim, int from_cache, int preload_dir);
static void slideshow_handle_failure(winwidget w, gib_list * node, int reason,
		int render, int step, int preload_dir);

static void slideshow_free_preview_temp(void)
{
	if (!preview_temp_node)
		return;
	if (preview_temp_node->data)
		feh_file_free(FEH_FILE(preview_temp_node->data));
	preview_temp_node->data = NULL;
	gib_list_free(preview_temp_node);
	preview_temp_node = NULL;
}

static void slideshow_free_standin(gib_list * node)
{
	if (!node)
		return;
	if (node->data)
		feh_file_free(FEH_FILE(node->data));
	node->data = NULL;
	gib_list_free(node);
}

static void slideshow_reset_load_status(void)
{
	free(load_last_status);
	free(load_last_title);
	load_last_status = NULL;
	load_last_title = NULL;
}

static void slideshow_skip_reset(void)
{
	int i;

	for (i = 0; i < skipped_shown; i++) {
		free(skipped_names[i]);
		skipped_names[i] = NULL;
	}
	skipped_shown = 0;
	skipped_total = 0;
}

static void slideshow_skip_store(const char *name)
{
	if (!name || !*name)
		return;

	if (skipped_shown > 0 && !strcmp(skipped_names[skipped_shown - 1], name))
		return;

	if (skipped_shown < MAX_SKIPPED_SHOWN) {
		skipped_names[skipped_shown++] = estrdup((char *) name);
	} else {
		free(skipped_names[0]);
		memmove(&skipped_names[0], &skipped_names[1],
				sizeof(skipped_names[0]) * (MAX_SKIPPED_SHOWN - 1));
		skipped_names[MAX_SKIPPED_SHOWN - 1] = estrdup((char *) name);
	}
	skipped_total++;
}

static void slideshow_skip_record_node(gib_list * node)
{
	feh_file *file;
	const char *name;

	if (!node || !node->data)
		return;
	file = FEH_FILE(node->data);
	if (!file)
		return;
	name = file->name ? file->name : file->filename;
	if (name) {
		const char *base = strrchr(name, '/');

		slideshow_skip_store(base ? base + 1 : name);
	}
}

static void slideshow_skip_format(char *buf, size_t len)
{
	size_t used;
	int i;

	if (!buf || !len)
		return;
	buf[0] = '\0';
	if (skipped_total <= 0)
		return;

	if (skipped_total > skipped_shown)
		used = snprintf(buf, len, "Skipped %d: ...", skipped_total);
	else
		used = snprintf(buf, len, "Skipped: ");
	if (used >= len)
		return;

	for (i = 0; i < skipped_shown; i++) {
		used += snprintf(buf + used, len - used, "%s%s",
				(i ? ", " : ""), skipped_names[i]);
		if (used >= len)
			break;
	}
}

static void slideshow_clear_pending(void)
{
	load_pending_target = NULL;
	load_pending_reason = LOAD_REASON_NAV;
	load_pending_render = 1;
	load_pending_step = FORWARD;
	load_pending_preload_dir = -1;
	feh_remove_timer_by_name("LOAD_GRACE");
}

static void cb_skip_notice_clear(void *data)
{
	winwidget w = (winwidget) data;

	if (!w || w->load_job)
		return;
	if (w->status_text && !strncmp(w->status_text, "Skipped", 7))
		winwidget_set_status(w, NULL);
}

static void slideshow_skip_notice_install(winwidget w)
{
	char skip[PATH_MAX + 128];

	slideshow_skip_format(skip, sizeof(skip));
	if (skip[0]) {
		winwidget_set_status(w, skip);
		feh_add_timer(cb_skip_notice_clear, w, 1.0, "SKIP_NOTICE");
		slideshow_skip_reset();
	} else {
		winwidget_set_status(w, NULL);
	}
}

static void slideshow_add_timers(winwidget w)
{
	if (opt.slideshow_delay > 0.0)
		feh_add_timer(cb_slide_timer, w, opt.slideshow_delay, "SLIDE_CHANGE");
	if (opt.reload > 0)
		feh_add_unique_timer(cb_reload_timer, w, opt.reload);
	return;
}

static int slideshow_is_thumb_viewer(winwidget w)
{
	return w && (w->thumb_viewer
			|| w->type == WIN_TYPE_THUMBNAIL_VIEWER);
}

static void slideshow_update_load_status(winwidget w, int force)
{
	load_job *job;
	gib_list *node;
	gib_list *pos_node;
	char detail[PATH_MAX * 2 + 256];
	char title[PATH_MAX * 2 + 256];
	char skip[PATH_MAX + 128];
	char state[64];
	const char *name;
	const char *default_title = PACKAGE " [%u of %l] - %f";
	double elapsed;
	int phase, percent;
	long long done, total;

	if (!w || !(job = w->load_job))
		return;

	node = load_pending_target ? load_pending_target : load_target;
	elapsed = load_job_elapsed(job);
	name = (node && node->data) ? FEH_FILE(node->data)->name : load_job_name(job);
	phase = load_job_phase(job);
	percent = load_job_percent(job);
	done = load_job_done(job);
	total = load_job_total(job);

	/* Keep fast local loads quiet and flicker-free unless there is a
	 * pending navigation or skipped-file feedback to show. */
	if (!force && w->im && elapsed < 0.2 && !load_pending_target
			&& !skipped_total)
		return;

	if (load_pending_target) {
		snprintf(detail, sizeof(detail), "Loading %s...", name);
	} else if (phase == FEH_LOAD_PHASE_READ && total > 0) {
		if (total >= 1024 * 1024)
			snprintf(detail, sizeof(detail),
					"Loading %s... %.1f / %.1f MB (%d%%)",
					name, (double) done / (1024.0 * 1024.0),
					(double) total / (1024.0 * 1024.0), percent);
		else
			snprintf(detail, sizeof(detail),
					"Loading %s... %lld / %lld KB (%d%%)",
					name, done / 1024, total / 1024, percent);
	} else if (phase == FEH_LOAD_PHASE_DECODE) {
		if (percent >= 0)
			snprintf(detail, sizeof(detail), "Decoding %s... %d%%",
					name, percent);
		else
			snprintf(detail, sizeof(detail), "Decoding %s... %.1fs",
					name, elapsed);
	} else if (done > 0) {
		snprintf(detail, sizeof(detail), "Loading %s... %.1f MB, %.1fs",
				name, (double) done / (1024.0 * 1024.0), elapsed);
	} else {
		snprintf(detail, sizeof(detail), "Loading %s... %.1fs",
				name, elapsed);
	}

	slideshow_skip_format(skip, sizeof(skip));
	if (skip[0]) {
		size_t used = strlen(detail);

		if (used + 3 < sizeof(detail))
			snprintf(detail + used, sizeof(detail) - used, " | %s", skip);
	}

	if (!load_last_status || strcmp(load_last_status, detail)) {
		free(load_last_status);
		load_last_status = estrdup(detail);
		winwidget_set_status(w, detail);
	}

	if (load_pending_target)
		snprintf(state, sizeof(state), "loading...");
	else if (phase == FEH_LOAD_PHASE_READ && total > 0)
		snprintf(state, sizeof(state), "loading %d%%", percent);
	else if (phase == FEH_LOAD_PHASE_DECODE && percent >= 0)
		snprintf(state, sizeof(state), "decoding %d%%", percent);
	else if (phase == FEH_LOAD_PHASE_DECODE)
		snprintf(state, sizeof(state), "decoding...");
	else
		snprintf(state, sizeof(state), "loading...");

	pos_node = (node && node->data)
		? gib_list_find_by_data(filelist, node->data) : NULL;
	{
		char *base_title = NULL;
		char *title_fmt = (slideshow_is_thumb_viewer(w)
				&& opt.thumb_title) ? opt.thumb_title : opt.title;

		if (node && node->data && pos_node == node) {
			if (title_fmt && strcmp(title_fmt, default_title) != 0) {
				base_title = feh_printf(title_fmt, FEH_FILE(node->data), w, 0);
			} else {
				char tmp[PATH_MAX + 64];

				snprintf(tmp, sizeof(tmp), "%s [%d of %d] - %s",
						PACKAGE, gib_list_num(filelist, node) + 1,
						gib_list_length(filelist), name);
				base_title = estrdup(tmp);
			}
		} else if (node && node->data) {
			if (title_fmt && strcmp(title_fmt, default_title) != 0) {
				base_title = feh_printf(title_fmt, FEH_FILE(node->data), w, 0);
			} else {
				char tmp[PATH_MAX + 64];

				snprintf(tmp, sizeof(tmp), "%s - %s", PACKAGE, name);
				base_title = estrdup(tmp);
			}
		} else {
			base_title = estrdup(PACKAGE);
		}

		if (skipped_total > 0)
			snprintf(title, sizeof(title), "%s (%s, %d skipped)",
					base_title, state, skipped_total);
		else
			snprintf(title, sizeof(title), "%s (%s)", base_title, state);
		free(base_title);
	}

	if (!load_last_title || strcmp(load_last_title, title)) {
		free(load_last_title);
		load_last_title = estrdup(title);
		winwidget_rename(w, title);
	}
}

static void slideshow_preload_cancel_internal(void)
{
	if (preload_job) {
		load_job_cancel(preload_job);
		load_job_free(preload_job);
		preload_job = NULL;
	}
	feh_remove_timer_by_name("PRELOAD_START");
	feh_remove_timer_by_name("PRELOAD_POLL");
	preload_target = NULL;
	preload_window = NULL;
}

void slideshow_preload_cancel(void)
{
	slideshow_preload_cancel_internal();
}

static gib_list *slideshow_preload_neighbor(gib_list * node, int dir)
{
	if (!node || !filelist)
		return NULL;

	if (dir == BACK) {
		if (node->prev)
			return node->prev;
		if (opt.on_last_slide == ON_LAST_SLIDE_RESUME)
			return gib_list_last(filelist);
		return NULL;
	}

	if (node->next)
		return node->next;
	if (opt.on_last_slide == ON_LAST_SLIDE_RESUME)
		return filelist;
	return NULL;
}

static void slideshow_preload_schedule(winwidget w, gib_list * from, int dir)
{
	gib_list *target;

	slideshow_preload_cancel_internal();

	if (!opt.preload_next || !opt.slideshow || opt.mode != MODE_NORMAL)
		return;
	if (!w || w->type != WIN_TYPE_SLIDESHOW || w->load_job || !w->visible)
		return;
	if (feh_scan_pending() || filelist_len < 2 || !from || !from->data)
		return;
	if (feh_image_cache_limit() == 0)
		return;
	if (gib_list_find_by_data(filelist, from->data) != from)
		return;

	target = slideshow_preload_neighbor(from, dir);
	if (!target || target == from || !target->data)
		return;
	if (feh_image_cache_has(FEH_FILE(target->data)->filename))
		return;

	preload_window = w;
	preload_target = target;
	/* Give key-repeat navigation a moment to settle before forking a
	 * decoder for an image the user may already have skipped past. */
	feh_add_timer(cb_preload_start, w, 0.05, "PRELOAD_START");
}

void slideshow_preload_refresh(winwidget w)
{
	gib_list *from = NULL;

	if (!w)
		return;

	if (current_file && current_file->data)
		from = current_file;
	else if (w->file && w->file->data)
		from = w->file;

	slideshow_preload_schedule(w, from, FORWARD);
}

static void cb_preload_start(void *data)
{
	winwidget w = (winwidget) data;
	gib_list *target = preload_target;

	if (!w || w != preload_window || preload_job)
		return;

	if (!target || !target->data
			|| gib_list_find_by_data(filelist, target->data) != target
			|| !opt.preload_next || !opt.slideshow
			|| opt.mode != MODE_NORMAL || w->type != WIN_TYPE_SLIDESHOW
			|| w->load_job || feh_scan_pending() || filelist_len < 2
			|| feh_image_cache_limit() == 0
			|| feh_image_cache_has(FEH_FILE(target->data)->filename)) {
		slideshow_preload_cancel_internal();
		return;
	}

	preload_job = load_job_start(FEH_FILE(target->data), 1, 1);
	if (!preload_job) {
		slideshow_preload_cancel_internal();
		return;
	}

	feh_add_timer(cb_preload_poll, w, 0.05, "PRELOAD_POLL");
}

static void cb_preload_poll(void *data)
{
	winwidget w = (winwidget) data;
	load_job_state state;
	gib_list *target = preload_target;

	if (!w || w != preload_window || !preload_job)
		return;

	if (!target || !target->data
			|| gib_list_find_by_data(filelist, target->data) != target) {
		slideshow_preload_cancel_internal();
		return;
	}

	state = load_job_poll(preload_job);
	if (state == LOAD_JOB_RUNNING) {
		feh_add_timer(cb_preload_poll, w, 0.05, "PRELOAD_POLL");
		return;
	}

	if (state == LOAD_JOB_OK) {
		Imlib_Image im = load_job_take_image(preload_job);
#ifdef IMLIB_IMAGE_ANIMATED
		feh_anim *anim = load_job_take_anim(preload_job);
#endif

		if (im && !feh_should_ignore_image(im)) {
#ifdef IMLIB_IMAGE_ANIMATED
			feh_image_cache_put(FEH_FILE(target->data)->filename,
					im, anim);
			if (anim)
				feh_anim_free(anim);
#else
			feh_image_cache_put(FEH_FILE(target->data)->filename, im);
#endif
			gib_imlib_free_image_and_decache(im);
		} else {
#ifdef IMLIB_IMAGE_ANIMATED
			if (anim)
				feh_anim_free(anim);
#endif
			if (im)
				gib_imlib_free_image_and_decache(im);
		}
	}

	load_job_free(preload_job);
	preload_job = NULL;
	preload_target = NULL;
	preload_window = NULL;
}

static void slideshow_cancel_load(void)
{
	winwidget w = load_window;

	if (w) {
		if (w->load_job) {
			load_job_cancel(w->load_job);
			load_job_free(w->load_job);
			w->load_job = NULL;
		}
		feh_remove_timer_by_name("LOAD_POLL");
	}

	load_window = NULL;
	load_target = NULL;
	load_preload_dir = -1;
	slideshow_clear_pending();
	slideshow_reset_load_status();
}

static void slideshow_show_placeholder(winwidget w, gib_list * node,
		Imlib_Image im)
{
	if (!w || !node || !node->data || !im) {
		if (im)
			gib_imlib_free_image_and_decache(im);
		return;
	}

	winwidget_free_image(w);
	w->im = im;
	w->from_cache = 0;
	w->placeholder = 1;
	w->mode = MODE_NORMAL;
	w->file = node;
	w->im_w = gib_imlib_image_get_width(w->im);
	w->im_h = gib_imlib_image_get_height(w->im);
	winwidget_reset_image(w);
	winwidget_render_image(w, 1, 0);
	winwidget_set_busy(w, 1);
}

static void slideshow_start_load_full(winwidget w, gib_list * node,
		int reason, int render, int step, int preload_dir)
{
	load_job *job;

	if (!w || !node || !node->data)
		return;

	feh_thumbnail_viewer_changed(w, node);
	slideshow_cancel_load();

	/* A still-running preload of the requested target can be handed over to
	 * the foreground loader instead of being cancelled and restarted. */
	if (reason != LOAD_REASON_RELOAD && preload_job
			&& preload_window == w && preload_target == node
			&& gib_list_find_by_data(filelist, node->data) == node) {
		job = preload_job;
		preload_job = NULL;
		preload_target = NULL;
		preload_window = NULL;
		feh_remove_timer_by_name("PRELOAD_POLL");

		w->load_job = job;
		load_window = w;
		load_target = node;
		load_reason = reason;
		load_render = render;
		load_step = step;
		load_preload_dir = preload_dir;

		winwidget_set_busy(w, 1);
		feh_add_timer(cb_load_poll, w, 0.05, "LOAD_POLL");
		slideshow_update_load_status(w, 1);
		return;
	}

	slideshow_preload_cancel_internal();

	/* Revisiting a recently displayed image should not touch the filesystem
	 * at all.  Reloads deliberately bypass the cache (and drop the entry). */
	if (reason != LOAD_REASON_RELOAD) {
#ifdef IMLIB_IMAGE_ANIMATED
		feh_anim *cached_anim = NULL;
		Imlib_Image cached = feh_image_cache_get(
				FEH_FILE(node->data)->filename, &cached_anim);
#else
		Imlib_Image cached = feh_image_cache_get(
				FEH_FILE(node->data)->filename);
#endif

		if (cached) {
			slideshow_install(w, node, cached, cached_anim, 1,
					preload_dir);

			if (reason == LOAD_REASON_INITIAL)
				slideshow_add_timers(w);
			else if (reason == LOAD_REASON_NAV
					&& opt.slideshow_delay > 0.0)
				feh_add_timer(cb_slide_timer, w,
						opt.slideshow_delay, "SLIDE_CHANGE");
			return;
		}
	}

	/* Show a small cached preview of the target while the full image loads. */
	if (reason == LOAD_REASON_NAV) {
		Imlib_Image preview = feh_preview_cache_get(
				FEH_FILE(node->data)->filename);

		if (preview) {
			slideshow_show_placeholder(w, node, preview);
		} else if (w->placeholder) {
			winwidget_free_image(w);
			w->file = NULL;
			winwidget_render_image(w, 0, 0);
		}
	}

	job = load_job_start(FEH_FILE(node->data), 1,
			reason == LOAD_REASON_START_AT_PREVIEW);
	if (!job) {
		slideshow_handle_failure(w, node, reason, render, step,
				preload_dir);
		return;
	}

	w->load_job = job;
	load_window = w;
	load_target = node;
	load_reason = reason;
	load_render = render;
	load_step = step;
	load_preload_dir = preload_dir;

	winwidget_set_busy(w, 1);
	feh_add_timer(cb_load_poll, w, 0.05, "LOAD_POLL");
	slideshow_update_load_status(w, 1);
}

static void slideshow_start_load(winwidget w, gib_list * node, int reason,
		int render, int step, int preload_dir)
{
	load_job *job;
	double elapsed;

	if (!w || !node || !node->data)
		return;

	job = w->load_job;

	if (job && load_window == w && load_target && load_target != node
			&& (reason == LOAD_REASON_NAV || reason == LOAD_REASON_RELOAD)
			&& (elapsed = load_job_elapsed(job)) < LOAD_CANCEL_GRACE) {
		if (load_pending_target && load_pending_target != node
				&& load_pending_target != load_target)
			slideshow_skip_record_node(load_pending_target);

		if (node == load_target) {
			/* The user came back to the image currently loading. */
			slideshow_clear_pending();
			slideshow_update_load_status(w, 1);
			return;
		}

		load_pending_target = node;
		load_pending_reason = reason;
		load_pending_render = render;
		load_pending_step = step;
		load_pending_preload_dir = preload_dir;
		{
			double remain = LOAD_CANCEL_GRACE - elapsed;

			if (remain < 0.005)
				remain = 0.005;
			feh_add_timer(cb_load_grace, w, remain, "LOAD_GRACE");
		}
		slideshow_update_load_status(w, 1);
		return;
	}

	if (load_pending_target) {
		if (load_pending_target != node)
			slideshow_skip_record_node(load_pending_target);
		slideshow_clear_pending();
	}

	if (job && load_window == w && load_target && load_target != node
			&& (reason == LOAD_REASON_NAV || reason == LOAD_REASON_RELOAD))
		slideshow_skip_record_node(load_target);

	slideshow_start_load_full(w, node, reason, render, step, preload_dir);
}

static void slideshow_apply_pending(winwidget w)
{
	gib_list *target = load_pending_target;
	int reason = load_pending_reason;
	int render = load_pending_render;
	int step = load_pending_step;
	int preload_dir = load_pending_preload_dir;

	if (!target)
		return;
	slideshow_clear_pending();

	if (!target->data
			|| gib_list_find_by_data(filelist, target->data) != target)
		return;
	if (w && w->load_job && load_target && load_target != target
			&& (reason == LOAD_REASON_NAV || reason == LOAD_REASON_RELOAD))
		slideshow_skip_record_node(load_target);

	slideshow_start_load_full(w, target, reason, render, step, preload_dir);
}

static void cb_load_grace(void *data)
{
	winwidget w = (winwidget) data;
	double elapsed;
	load_job_state state;

	if (!w || w != load_window || !w->load_job || !load_pending_target) {
		slideshow_clear_pending();
		return;
	}

	elapsed = load_job_elapsed(w->load_job);
	if (elapsed < LOAD_CANCEL_GRACE) {
		double remain = LOAD_CANCEL_GRACE - elapsed;

		if (remain < 0.005)
			remain = 0.005;
		feh_add_timer(cb_load_grace, w, remain, "LOAD_GRACE");
		return;
	}

	state = load_job_poll(w->load_job);
	if (state != LOAD_JOB_RUNNING) {
		/* The load finished inside the grace window: show it briefly,
		 * then continue to the pending image. */
		slideshow_finish_load(w, state);
		return;
	}

	slideshow_apply_pending(w);
}

static void slideshow_set_file_info(feh_file * file, Imlib_Image im)
{
	const char *format;

	if (!file->info)
		file->info = feh_file_info_new();

	file->info->width = gib_imlib_image_get_width(im);
	file->info->height = gib_imlib_image_get_height(im);
	file->info->has_alpha = gib_imlib_image_has_alpha(im);
	file->info->pixels = file->info->width * file->info->height;

	format = gib_imlib_image_format(im);
	free(file->info->format);
	file->info->format = estrdup(format ? (char *)format : "");
}

static void slideshow_install(winwidget w, gib_list * node, Imlib_Image im,
		feh_anim * anim, int from_cache, int preload_dir)
{
	feh_file *file = FEH_FILE(node->data);
	gib_list *old_node = w->file;

	winwidget_free_image(w);

	w->im = im;
	w->from_cache = from_cache ? 1 : 0;
	w->placeholder = 0;
#ifdef IMLIB_IMAGE_ANIMATED
	w->anim = anim;
#else
	(void) anim;
#endif
	w->mode = MODE_NORMAL;
	w->file = node;
	current_file = node;
	w->im_w = gib_imlib_image_get_width(w->im);
	w->im_h = gib_imlib_image_get_height(w->im);

#ifdef HAVE_INOTIFY
	winwidget_inotify_remove(w);
	if (w->visible)
		winwidget_inotify_add(w, file);
#endif

	slideshow_set_file_info(file, w->im);

#ifdef HAVE_LIBEXIF
	if (file->ed)
		exif_data_unref(file->ed);
	file->ed = path_is_url(file->filename)
	    ? NULL : exif_data_new_from_file(file->filename);
#endif

	winwidget_reset_image(w);
	winwidget_render_image(w, 1, 0);
	winwidget_set_busy(w, 0);
	if (!load_pending_target)
		slideshow_skip_notice_install(w);
	else
		winwidget_set_status(w, NULL);

	/* The first image is up; let the deferred directory scan proceed. */
	feh_scan_release_directory();

	if (old_node == preview_temp_node && node != preview_temp_node)
		slideshow_free_preview_temp();

	if (load_standin && load_standin != node) {
		slideshow_free_standin(load_standin);
		load_standin = NULL;
	}

	if (preload_dir >= 0)
		slideshow_preload_schedule(w, node, preload_dir);
}

static void slideshow_handle_failure(winwidget w, gib_list * node, int reason,
		int render, int step, int preload_dir)
{
	gib_list *next;
	gib_list *prev;
	gib_list *target;

	if (!w || !node)
		return;

	/* A failed first preview must not keep the directory scan waiting. */
	feh_scan_release_directory();

	if (reason == LOAD_REASON_START_AT_PREVIEW) {
		if (w->file == node)
			w->file = NULL;
		if (current_file == node)
			current_file = NULL;
		slideshow_free_preview_temp();
		winwidget_set_busy(w, 0);
		if (!w->im)
			winwidget_set_status(w, "Scanning...");
		if (feh_scan_finished())
			cb_scan_complete(w);
		return;
	}

	if (reason == LOAD_REASON_PREVIEW) {
		if (current_file == node)
			current_file = NULL;
		if (w->file == node)
			w->file = NULL;
		if (gib_list_find_by_data(filelist, node->data) == node)
			filelist = feh_file_remove_from_list(filelist, node);

		winwidget_set_busy(w, 0);
		if (feh_scan_finished()) {
			cb_scan_complete(w);
		} else {
			slideshow_try_preview(w);
			if (!w->load_job && !w->im)
				winwidget_set_status(w, "Scanning...");
		}
		return;
	}

	/* INITIAL / NAV: the target could not be decoded.  Drop it and keep
	 * looking in the same direction. */
	if (node == w->file && w->placeholder) {
		winwidget_free_image(w);
		w->file = NULL;
		winwidget_render_image(w, 0, 0);
	}
	if (node == w->file) {
		/* We were asked to reload the image which is currently displayed.
		 * Keep showing it rather than discarding its file entry. */
		if (reason == LOAD_REASON_RELOAD)
			weprintf("Couldn't reload image. Is it still there?");
		winwidget_set_busy(w, 0);
		winwidget_set_status(w, NULL);
		return;
	}

	next = node->next;
	prev = node->prev;

	if (current_file == node)
		current_file = (step == FORWARD) ? next : prev;

	if (gib_list_find_by_data(filelist, node->data) == node)
		filelist = feh_file_remove_from_list(filelist, node);

	winwidget_set_busy(w, 0);

	if (!filelist_len) {
		if (reason == LOAD_REASON_INITIAL)
			show_mini_usage();
		eprintf("No more slides in show");
	}

	if (step == FORWARD)
		target = next ? next : filelist;
	else
		target = prev ? prev : gib_list_last(filelist);

	if (!target) {
		winwidget_set_status(w, NULL);
		if (load_scan_complete_pending) {
			load_scan_complete_pending = 0;
			cb_scan_complete(w);
		}
		return;
	}

	slideshow_start_load(w, target, reason, render, step, preload_dir);
}

static void slideshow_complete_load(winwidget w, int ok)
{
	load_job *job = w->load_job;
	gib_list *node = load_target;
	int reason = load_reason;
	int render = load_render;
	int step = load_step;
	int preload_dir = load_preload_dir;
	Imlib_Image im = NULL;
	feh_anim *anim = NULL;
	int quiet_fail = 0;
	char quiet_error[160];

	quiet_error[0] = '\0';
	w->load_job = NULL;
	load_window = NULL;
	load_target = NULL;
	load_preload_dir = -1;
	slideshow_reset_load_status();

	if (ok && job) {
		im = load_job_take_image(job);
#ifdef IMLIB_IMAGE_ANIMATED
		anim = load_job_take_anim(job);
#endif
		if (!im) {
			ok = 0;
		} else if (feh_should_ignore_image(im)) {
#ifdef IMLIB_IMAGE_ANIMATED
			if (anim) {
				feh_anim_free(anim);
				anim = NULL;
			}
#endif
			gib_imlib_free_image_and_decache(im);
			im = NULL;
			ok = 0;
		}
	}

	if (!ok && job && load_job_was_quiet(job) && !opt.quiet) {
		snprintf(quiet_error, sizeof(quiet_error), "%s",
				load_job_error(job));
		if (!quiet_error[0])
			snprintf(quiet_error, sizeof(quiet_error),
					"could not load image");
		quiet_fail = 1;
	}

	load_job_free(job);

	if (quiet_fail && node && node->data)
		weprintf("%s: %s", FEH_FILE(node->data)->filename, quiet_error);

	if (ok && im) {
#ifdef IMLIB_IMAGE_ANIMATED
		feh_image_cache_put(FEH_FILE(node->data)->filename, im, anim);
#else
		feh_image_cache_put(FEH_FILE(node->data)->filename, im);
#endif

		slideshow_install(w, node, im, anim, 0, preload_dir);

		if (reason == LOAD_REASON_INITIAL)
			slideshow_add_timers(w);
		else if (reason == LOAD_REASON_NAV && opt.slideshow_delay > 0.0)
			feh_add_timer(cb_slide_timer, w, opt.slideshow_delay,
					"SLIDE_CHANGE");

		if (load_scan_complete_pending) {
			load_scan_complete_pending = 0;
			cb_scan_complete(w);
		}
		return;
	}

	winwidget_set_busy(w, 0);
	slideshow_handle_failure(w, node, reason, render, step, preload_dir);
}

static void slideshow_finish_load(winwidget w, load_job_state state)
{
	int ok = (state == LOAD_JOB_OK);

	if (load_pending_target) {
		if (!ok) {
			slideshow_clear_pending();
			slideshow_complete_load(w, 0);
			return;
		}

		{
			gib_list *target = load_pending_target;
			int reason = load_pending_reason;
			int render = load_pending_render;
			int step = load_pending_step;
			int preload_dir = load_pending_preload_dir;

			/* Show the image that finished inside the grace window, then
			 * move on to the pending navigation. */
			slideshow_complete_load(w, 1);
			if (w->load_job) {
				slideshow_clear_pending();
				return;
			}
			if (load_pending_target == target && target && target->data
					&& gib_list_find_by_data(filelist, target->data) == target) {
				slideshow_clear_pending();
				slideshow_start_load_full(w, target, reason, render,
						step, preload_dir);
			} else {
				slideshow_clear_pending();
			}
			return;
		}
	}

	slideshow_complete_load(w, ok);
}

static void cb_load_poll(void *data)
{
	winwidget w = (winwidget) data;
	load_job_state state;

	if (!w || w != load_window || !w->load_job)
		return;

	state = load_job_poll(w->load_job);

	if (state == LOAD_JOB_RUNNING) {
		slideshow_update_load_status(w, 0);
		feh_add_timer(cb_load_poll, w, 0.05, "LOAD_POLL");
		return;
	}

	slideshow_finish_load(w, state);
}

static void slideshow_try_preview(winwidget w)
{
	feh_file *first;
	int tries = 0;

	while (!w->load_job && tries++ < 32) {
		gib_list *candidate;

		first = opt.randomize ? feh_scan_take_preview_random()
			: feh_scan_take_preview();
		if (!first)
			break;

		candidate = gib_list_find_by_data(filelist, first);
		if (candidate)
			slideshow_start_load(w, candidate, LOAD_REASON_PREVIEW, 1,
					FORWARD, -1);
	}
}

/*
 * Show the file named on the command line before the background scan has
 * resolved it.  A single-file argument is an exact path, so it can be decoded
 * right away; if it turns out to be a directory the load fails harmlessly and
 * the scanner takes over.
 */
static void slideshow_start_at_preview(winwidget w)
{
	feh_file *preview;
	gib_list *node;

	if (!w || !opt.start_list_at || w->im || w->load_job
			|| path_is_url(opt.start_list_at))
		return;

	preview = feh_file_new(opt.start_list_at);
	node = gib_list_new();
	node->data = preview;

	if (preview_temp_node)
		slideshow_free_preview_temp();
	preview_temp_node = node;

	slideshow_start_load(w, node, LOAD_REASON_START_AT_PREVIEW, 1, FORWARD,
			-1);
}

static void cb_scan_complete(winwidget w)
{
	gib_list *target = NULL;
	gib_list *standin = NULL;
	char *displayed = NULL;
	const char *auto_dir;
	int need_load;
	int had_image = (w->im != NULL);

	slideshow_preload_cancel_internal();
	feh_scan_discard_previews();
	load_scan_complete_pending = 0;
	start_at_preview_pending = 0;
	/* Make sure every entry the worker has finished is merged before the
	 * filelist is inspected; this function can be called from failure
	 * handlers without going through cb_scan_poll() first. */
	feh_scan_poll();
	filelist_len = gib_list_length(filelist);

	/* A deferred single-file argument was queued as the raw path.  Now that
	 * the scanner knows which directory it lives in, remember that directory
	 * so --reload rescans the right one. */
	auto_dir = feh_scan_auto_dir();
	if (auto_dir && opt.start_list_at) {
		gib_list *l;

		for (l = original_file_items; l; l = l->next) {
			if (l->data && !strcmp((char *) l->data, opt.start_list_at)) {
				free(l->data);
				l->data = estrdup((char *) auto_dir);
				break;
			}
		}
	}

	/* The argument turned out to be a directory; it cannot be a --start-at
	 * target, and the fuzzy matcher would pick a wrong file.  The raw
	 * argument is already recorded in original_file_items, which is the
	 * right thing to rescan on --reload. */
	if (feh_scan_start_at_is_dir() && opt.start_list_at) {
		free(opt.start_list_at);
		opt.start_list_at = NULL;
	}

	if (w->file && w->file->data)
		displayed = estrdup(FEH_FILE(w->file->data)->filename);

	if (!w->im)
		winwidget_set_status(w, "Preparing file list...");
	else
		winwidget_set_busy(w, 1);

	/*
	 * feh_prepare_filelist() may remove (and free) list entries, including
	 * the image which is currently displayed.  Point w->file at a private
	 * copy while it runs so event handlers never see a dangling pointer.
	 */
	if (w->im && w->file && w->file != preview_temp_node && w->file->data) {
		standin = gib_list_new();
		standin->data = feh_file_new(FEH_FILE(w->file->data)->filename);
		w->file = standin;
	}

	current_file = NULL;

	filelist_len = gib_list_length(filelist);
	feh_prepare_filelist();
	filelist_len = gib_list_length(filelist);

	if (!filelist_len)
		show_mini_usage();

	if (opt.start_list_at)
		target = slideshow_resolve_start_at(filelist);

	if (!target && displayed) {
		gib_list *l;

		for (l = filelist; l; l = l->next) {
			if (!strcmp(FEH_FILE(l->data)->filename, displayed))
				break;
		}
		target = l;
	}
	if (!target)
		target = filelist;

	if (feh_thumbnail_scan_took_over(w)) {
		free(displayed);
		if (standin) {
			slideshow_free_standin(standin);
			standin = NULL;
		}
		if (preview_temp_node)
			slideshow_free_preview_temp();
		winwidget_set_busy(w, 0);
		winwidget_set_status(w, NULL);
		feh_thumbnail_viewer_scan_ready(w, target);
		return;
	}

	need_load = (!had_image || !displayed
			|| strcmp(displayed, FEH_FILE(target->data)->filename) != 0);

	free(displayed);

	if (!need_load) {
		w->file = target;
		current_file = target;

		if (standin) {
			slideshow_free_standin(standin);
			standin = NULL;
		}
		if (preview_temp_node && preview_temp_node != target)
			slideshow_free_preview_temp();

		winwidget_render_image(w, 1, 0);
		winwidget_set_busy(w, 0);
		winwidget_set_status(w, NULL);
		slideshow_add_timers(w);
		slideshow_preload_schedule(w, target, FORWARD);
		feh_thumbnail_viewer_scan_ready(w, target);
		return;
	}

	if (load_standin && load_standin != w->file) {
		slideshow_free_standin(load_standin);
		load_standin = NULL;
	}
	load_standin = standin;
	standin = NULL;

	if (!w->im) {
		if (preview_temp_node)
			slideshow_free_preview_temp();
		w->file = NULL;
	}

	slideshow_start_load(w, target, LOAD_REASON_INITIAL, 1, FORWARD,
			FORWARD);
	feh_thumbnail_viewer_scan_ready(w, target);
}

static void cb_scan_poll(void *data)
{
	winwidget w = (winwidget) data;
	int found;
	char path[PATH_MAX];
	char status[PATH_MAX + 64];
	char title[PATH_MAX * 2 + 128];

	feh_scan_poll();
	found = feh_scan_found_count();

	if (feh_thumbnail_scan_took_over(w)) {
		if (!feh_scan_finished()) {
			feh_add_timer(cb_scan_poll, w, 0.05, "SCAN_POLL");
			return;
		}
		cb_scan_complete(w);
		return;
	}

	/* Decode the --start-at target (or the file named as the only argument)
	 * as soon as the scanner has established that it is a file, without
	 * waiting for the rest of the directory. */
	if (start_at_preview_pending && feh_scan_auto_resolved()) {
		start_at_preview_pending = 0;
		if (!feh_scan_start_at_is_dir())
			slideshow_start_at_preview(w);
	}

	/* Try a bounded number of preview candidates; most are valid images, but
	 * do not block the UI for long if a directory contains many non-images.
	 * With --randomize, give the scan a moment so a quick listing can supply
	 * a genuinely random first image instead of the first entry found. */
	if (!w->im && !w->load_job
			&& (!opt.randomize || feh_get_time() >= scan_preview_at))
		slideshow_try_preview(w);

	if (!feh_scan_finished()) {
		int listing = feh_scan_is_listing();
		int elapsed = listing ? feh_scan_listing_elapsed() : 0;
		const char *base = NULL;

		feh_scan_get_status(path, sizeof(path));
		if (path[0]) {
			base = strrchr(path, '/');
			base = base ? base + 1 : path;
		}

		if (!w->load_job) {
			if (!w->im) {
				if (listing) {
					if (base)
						snprintf(status, sizeof(status),
								"Listing %s... %ds", base, elapsed);
					else
						snprintf(status, sizeof(status),
								"Listing directory... %ds", elapsed);
				} else if (base) {
					snprintf(status, sizeof(status),
							"Scanning %s (%d files found)", base, found);
				} else {
					snprintf(status, sizeof(status),
							"Scanning... (%d files found)", found);
				}
				winwidget_set_status(w, status);
			} else if (w->file && w->file->data) {
				/* The image is already on screen.  Keep its name
				 * in the title instead of replacing the whole
				 * thing with the scan state. */
				feh_file *cur = FEH_FILE(w->file->data);
				gib_list *position = gib_list_find_by_data(filelist,
						cur);
				char *base_title;

				/* The file is not part of the (still empty) list
				 * during a single-file scan, so the position
				 * would read 0 of 0.  Drop it from the default
				 * template until the list exists. */
				if (slideshow_is_thumb_viewer(w) && opt.thumb_title)
					base_title = feh_printf(opt.thumb_title, cur, w, 0);
				else if (!position && opt.title
						&& !strcmp(opt.title,
							PACKAGE " [%u of %l] - %f"))
					base_title = feh_printf(PACKAGE " - %f",
							cur, w, 0);
				else
					base_title = opt.title
						? feh_printf(opt.title, cur, w, 0)
						: estrdup(PACKAGE);

				if (listing)
					snprintf(title, sizeof(title),
							"%s (listing directory... %ds)",
							base_title, elapsed);
				else
					snprintf(title, sizeof(title),
							"%s (%d files found, scanning...)",
							base_title, found);
				free(base_title);

				if (w->from_cache)
					strncat(title, " [cached]",
							sizeof(title) - strlen(title) - 1);
				winwidget_rename(w, title);
			}
		}
		feh_add_timer(cb_scan_poll, w, 0.05, "SCAN_POLL");
		return;
	}

	if (w->load_job) {
		/* Finalize once the current image has finished loading. */
		load_scan_complete_pending = 1;
		return;
	}

	cb_scan_complete(w);
	return;
}

void init_slideshow_mode(void)
{
	winwidget w = NULL;
	gib_list *target = NULL;

	if (!opt.title)
		opt.title = PACKAGE " [%u of %l] - %f";

	mode = "slideshow";

	if (!feh_scan_pending()) {
		/* No deferred scan: build a loading surface and decode in the
		 * background. */
		w = winwidget_create_loading();
		if (!w)
			show_mini_usage();

		winwidget_show(w);

		if (opt.start_list_at)
			target = slideshow_resolve_start_at(filelist);
		else
			target = filelist;

		if (!target) {
			winwidget_destroy(w);
			show_mini_usage();
		}

		slideshow_start_load(w, target, LOAD_REASON_INITIAL, 1, FORWARD,
				FORWARD);
		return;
	}

	/*
	 * Deferred scan: map the loading window before the background thread
	 * starts so the user gets immediate feedback.  A single-file argument is
	 * decoded right away from its exact path; the surrounding directory is
	 * scanned in the background for navigation.  Other start targets are
	 * decoded once the scanner has decided whether they are files or
	 * directories; see cb_scan_poll().
	 */
	w = winwidget_create_loading();
	if (!w)
		show_mini_usage();

	winwidget_show(w);

	if (!w->im && !w->load_job)
		winwidget_set_status(w, "Scanning...");

	/* Start decoding the exact file argument before touching its directory.
	 * The scan is only needed for navigation and must not delay the image.
	 * Hold the directory walk until the image is on screen so both do not
	 * fight over a slow remote share. */
	if (feh_scan_auto_requested()) {
		start_at_preview_pending = 0;
		feh_scan_hold_directory();
		slideshow_start_at_preview(w);
	} else if (opt.start_list_at && !path_is_url(opt.start_list_at)) {
		start_at_preview_pending = 1;
	}

	/* With --randomize, do not settle for the first scanned entry; allow a
	 * short window for the full listing to complete.  If it does not, a
	 * random preview is picked once this moment passes. */
	scan_preview_at = feh_get_time() + 0.2;

	feh_scan_start();

	feh_add_timer(cb_scan_poll, w, 0.05, "SCAN_POLL");

	return;
}

void slideshow_window_closing(winwidget w)
{
	if (load_window == w || (w && w->load_job))
		slideshow_cancel_load();

	if (preload_window == w || !w)
		slideshow_preload_cancel_internal();

	if (reload_scan_window == w || !w) {
		reload_scan_pending = 0;
		reload_scan_window = NULL;
		free(reload_scan_name);
		reload_scan_name = NULL;
		feh_remove_timer_by_name("RELOAD_SCAN_POLL");
	}

	if (!w)
		slideshow_skip_reset();

	if (preview_temp_node && w && w->file == preview_temp_node) {
		if (current_file == preview_temp_node)
			current_file = NULL;
		w->file = NULL;
		slideshow_free_preview_temp();
	}

	if (load_standin) {
		if (w && w->file == load_standin)
			w->file = NULL;
		slideshow_free_standin(load_standin);
		load_standin = NULL;
	}
}

/*
 * Reload the current image without blocking the event loop.  The slideshow
 * viewer uses the same asynchronous path as navigation; other window types
 * (thumbnails, multiwindow, in-place edits) keep the synchronous behavior.
 */
void slideshow_reload_image(winwidget w, int resize, int force_new)
{
	feh_file *file;
	gib_list *node;
	int reason;
	int step = FORWARD;

	if (!w || !opt.slideshow || w->type != WIN_TYPE_SLIDESHOW) {
		feh_reload_image(w, resize, force_new);
		return;
	}

	if (reload_scan_pending || w->caption_entry)
		return;

	if (w->load_job && load_window == w && load_target) {
		/* A load is already pending: reload its target rather than the
		 * image which happens to be visible underneath the overlay. */
		node = load_target;
		reason = load_reason;
		step = load_step;
	} else if (w->file && w->file->data
			&& !(preview_temp_node && w->file == preview_temp_node)) {
		node = w->file;
		reason = LOAD_REASON_RELOAD;
	} else {
		/* The slideshow viewer never falls back to the blocking loader. */
		return;
	}

	file = FEH_FILE(node->data);

	/* The user asked to re-read this file; do not serve a cached copy. */
	feh_image_cache_drop(file->filename);

	/* A converted copy may predate an in-place edit; drop it so the child
	 * re-reads the original file. */
	if (opt.use_conversion_cache && conversion_cache) {
		char *sfn = gib_hash_get(conversion_cache, file->filename);

		if (sfn) {
			free(sfn);
			gib_hash_set(conversion_cache, file->filename, NULL);
		}
	}

	(void) force_new;
	slideshow_start_load(w, node, reason, resize, step, FORWARD);
}

void cb_slide_timer(void *data)
{
	winwidget w = (winwidget) data;
	int anim_paused = 0;

	if (!w || w->type != WIN_TYPE_SLIDESHOW)
		return;

#ifdef IMLIB_IMAGE_ANIMATED
	if (w && w->anim && w->anim->paused)
		anim_paused = 1;
#endif

	if (opt.paused || anim_paused) {
		if (opt.slideshow_delay > 0.0)
			feh_add_timer(cb_slide_timer, w, opt.slideshow_delay,
					"SLIDE_CHANGE");
		return;
	}

	if (w && w->load_job) {
		if (opt.slideshow_delay > 0.0)
			feh_add_timer(cb_slide_timer, w, opt.slideshow_delay,
					"SLIDE_CHANGE");
		return;
	}

	slideshow_change_image(w, SLIDE_NEXT, 1);
	return;
}

static void cb_reload_scan_poll(void *data)
{
	winwidget w = (winwidget) data;
	gib_list *l;
	gib_list *target = NULL;
	char status[64];
	int found;
	int filelist_empty;

	if (!w || w != reload_scan_window || !reload_scan_pending)
		return;

	feh_scan_poll();
	found = feh_scan_found_count();
	if (!feh_scan_finished()) {
		snprintf(status, sizeof(status),
				"Rescanning... (%d files found)", found);
		winwidget_set_status(w, status);
		feh_add_timer(cb_reload_scan_poll, w, 0.05, "RELOAD_SCAN_POLL");
		return;
	}

	feh_scan_poll();
	filelist_len = gib_list_length(filelist);
	if (filelist_len > 0)
		feh_prepare_filelist();
	filelist_len = gib_list_length(filelist);
	filelist_empty = (filelist_len == 0);

	reload_scan_pending = 0;
	reload_scan_window = NULL;

	if (load_standin) {
		if (w->file == load_standin)
			w->file = NULL;
		slideshow_free_standin(load_standin);
		load_standin = NULL;
	}

	if (filelist_empty) {
		current_file = NULL;
		w->file = NULL;
		free(reload_scan_name);
		reload_scan_name = NULL;
		eprintf("No files found to reload.");
		winwidget_set_busy(w, 0);
		winwidget_set_status(w, NULL);
		feh_add_unique_timer(cb_reload_timer, w, opt.reload);
		return;
	}

	if (reload_scan_name) {
		for (l = filelist; l; l = l->next) {
			if (l->data && !strcmp(FEH_FILE(l->data)->filename,
					reload_scan_name))
				break;
		}
		target = l;
	}
	if (!target)
		target = filelist;

	free(reload_scan_name);
	reload_scan_name = NULL;

	current_file = target;
	w->file = target;
	slideshow_reload_image(w, 1, 0);
	feh_add_unique_timer(cb_reload_timer, w, opt.reload);
}

static void slideshow_start_reload_scan(winwidget w)
{
	gib_list *l;
	gib_list *standin;
	char *current;

	if (!w || !w->file || !w->file->data)
		return;

	current = estrdup(FEH_FILE(w->file->data)->filename);

	if (!feh_scan_restart()) {
		free(current);
		feh_add_unique_timer(cb_reload_timer, w, opt.reload);
		return;
	}

	if (preview_temp_node && preview_temp_node != w->file)
		slideshow_free_preview_temp();
	if (preview_temp_node == w->file) {
		preview_temp_node = NULL;
		slideshow_free_standin(w->file);
		w->file = NULL;
	}
	if (load_standin) {
		if (w->file == load_standin)
			w->file = NULL;
		slideshow_free_standin(load_standin);
		load_standin = NULL;
	}

	for (l = filelist; l; l = l->next) {
		if (l->data)
			feh_file_free(l->data);
		l->data = NULL;
	}
	gib_list_free_and_data(filelist);
	filelist = NULL;
	filelist_len = 0;
	current_file = NULL;

	standin = gib_list_new();
	standin->data = feh_file_new(current);
	free(current);
	w->file = standin;
	load_standin = standin;

	reload_scan_pending = 1;
	reload_scan_window = w;
	free(reload_scan_name);
	reload_scan_name = estrdup(FEH_FILE(standin->data)->filename);

	winwidget_set_busy(w, 1);
	winwidget_set_status(w, "Rescanning...");
	feh_add_timer(cb_reload_scan_poll, w, 0.05, "RELOAD_SCAN_POLL");
}

void cb_reload_timer(void *data)
{
	gib_list *l;
	char *current_filename;

	winwidget w = (winwidget) data;

	if (w && w->type == WIN_TYPE_THUMBNAIL) {
		if (opt.reload > 0 && !opt.paused)
			feh_add_unique_timer(cb_reload_timer, w, opt.reload);
		return;
	}

	if (opt.paused) {
		feh_add_unique_timer(cb_reload_timer, w, opt.reload);
		return;
	}

	if (w && w->load_job) {
		feh_add_unique_timer(cb_reload_timer, w, opt.reload);
		return;
	}

	if (reload_scan_pending || feh_scan_pending()) {
		if (!reload_scan_pending)
			feh_add_unique_timer(cb_reload_timer, w, opt.reload);
		return;
	}

	slideshow_preload_cancel_internal();

	if (w && opt.slideshow && w->type == WIN_TYPE_SLIDESHOW
			&& !opt.filelistfile && w->file && w->file->data
			&& w->file != preview_temp_node) {
		slideshow_start_reload_scan(w);
		return;
	}

	/*
	 * multi-window mode has no concept of a "current file" and
	 * dynamically adding/removing windows is not implemented at the moment.
	 * So don't reload filelists in multi-window mode.
	 */
	if (current_file != NULL) {
		/* save the current filename for refinding it in new list */
		current_filename = estrdup(FEH_FILE(current_file->data)->filename);

		for (l = filelist; l; l = l->next) {
			feh_file_free(l->data);
			l->data = NULL;
		}
		gib_list_free_and_data(filelist);
		filelist = NULL;
		filelist_len = 0;
		current_file = NULL;

		/* rebuild filelist from original_file_items */
		if (gib_list_length(original_file_items) > 0)
			for (l = gib_list_last(original_file_items); l; l = l->prev)
				add_file_to_filelist_recursively(l->data, FILELIST_FIRST);
		else if (!opt.filelistfile && !opt.bgmode)
			add_file_to_filelist_recursively(".", FILELIST_FIRST);

		if (opt.filelistfile) {
			filelist = gib_list_cat(filelist, feh_read_filelist(opt.filelistfile));
		}

		if (!(filelist_len = gib_list_length(filelist))) {
			eprintf("No files found to reload.");
		}

		feh_prepare_filelist();

		/* find the previously current file */
		for (l = filelist; l; l = l->next)
			if (strcmp(FEH_FILE(l->data)->filename, current_filename) == 0) {
				current_file = l;
				break;
			}

		free(current_filename);

		if (!current_file)
			current_file = filelist;
		w->file = current_file;
	}

	slideshow_reload_image(w, 1, 0);
	feh_add_unique_timer(cb_reload_timer, w, opt.reload);
	return;
}

void slideshow_change_image(winwidget winwid, int change, int render)
{
	gib_list *base;
	gib_list *previous_file;
	gib_list *target = NULL;
	int jmp = 1;
	int step;
	int nav_preload_dir;
	int our_filelist_len = filelist_len;

	nav_preload_dir = (change == SLIDE_PREV || change == SLIDE_JUMP_BACK
			|| change == SLIDE_JUMP_PREV_DIR
			|| change == SLIDE_LAST) ? BACK : FORWARD;

	/* feh-dx: while an initial scan is still running there may be no current
	 * filelist entry yet (e.g. only the --start-at preview is shown). */
	if (!current_file && feh_scan_pending() && !winwid->load_job)
		return;

	/* Without this, clicking a one-image slideshow reloads it. Not very *
	   intelligent behaviour :-) */
	if (filelist_len < 2 && opt.on_last_slide != ON_LAST_SLIDE_QUIT)
		return;

	/*
	 * If a load is already pending, navigate relative to its target (or the
	 * queued target, if it is still waiting out the cancel grace period) so
	 * that repeatedly pressing "next" skips images instead of retrying the
	 * same one.
	 */
	if (winwid->load_job && load_target)
		base = load_pending_target ? load_pending_target : load_target;
	else
		base = current_file;
	previous_file = base;

	/* Ok. I do this in such an odd way to ensure that if the last or first *
	   image is not loadable, it will go through in the right direction to *
	   find the correct one. Otherwise SLIDE_LAST would try the last file, *
	   then loop forward to find a loadable one. */
	if (change == SLIDE_FIRST) {
		base = gib_list_last(filelist);
		change = SLIDE_NEXT;
		previous_file = NULL;
	} else if (change == SLIDE_LAST) {
		base = filelist;
		change = SLIDE_PREV;
		previous_file = NULL;
	}

	if (!base || gib_list_find_by_data(filelist, base->data) != base)
		base = filelist;

	switch (change) {
	case SLIDE_NEXT:
		target = feh_list_jump(filelist, base, FORWARD, 1);
		break;
	case SLIDE_PREV:
		target = feh_list_jump(filelist, base, BACK, 1);
		break;
	case SLIDE_RAND:
		if (filelist_len > 1) {
			target = feh_list_jump(filelist, base, FORWARD,
					(random() % (filelist_len - 1)) + 1);
			change = SLIDE_NEXT;
		}
		break;
	case SLIDE_JUMP_FWD:
		if (filelist_len < 5)
			jmp = 1;
		else if (filelist_len < 40)
			jmp = 2;
		else
			jmp = filelist_len / 20;
		if (!jmp)
			jmp = 2;
		target = feh_list_jump(filelist, base, FORWARD, jmp);
		/* important. if the load fails, we only want to step on ONCE to
		   try the next file, not another jmp */
		change = SLIDE_NEXT;
		break;
	case SLIDE_JUMP_BACK:
		if (filelist_len < 5)
			jmp = 1;
		else if (filelist_len < 40)
			jmp = 2;
		else
			jmp = filelist_len / 20;
		if (!jmp)
			jmp = 2;
		target = feh_list_jump(filelist, base, BACK, jmp);
		/* important. if the load fails, we only want to step back ONCE to
		   try the previous file, not another jmp */
		change = SLIDE_NEXT;
		break;
	case SLIDE_JUMP_NEXT_DIR:
		{
			char old_dir[PATH_MAX], new_dir[PATH_MAX];
			gib_list *cur = base;
			int j;

			feh_file_dirname(old_dir, FEH_FILE(cur->data), PATH_MAX);

			for (j = 0; j < our_filelist_len; j++) {
				cur = feh_list_jump(filelist, cur, FORWARD, 1);
				feh_file_dirname(new_dir, FEH_FILE(cur->data), PATH_MAX);
				if (strcmp(old_dir, new_dir) != 0)
					break;
			}
			target = cur;
		}
		change = SLIDE_NEXT;
		break;
	case SLIDE_JUMP_PREV_DIR:
		{
			char old_dir[PATH_MAX], new_dir[PATH_MAX];
			gib_list *cur = base;
			int j;

			/* Start the search from the previous file in case we are on
			   the first file of a directory */
			cur = feh_list_jump(filelist, cur, BACK, 1);
			feh_file_dirname(old_dir, FEH_FILE(cur->data), PATH_MAX);

			for (j = 0; j < our_filelist_len; j++) {
				cur = feh_list_jump(filelist, cur, BACK, 1);
				feh_file_dirname(new_dir, FEH_FILE(cur->data), PATH_MAX);
				if (strcmp(old_dir, new_dir) != 0)
					break;
			}

			/* Next file is the first entry of prev_dir */
			target = feh_list_jump(filelist, cur, FORWARD, 1);
		}
		change = SLIDE_NEXT;
		break;
	default:
		eprintf("BUG!\n");
		break;
	}

	if (!target)
		return;

	if (opt.on_last_slide == ON_LAST_SLIDE_HOLD && previous_file &&
		((target == filelist && change == SLIDE_NEXT) ||
		(previous_file == filelist && change == SLIDE_PREV))) {
			target = previous_file;
	}

	step = (change == SLIDE_PREV) ? BACK : FORWARD;

	if (!winwid->load_job && target == current_file)
		return;

	slideshow_start_load(winwid, target, LOAD_REASON_NAV, render, step,
			nav_preload_dir);
	return;
}
void slideshow_pause_toggle(winwidget w)
{
	if (!opt.paused) {
		opt.paused = 1;
	} else {
		opt.paused = 0;
	}

	winwidget_rename(w, NULL);
}

void feh_action_run(feh_file * file, char *action, winwidget winwid)
{
	if (action) {
		D(("Running action %s\n", action));
		char *sys = feh_printf(action, file, winwid, 1);

		if (opt.verbose && !opt.list && !opt.customlist)
			fprintf(stderr, "Running action -->%s<--\n", sys);
		if (system(sys) == -1)
			perror("running action via system() failed");

		free(sys);
	}
	return;
}

char *format_size(double size)
{
	static char ret[5];
	char units[] = {' ', 'k', 'M', 'G', 'T'};
	unsigned char postfix = 0;
	while (size >= 1000) {
		size /= 1000;
		postfix++;
	}
	snprintf(ret, 5, "%3.0f%c", size, units[postfix]);
	return ret;
}

char *feh_printf(char *str, feh_file * file, winwidget winwid, int shell)
{
	char *c;
	char buf[20];
	char *filelist_tmppath;

	unsigned int ret_used = 0;
	unsigned int ret_size = 4096;
	char *ret = emalloc(ret_size);

	ret[0] = '\0';
	filelist_tmppath = NULL;
	gib_list *f;

	for (c = str; *c != '\0'; c++) {
		ret_used = strlen(ret) + 1;
		if (ret_size - ret_used < 20) {
			ret_size += 4096;
			ret = erealloc(ret, ret_size);
		}
		if ((*c == '%') && (*(c+1) != '\0')) {
			c++;
			switch (*c) {
			case 'a':
				if (opt.paused == 1) {
				   strncat(ret, "paused", ret_size - ret_used);
				}
				else {
				   strncat(ret, "playing", ret_size - ret_used);
				}
				break;
			case 'f':
				if (shell) {
					eprintf("%%f format specifier is not allowed in shell commands. Use %%F instead.");
				}
				else if (file) {
					if (strlen(file->filename) > ret_size - ret_used) {
						ret_size += 4096;
						ret = erealloc(ret, ret_size);
					}
					strncat(ret, file->filename, ret_size - ret_used);
				}
				break;
			case 'F':
				if (file) {
					if (strlen(shell_escape(file->filename)) > ret_size - ret_used) {
						ret_size += 4096;
						ret = erealloc(ret, ret_size);
					}
					strncat(ret, shell_escape(file->filename), ret_size - ret_used);
				}
				break;
			case 'g':
				if (winwid) {
					snprintf(buf, sizeof(buf), "%d,%d", winwid->w, winwid->h);
					strncat(ret, buf, ret_size - ret_used);
				}
				break;
			case 'h':
				if (file && (file->info || !feh_file_info_load(file, NULL))) {
					snprintf(buf, sizeof(buf), "%d", file->info->height);
					strncat(ret, buf, ret_size - ret_used);
				}
				break;
			case 'l':
				snprintf(buf, sizeof(buf), "%d", gib_list_length(filelist));
				strncat(ret, buf, ret_size - ret_used);
				break;
			case 'L':
				if (filelist_tmppath != NULL) {
					strncat(ret, filelist_tmppath, ret_size - ret_used);
				} else {
					filelist_tmppath = feh_unique_filename("/tmp/","filelist");
					feh_write_filelist(filelist, filelist_tmppath);
					strncat(ret, filelist_tmppath, ret_size - ret_used);
				}
				break;
			case 'm':
				strncat(ret, mode, ret_size - ret_used);
				break;
			case 'n':
				if (shell) {
					eprintf("%%n format specifier is not allowed in shell commands. Use %%N instead.");
				}
				else if (file) {
					strncat(ret, file->name, ret_size - ret_used);
				}
				break;
			case 'N':
				if (file) {
					strncat(ret, shell_escape(file->name), ret_size - ret_used);
				}
				break;
			case 'o':
				if (winwid) {
					snprintf(buf, sizeof(buf), "%d,%d", winwid->im_x,
						winwid->im_y);
					strncat(ret, buf, ret_size - ret_used);
				}
				break;
			case 'p':
				if (file && (file->info || !feh_file_info_load(file, NULL))) {
					snprintf(buf, sizeof(buf), "%d", file->info->pixels);
					strncat(ret, buf, ret_size - ret_used);
				}
				break;
			case 'P':
				if (file && (file->info || !feh_file_info_load(file, NULL))) {
					strncat(ret, format_size(file->info->pixels), ret_size - ret_used);
				}
				break;
			case 'r':
				if (winwid) {
					snprintf(buf, sizeof(buf), "%.1f", winwid->im_angle);
					strncat(ret, buf, ret_size - ret_used);
				}
				break;
			case 's':
				if (file && (file->size >= 0 || !feh_file_stat(file))) {
					snprintf(buf, sizeof(buf), "%d", file->size);
					strncat(ret, buf, ret_size - ret_used);
				}
				break;
			case 'S':
				if (file && (file->size >= 0 || !feh_file_stat(file))) {
					strncat(ret, format_size(file->size), ret_size - ret_used);
				}
				break;
			case 't':
				if (file && (file->info || !feh_file_info_load(file, NULL))) {
					strncat(ret, file->info->format, ret_size - ret_used);
				}
				break;
			case 'u':
				f = current_file ? current_file : gib_list_find_by_data(filelist, file);
				snprintf(buf, sizeof(buf), "%d", f ? gib_list_num(filelist, f) + 1 : 0);
				strncat(ret, buf, ret_size - ret_used);
				break;
			case 'v':
				strncat(ret, VERSION, ret_size - ret_used);
				break;
			case 'V':
				snprintf(buf, sizeof(buf), "%d", getpid());
				strncat(ret, buf, ret_size - ret_used);
				break;
			case 'w':
				if (file && (file->info || !feh_file_info_load(file, NULL))) {
					snprintf(buf, sizeof(buf), "%d", file->info->width);
					strncat(ret, buf, ret_size - ret_used);
				}
				break;
			case 'W':
				if (winwid) {
					snprintf(buf, sizeof(buf), "%dx%d+%d+%d", winwid->w, winwid->h, winwid->x, winwid->y);
					strncat(ret, buf, ret_size - ret_used);
				}
				break;
			case 'z':
				if (winwid) {
					snprintf(buf, sizeof(buf), "%.2f", winwid->zoom);
					strncat(ret, buf, ret_size - ret_used);
				} else {
					strncat(ret, "1.00", ret_size - ret_used);
				}
				break;
			case 'Z':
				if (winwid) {
					snprintf(buf, sizeof(buf), "%f", winwid->zoom);
					strncat(ret, buf, ret_size - ret_used);
				}
				break;
			case '%':
				strncat(ret, "%", ret_size - ret_used);
				break;
			default:
				weprintf("Unrecognized format specifier %%%c", *c);
				if ((strlen(ret) + 3) < ret_size) {
					strncat(ret, c - 1, 2);
				}
				break;
			}
		} else if ((*c == '\\') && (*(c+1) != '\0') && ((strlen(ret) + 3) < ret_size)) {
			c++;
			switch (*c) {
			case 'n':
				strcat(ret, "\n");
				break;
			default:
				strncat(ret, c - 1, 2);
				break;
			}
		} else if ((strlen(ret) + 2) < ret_size) {
			strncat(ret, c, 1);
		}
	}
	if (filelist_tmppath != NULL) {
		free(filelist_tmppath);
	}
	return(ret);
}

void feh_filelist_image_remove(winwidget winwid, char do_delete)
{
	if (winwid->type == WIN_TYPE_SLIDESHOW) {
		gib_list *doomed;

		/* feh-dx: while the directory is being scanned or the next image is
		 * loading, the filelist and the displayed image's list entry may be
		 * transient.  Refuse removals until the view has settled. */
		if (feh_scan_pending() || winwid->load_job)
			return;

		slideshow_preload_cancel_internal();

		doomed = current_file;
		if (!doomed)
			return;
		/*
		 * work around feh_list_jump exiting if ON_LAST_SLIDE_QUIT is set
		 * and no further files are left (we need to delete first)
		 */
		if (opt.on_last_slide == ON_LAST_SLIDE_QUIT && ! doomed->next && do_delete) {
			feh_file_rm_and_free(filelist, doomed);
			exit(0);
		}
		if (filelist_len > 1) {
			if (doomed->next)
				slideshow_change_image(winwid, SLIDE_NEXT, 0);
			else
				slideshow_change_image(winwid, SLIDE_PREV, 0);
		}
		/* The asynchronous load keeps the old image on screen until the next
		 * one is ready, so keep a private copy of its file entry instead of
		 * leaving winwid->file dangling after the list node is freed. */
		if (winwid->file == doomed) {
			if (load_standin) {
				slideshow_free_standin(load_standin);
				load_standin = NULL;
			}
			load_standin = gib_list_new();
			load_standin->data = feh_file_new(FEH_FILE(doomed->data)->filename);
			winwid->file = load_standin;
		}
		if (current_file == doomed)
			current_file = NULL;
		if (do_delete)
			filelist = feh_file_rm_and_free(filelist, doomed);
		else
			filelist = feh_file_remove_from_list(filelist, doomed);
		feh_thumbnail_viewer_file_removed(winwid);
		if (!filelist) {
			/* No more images. Game over ;-) */
			winwidget_destroy(winwid);
			return;
		}
		winwidget_render_image(winwid, 1, 0);
	} else if ((winwid->type == WIN_TYPE_SINGLE)
		   || (winwid->type == WIN_TYPE_THUMBNAIL_VIEWER)) {
		if (do_delete)
			filelist = feh_file_rm_and_free(filelist, winwid->file);
		else
			filelist = feh_file_remove_from_list(filelist, winwid->file);
		winwid->file = NULL;
		winwidget_destroy(winwid);
	}
}

void slideshow_save_image(winwidget win)
{
	char *tmpname;
	Imlib_Load_Error err;
	char *base_dir = "";
	feh_file *target = NULL;
	Imlib_Image save_im = win->im;
	int loaded = 0;

	if (win->placeholder) {
		winwidget_set_status(win,
				"Wait for the image to finish loading");
		return;
	}

	if (win->type == WIN_TYPE_THUMBNAIL) {
		/* feh-dx: save the selected thumbnail's image, not the thumbnail sheet. */
		target = feh_thumbnail_get_selected_file();
		if (!target)
			return;
		if (!feh_load_image(&save_im, target) || !save_im)
			return;
		loaded = 1;
	} else if (win->file) {
		target = FEH_FILE(win->file->data);
	}

	if (opt.output_dir) {
		base_dir = estrjoin("", opt.output_dir, "/", NULL);
	}

	if (target) {
		tmpname = feh_unique_filename(base_dir, target->name);
	} else if (mode) {
		char *tmp;
		tmp = estrjoin(".", mode, "png", NULL);
		tmpname = feh_unique_filename(base_dir, tmp);
		free(tmp);
	} else {
		tmpname = feh_unique_filename(base_dir, "noname.png");
	}

	if (opt.output_dir) {
		free(base_dir);
	}

	if (opt.verbose)
		fprintf(stderr, "saving image to filename '%s'\n", tmpname);

	gib_imlib_save_image_with_error_return(save_im, tmpname, &err);

	if (err)
		feh_print_load_error(tmpname, win, err, LOAD_ERROR_IMLIB);

	if (loaded)
		gib_imlib_free_image_and_decache(save_im);

	free(tmpname);
	return;
}

gib_list *feh_list_jump(gib_list * root, gib_list * l, int direction, int num)
{
	int i;
	gib_list *ret = NULL;

	if (!root)
		return (NULL);
	if (!l)
		return (root);

	ret = l;

	for (i = 0; i < num; i++) {
		if (direction == FORWARD) {
			if (ret->next) {
				ret = ret->next;
			} else {
				if (opt.on_last_slide == ON_LAST_SLIDE_QUIT) {
					exit(0);
				}
				/* Wrap in the current order; a fresh shuffle is a
				 * separate explicit action. */
				ret = root;
			}
		} else {
			if (ret->prev)
				ret = ret->prev;
			else
				ret = gib_list_last(ret);
		}
	}
	return (ret);
}
