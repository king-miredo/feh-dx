/* filelist.c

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
#include "signals.h"
#include "options.h"
#include "utils.h"

#include <pthread.h>
#include <time.h>

#ifdef HAVE_LIBCURL
#include <curl/curl.h>
#endif

gib_list *filelist = NULL;
gib_list *original_file_items = NULL; /* original file items from argv */
int filelist_len = 0;
gib_list *current_file = NULL;

static gib_list *rm_filelist = NULL;

/*
 * feh-dx: deferred (background) directory scanning.
 *
 * When the slideshow viewer is started with directory arguments, the initial
 * recursive scan can take a long time, especially on slow or remote
 * filesystems.  Instead of blocking before any window exists, top-level paths
 * are queued here and walked by a worker thread.  The worker hands completed
 * feh_file objects to the main thread through a mutex-protected queue; the
 * main thread merges them into the global filelist and keeps the UI alive.
 *
 * Only the worker touches scan_roots/scan_pending/scan_status/scan_listing.
 * The global filelist is only ever modified by the main thread.
 */
static pthread_mutex_t scan_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_t scan_thread;
static int scan_started = 0;
static int scan_done = 0;
static int scan_canceled = 0;
static int scan_deferred = 0;
static gib_list *scan_roots = NULL;
static gib_list *scan_roots_tail = NULL;
static gib_list *scan_pending = NULL;
static gib_list *scan_pending_tail = NULL;
static gib_list *scan_preview_q = NULL;
static gib_list *scan_preview_tail = NULL;
static int scan_found = 0;
static char scan_status[PATH_MAX] = "";
static int scan_listing = 0;
static time_t scan_listing_started = 0;

/*
 * Single-file arguments are expanded to their containing directory so that
 * the viewer can navigate around the file.  Deciding whether an argument is a
 * file or a directory needs a stat(2), which can be very slow on remote
 * filesystems (kio-fuse, for instance, may have to fetch the directory
 * listing first).  When the scan is deferred, leave that decision to the
 * worker thread so the window can be mapped without waiting for the network.
 */
static int scan_auto_expand = 0;
static int scan_auto_requested = 0;
static int scan_auto_resolved = 0;
static int scan_start_at_is_dir = 0;
static char *scan_auto_dir = NULL;

/*
 * feh-dx: when a single-file argument is decoded immediately, starting the
 * directory walk right away makes the scan and the image load compete for the
 * same remote connection.  On kio-fuse/sftp the scan alone can keep the share
 * busy for many seconds, delaying the very image the user asked for.  Hold
 * the traversal until that image has been decoded (or failed), then let the
 * scan run while the user is already looking at it.
 */
static int scan_hold_dir = 0;
static int scan_hold_open = 1;
static pthread_cond_t scan_hold_cond = PTHREAD_COND_INITIALIZER;

feh_file *feh_file_new(char *filename)
{
	feh_file *newfile;
	char *s;

	newfile = (feh_file *) emalloc(sizeof(feh_file));
	newfile->caption = NULL;
	newfile->filename = estrdup(filename);
	s = strrchr(filename, '/');
	if (s)
		newfile->name = estrdup(s + 1);
	else
		newfile->name = estrdup(filename);
	newfile->size = -1;
	newfile->mtime = 0;
	newfile->info = NULL;
#ifdef HAVE_LIBEXIF
	newfile->ed = NULL;
#endif
	return(newfile);
}

void feh_file_free(feh_file * file)
{
	if (!file)
		return;
	if (file->filename)
		free(file->filename);
	if (file->name)
		free(file->name);
	if (file->caption)
		free(file->caption);
	if (file->info)
		feh_file_info_free(file->info);
#ifdef HAVE_LIBEXIF
	if (file->ed)
		exif_data_unref(file->ed);
#endif
	free(file);
	return;
}

feh_file_info *feh_file_info_new(void)
{
	feh_file_info *info;


	info = (feh_file_info *) emalloc(sizeof(feh_file_info));

	info->width = 0;
	info->height = 0;
	info->pixels = 0;
	info->has_alpha = 0;
	info->format = NULL;
	info->extension = NULL;

	return(info);
}

void feh_file_info_free(feh_file_info * info)
{
	if (!info)
		return;
	if (info->format)
		free(info->format);
	if (info->extension)
		free(info->extension);
	free(info);
	return;
}

gib_list *feh_file_rm_and_free(gib_list * list, gib_list * l)
{
	unlink(FEH_FILE(l->data)->filename);
	return(feh_file_remove_from_list(list, l));
}

gib_list *feh_file_remove_from_list(gib_list * list, gib_list * l)
{
	feh_file_free(FEH_FILE(l->data));
	D(("filelist_len %d -> %d\n", filelist_len, filelist_len - 1));
	filelist_len--;
	return(gib_list_remove(list, l));
}

int file_selector_all(const struct dirent *unused __attribute__((unused)))
{
  return 1;
}

static void feh_print_stat_error(char *path)
{
	if (opt.quiet)
		return;

	switch (errno) {
	case ENOENT:
	case ENOTDIR:
		weprintf("%s does not exist - skipping", path);
		break;
	case ELOOP:
		weprintf("%s - too many levels of symbolic links - skipping", path);
		break;
	case EACCES:
		weprintf("you don't have permission to open %s - skipping", path);
		break;
	case EOVERFLOW:
		weprintf("Cannot open %s - EOVERFLOW.\n"
			"Recompile with stat64=1 to fix this", path);
		break;
	default:
		weprintf("couldn't open %s", path);
		break;
	}
}

static void add_stdin_to_filelist(void)
{
	char buf[1024];
	size_t readsize;
	char *sfn = estrjoin("_", "/tmp/feh_stdin", "XXXXXX", NULL);
	int fd = mkstemp(sfn);
	FILE *outfile;

	if (fd == -1) {
		free(sfn);
		weprintf("cannot read from stdin: mktemp:");
		return;
	}

	outfile = fdopen(fd, "w");

	if (outfile == NULL) {
		free(sfn);
		weprintf("cannot read from stdin: fdopen:");
		return;
	}

	while ((readsize = fread(buf, sizeof(char), sizeof(buf), stdin)) > 0) {
		if (fwrite(buf, sizeof(char), readsize, outfile) < readsize) {
			free(sfn);
			fclose(outfile);
			return;
		}
	}
	fclose(outfile);

	filelist = gib_list_add_front(filelist, feh_file_new(sfn));
	add_file_to_rm_filelist(sfn);
	free(sfn);
}


typedef void (*feh_file_sink)(const char *path, void *data);

static void file_sink_global(const char *path, void *data)
{
	(void) data;
	filelist = gib_list_add_front(filelist, feh_file_new((char *) path));
}

static void scan_set_status(const char *path)
{
	pthread_mutex_lock(&scan_mutex);
	if (!scan_canceled) {
		strncpy(scan_status, path, sizeof(scan_status) - 1);
		scan_status[sizeof(scan_status) - 1] = '\0';
	}
	pthread_mutex_unlock(&scan_mutex);
}

/*
 * scandir() may block for a long time on remote filesystems before it returns
 * any entries, so let the UI distinguish "fetching the directory listing" from
 * "walking the entries we already have".
 */
static void scan_set_listing(int listing)
{
	pthread_mutex_lock(&scan_mutex);
	scan_listing = listing;
	if (listing)
		scan_listing_started = time(NULL);
	pthread_mutex_unlock(&scan_mutex);
}

static void file_sink_scan(const char *path, void *data)
{
	feh_file *f;
	gib_list *l, *p;

	(void) data;

	f = feh_file_new((char *) path);

	pthread_mutex_lock(&scan_mutex);
	if (scan_canceled) {
		pthread_mutex_unlock(&scan_mutex);
		feh_file_free(f);
		return;
	}

	l = gib_list_new();
	l->data = f;
	if (scan_pending_tail) {
		scan_pending_tail->next = l;
		l->prev = scan_pending_tail;
	} else {
		scan_pending = l;
	}
	scan_pending_tail = l;

	/*
	 * Separate queue for preview candidates: the main thread pops one per
	 * poll until an image can actually be decoded, so unloadable files do
	 * not stall the first preview.
	 */
	p = gib_list_new();
	p->data = f;
	if (scan_preview_tail) {
		scan_preview_tail->next = p;
		p->prev = scan_preview_tail;
	} else {
		scan_preview_q = p;
	}
	scan_preview_tail = p;

	scan_found++;

	pthread_mutex_unlock(&scan_mutex);
}

/*
 * Shared recursive directory walk.  The original code always inserted files
 * at the front of the global filelist; keeping the same insertion order keeps
 * sorting and --reverse behaviour identical between synchronous and
 * background scans.
 */
static void filelist_traverse(char *origpath, unsigned char level,
		feh_file_sink sink, void *sink_data, int report_progress)
{
	struct stat st;
	char *path;

	if (!origpath || *origpath == '\0')
		return;

	path = estrdup(origpath);
	D(("file is %s\n", path));

	if (level == FILELIST_FIRST) {
		/* First time through, sort out pathname */
		int len = 0;

		len = strlen(path);
		if (path[len - 1] == '/')
			path[len - 1] = '\0';

		if (path_is_url(path)) {
			D(("Adding url %s to filelist\n", path));
			sink(path, sink_data);
			/* We'll download it later... */
			free(path);
			return;
		} else if ((len == 1) && (path[0] == '-')) {
			D(("Adding temporary file for stdin (-) to filelist\n"));
			/*
			 * stdin handling mutates the global filelist, so it is only
			 * used by the synchronous path (the scanner never queues "-").
			 */
			add_stdin_to_filelist();
			free(path);
			return;
		} else if (opt.filelistfile) {
			char *newpath = feh_absolute_path(path);

			free(path);
			path = newpath;
		}
	}

	errno = 0;
	if (stat(path, &st)) {
		feh_print_stat_error(path);
		free(path);
		return;
	}

	if ((S_ISDIR(st.st_mode)) && (level != FILELIST_LAST)) {
		struct dirent **de;
		int cnt, n;

		D(("It is a directory\n"));

		if (report_progress) {
			scan_set_status(path);
			scan_set_listing(1);
		}

		n = scandir(path, &de, file_selector_all, alphasort);

		if (report_progress)
			scan_set_listing(0);

		if (n < 0) {
			switch (errno) {
			case ENOMEM:
				weprintf("Insufficient memory to scan directory %s:", path);
				break;
			default:
				weprintf("Failed to scan directory %s:", path);
			}
		} else {
			for (cnt = 0; cnt < n; cnt++) {
				unsigned char type = de[cnt]->d_type;

				if (strcmp(de[cnt]->d_name, ".")
						&& strcmp(de[cnt]->d_name, "..")) {
					char *newfile;

					newfile = estrjoin("", path, "/", de[cnt]->d_name, NULL);

					/*
					 * feh-dx: avoid stat(2) for the common case.  On
					 * remote filesystems a per-entry stat can be very
					 * expensive, and d_type already tells us whether
					 * this is a regular file or a directory.  Fall back
					 * to the full traversal for symlinks, DT_UNKNOWN and
					 * anything else.
					 */
					if (type == DT_REG) {
						D(("Adding regular file %s to filelist\n", newfile));
						sink(newfile, sink_data);
					} else if (type == DT_DIR) {
						/* This ensures we go down one level even if not
						   fully recursive - this way "feh some_dir" expands
						   to some_dir's contents */
						if (opt.recursive)
							filelist_traverse(newfile, FILELIST_CONTINUE,
									sink, sink_data, report_progress);
					} else {
						if (opt.recursive)
							filelist_traverse(newfile, FILELIST_CONTINUE,
									sink, sink_data, report_progress);
						else
							filelist_traverse(newfile, FILELIST_LAST,
									sink, sink_data, report_progress);
					}

					free(newfile);
				}
				free(de[cnt]);
			}
			free(de);
		}
	} else if (S_ISREG(st.st_mode)) {
		D(("Adding regular file %s to filelist\n", path));
		sink(path, sink_data);
	}
	free(path);
	return;
}

static void *scan_thread_main(void *data);
static void feh_scan_queue_root(const char *path);

/* Recursive */
void add_file_to_filelist_recursively(char *origpath, unsigned char level)
{
	/*
	 * feh-dx: for the slideshow viewer, top-level paths are handed to the
	 * background scanner instead of being walked here.  "-" is kept
	 * synchronous because it needs to read stdin and creates a temp file.
	 */
	if (scan_deferred && level == FILELIST_FIRST
			&& !(origpath && origpath[0] == '-' && origpath[1] == '\0')) {
		feh_scan_queue_root(origpath);
		return;
	}

	filelist_traverse(origpath, level, file_sink_global, NULL, 0);
	return;
}

static void *scan_thread_main(void *data)
{
	(void) data;

	for (;;) {
		gib_list *node;
		char *root;
		int auto_expand;

		pthread_mutex_lock(&scan_mutex);
		if (scan_canceled || !scan_roots) {
			scan_done = 1;
			scan_started = 0;
			pthread_mutex_unlock(&scan_mutex);
			break;
		}

		node = scan_roots;
		scan_roots = node->next;
		if (scan_roots)
			scan_roots->prev = NULL;
		else
			scan_roots_tail = NULL;
		node->next = NULL;
		root = node->data;

		auto_expand = scan_auto_expand;
		scan_auto_expand = 0;

		pthread_mutex_unlock(&scan_mutex);

		gib_list_free(node);

		if (auto_expand) {
			struct stat st;

			if (stat(root, &st) == 0 && S_ISDIR(st.st_mode)) {
				/* The argument itself is a directory; scan it as
				 * usual.  It cannot be used as --start-at target. */
				pthread_mutex_lock(&scan_mutex);
				scan_start_at_is_dir = 1;
				scan_auto_resolved = 1;
				pthread_mutex_unlock(&scan_mutex);
			} else {
				/* It is a file: scan its directory and remember
				 * where it lived, for --reload. */
				char *slash = strrchr(root, '/');
				char *dir;

				if (!slash) {
					dir = estrdup(".");
				} else if (slash == root) {
					dir = estrdup("/");
				} else {
					size_t len = (size_t) (slash - root);

					dir = emalloc(len + 1);
					memcpy(dir, root, len);
					dir[len] = '\0';
				}

				pthread_mutex_lock(&scan_mutex);
				free(scan_auto_dir);
				scan_auto_dir = estrdup(dir);
				scan_auto_resolved = 1;

				/* Stay out of the way of the first image load.
				 * The wait is bounded so a load that never
				 * reports back cannot stop the scan forever. */
				if (scan_hold_dir) {
					struct timespec deadline;

					clock_gettime(CLOCK_REALTIME, &deadline);
					deadline.tv_sec += 30;
					while (!scan_hold_open && !scan_canceled) {
						if (pthread_cond_timedwait(&scan_hold_cond,
									&scan_mutex,
									&deadline) == ETIMEDOUT)
							break;
					}
				}
				pthread_mutex_unlock(&scan_mutex);

				free(root);
				root = dir;
			}
		}

		filelist_traverse(root, FILELIST_FIRST, file_sink_scan, NULL, 1);
		free(root);
	}

	return NULL;
}

void feh_scan_set_deferred(int enabled)
{
	scan_deferred = enabled;
	return;
}

static void feh_scan_queue_root(const char *path)
{
	gib_list *l;

	if (!path || !*path)
		return;

	l = gib_list_new();
	l->data = estrdup((char *) path);

	pthread_mutex_lock(&scan_mutex);
	if (!scan_roots) {
		scan_roots = l;
		scan_roots_tail = l;
	} else {
		scan_roots_tail->next = l;
		l->prev = scan_roots_tail;
		scan_roots_tail = l;
	}
	pthread_mutex_unlock(&scan_mutex);
}

int feh_scan_pending(void)
{
	int pending;

	pthread_mutex_lock(&scan_mutex);
	pending = (scan_roots != NULL) || (scan_started && !scan_done);
	pthread_mutex_unlock(&scan_mutex);

	return pending;
}

void feh_scan_start(void)
{
	pthread_mutex_lock(&scan_mutex);
	if (scan_started || !scan_roots) {
		pthread_mutex_unlock(&scan_mutex);
		return;
	}
	scan_started = 1;
	scan_done = 0;
	pthread_mutex_unlock(&scan_mutex);

	if (pthread_create(&scan_thread, NULL, scan_thread_main, NULL) != 0) {
		weprintf("Could not start background scan thread, scanning synchronously");
		/* The caller is blocked here, so the image hold must not apply. */
		feh_scan_release_directory();
		scan_thread_main(NULL);
		return;
	}

	pthread_detach(scan_thread);
	return;
}

/*
 * Start a fresh background scan for a reload, using the original command line
 * roots.  The caller has already drained and cleared the main filelist.
 */
int feh_scan_restart(void)
{
	gib_list *l, *next;

	pthread_mutex_lock(&scan_mutex);
	if (scan_canceled || scan_roots || (scan_started && !scan_done)) {
		pthread_mutex_unlock(&scan_mutex);
		return 0;
	}
	scan_found = 0;
	scan_status[0] = '\0';
	scan_listing = 0;
	scan_listing_started = 0;
	scan_auto_expand = 0;
	scan_hold_dir = 0;
	scan_hold_open = 1;
	scan_done = 0;
	pthread_mutex_unlock(&scan_mutex);

	/* Preview nodes share their feh_file with scan_pending; drop them
	 * before freeing pending entries. */
	feh_scan_discard_previews();

	pthread_mutex_lock(&scan_mutex);
	for (l = scan_pending; l; l = next) {
		next = l->next;
		if (l->data)
			feh_file_free(FEH_FILE(l->data));
		l->data = NULL;
		l->next = NULL;
		l->prev = NULL;
		gib_list_free(l);
	}
	scan_pending = NULL;
	scan_pending_tail = NULL;

	for (l = scan_roots; l; l = next) {
		next = l->next;
		free(l->data);
		l->data = NULL;
		l->next = NULL;
		l->prev = NULL;
		gib_list_free(l);
	}
	scan_roots = NULL;
	scan_roots_tail = NULL;
	pthread_mutex_unlock(&scan_mutex);

	if (gib_list_length(original_file_items) > 0) {
		for (l = gib_list_last(original_file_items); l; l = l->prev)
			feh_scan_queue_root(l->data);
	} else if (!opt.filelistfile && !opt.bgmode) {
		feh_scan_queue_root(".");
	}

	feh_scan_start();
	return 1;
}

/*
 * Hold the directory traversal of a deferred single-file argument until the
 * first image has been dealt with; see the comment on scan_hold_dir.
 */
void feh_scan_hold_directory(void)
{
	pthread_mutex_lock(&scan_mutex);
	scan_hold_dir = 1;
	scan_hold_open = 0;
	pthread_mutex_unlock(&scan_mutex);
}

void feh_scan_release_directory(void)
{
	pthread_mutex_lock(&scan_mutex);
	scan_hold_open = 1;
	pthread_cond_broadcast(&scan_hold_cond);
	pthread_mutex_unlock(&scan_mutex);
}

int feh_scan_poll(void)
{
	gib_list *l, *next;
	int added = 0;

	pthread_mutex_lock(&scan_mutex);
	l = scan_pending;
	scan_pending = NULL;
	scan_pending_tail = NULL;
	pthread_mutex_unlock(&scan_mutex);

	for (; l; l = next) {
		next = l->next;
		filelist = gib_list_add_front(filelist, l->data);
		l->data = NULL;
		l->next = NULL;
		l->prev = NULL;
		gib_list_free(l);
		added++;
	}

	if (added)
		filelist_len += added;

	return added;
}

int feh_scan_finished(void)
{
	int finished;

	pthread_mutex_lock(&scan_mutex);
	finished = scan_done;
	pthread_mutex_unlock(&scan_mutex);

	return finished;
}

/*
 * The next queued root is a single-file argument which should be expanded to
 * its containing directory.  The stat(2) needed to tell files from
 * directories is done by the worker thread.
 */
void feh_scan_set_auto_expand(void)
{
	pthread_mutex_lock(&scan_mutex);
	scan_auto_expand = 1;
	scan_auto_requested = 1;
	scan_auto_resolved = 0;
	pthread_mutex_unlock(&scan_mutex);
}

int feh_scan_auto_requested(void)
{
	int ret;

	pthread_mutex_lock(&scan_mutex);
	ret = scan_auto_requested;
	pthread_mutex_unlock(&scan_mutex);

	return ret;
}

int feh_scan_auto_resolved(void)
{
	int ret;

	pthread_mutex_lock(&scan_mutex);
	ret = !scan_auto_requested || scan_auto_resolved;
	pthread_mutex_unlock(&scan_mutex);

	return ret;
}

int feh_scan_start_at_is_dir(void)
{
	int ret;

	pthread_mutex_lock(&scan_mutex);
	ret = scan_start_at_is_dir;
	pthread_mutex_unlock(&scan_mutex);

	return ret;
}

/*
 * Directory which a deferred single-file argument was expanded to, or NULL if
 * no such expansion happened.
 */
const char *feh_scan_auto_dir(void)
{
	const char *ret;

	pthread_mutex_lock(&scan_mutex);
	ret = scan_auto_dir;
	pthread_mutex_unlock(&scan_mutex);

	return ret;
}

feh_file *feh_scan_take_preview(void)
{
	gib_list *node;
	feh_file *ret = NULL;

	pthread_mutex_lock(&scan_mutex);
	node = scan_preview_q;
	if (node) {
		scan_preview_q = node->next;
		if (scan_preview_q)
			scan_preview_q->prev = NULL;
		else
			scan_preview_tail = NULL;
		ret = node->data;
		node->data = NULL;
		node->next = NULL;
		node->prev = NULL;
		gib_list_free(node);
	}
	pthread_mutex_unlock(&scan_mutex);

	return ret;
}

/*
 * feh-dx: with --randomize, the placeholder image shown while a slow
 * directory is still being scanned should not always be the first entry the
 * walk happened to find.  Take a random candidate from the preview queue.
 */
feh_file *feh_scan_take_preview_random(void)
{
	gib_list *node, *prev = NULL;
	feh_file *ret = NULL;
	int len = 0, idx, i;

	pthread_mutex_lock(&scan_mutex);
	for (node = scan_preview_q; node; node = node->next)
		len++;
	if (len > 0) {
		idx = (int) (random() % len);
		node = scan_preview_q;
		for (i = 0; i < idx; i++) {
			prev = node;
			node = node->next;
		}
		if (prev)
			prev->next = node->next;
		else
			scan_preview_q = node->next;
		if (node->next)
			node->next->prev = prev;
		else
			scan_preview_tail = prev;
		ret = node->data;
		node->data = NULL;
		node->next = NULL;
		node->prev = NULL;
		gib_list_free(node);
	}
	pthread_mutex_unlock(&scan_mutex);

	return ret;
}

int feh_scan_found_count(void)
{
	int ret;

	pthread_mutex_lock(&scan_mutex);
	ret = scan_found;
	pthread_mutex_unlock(&scan_mutex);

	return ret;
}

int feh_scan_is_listing(void)
{
	int ret;

	pthread_mutex_lock(&scan_mutex);
	ret = scan_listing;
	pthread_mutex_unlock(&scan_mutex);

	return ret;
}

int feh_scan_listing_elapsed(void)
{
	int ret = 0;

	pthread_mutex_lock(&scan_mutex);
	if (scan_listing && scan_listing_started)
		ret = (int) (time(NULL) - scan_listing_started);
	pthread_mutex_unlock(&scan_mutex);

	if (ret < 0)
		ret = 0;

	return ret;
}

void feh_scan_get_status(char *buf, size_t len)
{
	if (!buf || !len)
		return;

	pthread_mutex_lock(&scan_mutex);
	snprintf(buf, len, "%s", scan_status);
	pthread_mutex_unlock(&scan_mutex);
}

void feh_scan_discard_previews(void)
{
	gib_list *node, *next;

	pthread_mutex_lock(&scan_mutex);
	for (node = scan_preview_q; node; node = next) {
		next = node->next;
		node->data = NULL;
		node->next = NULL;
		node->prev = NULL;
		gib_list_free(node);
	}
	scan_preview_q = NULL;
	scan_preview_tail = NULL;
	pthread_mutex_unlock(&scan_mutex);
}

void feh_scan_cancel(void)
{
	pthread_mutex_lock(&scan_mutex);
	scan_canceled = 1;
	pthread_mutex_unlock(&scan_mutex);
}

void add_file_to_rm_filelist(char *file)
{
	rm_filelist = gib_list_add_front(rm_filelist, feh_file_new(file));
	return;
}

void delete_rm_files(void)
{
	gib_list *l;

	for (l = rm_filelist; l; l = l->next)
		unlink(FEH_FILE(l->data)->filename);
	return;
}

gib_list *feh_file_info_preload(gib_list * list, int load_images)
{
	gib_list *l;
	feh_file *file = NULL;
	gib_list *remove_list = NULL;

	for (l = list; l; l = l->next) {
		file = FEH_FILE(l->data);
		D(("file %p, file->next %p, file->name %s\n", l, l->next, file->name));
		if (load_images) {
			if (feh_file_info_load(file, NULL)) {
				D(("Failed to load file %p\n", file));
				remove_list = gib_list_add_front(remove_list, l);
				if (opt.verbose)
					feh_display_status('x');
			} else if (((unsigned int)file->info->width < opt.min_width)
					|| ((unsigned int)file->info->width > opt.max_width)
					|| ((unsigned int)file->info->height < opt.min_height)
					|| ((unsigned int)file->info->height > opt.max_height)) {
				remove_list = gib_list_add_front(remove_list, l);
				if (opt.verbose)
					feh_display_status('s');
			} else if (opt.verbose)
				feh_display_status('.');
		} else {
			if (!path_is_url(file->filename) && feh_file_stat(file)) {
				D(("Failed to stat file %p\n", file));
				remove_list = gib_list_add_front(remove_list, l);
			}
		}
		if (sig_exit) {
			feh_display_status(0);
			exit(sig_exit);
		}
	}
	if (opt.verbose)
		feh_display_status(0);

	if (remove_list) {
		for (l = remove_list; l; l = l->next) {
			feh_file_free(FEH_FILE(((gib_list *) l->data)->data));
			filelist = list = gib_list_remove(list, (gib_list *) l->data);
		}

		gib_list_free(remove_list);
	}

	return(list);
}

int feh_file_stat(feh_file * file)
{
	struct stat st;

	errno = 0;
	if (stat(file->filename, &st)) {
		feh_print_stat_error(file->filename);
		return(1);
	}

	file->mtime = st.st_mtime;

	file->size = st.st_size;

	return(0);
}

int feh_file_info_load(feh_file * file, Imlib_Image im)
{
	int need_free = 1;
	Imlib_Image im1;

	if (feh_file_stat(file))
		return(1);

	D(("im is %p\n", im));

	if (im)
		need_free = 0;

	if (im)
		im1 = im;
	else if (!feh_load_image(&im1, file) || !im1)
		return(1);

	file->info = feh_file_info_new();

	file->info->width = gib_imlib_image_get_width(im1);
	file->info->height = gib_imlib_image_get_height(im1);

	file->info->has_alpha = gib_imlib_image_has_alpha(im1);

	file->info->pixels = file->info->width * file->info->height;

	file->info->format = estrdup(gib_imlib_image_format(im1));

	if (need_free)
		gib_imlib_free_image_and_decache(im1);
	return(0);
}

void feh_file_dirname(char *dst, feh_file * f, int maxlen)
{
	int n = strlen(f->filename) - strlen(f->name);

	/* Give up on long dirnames */
	if (n <= 0 || n >= maxlen) {
		dst[0] = '\0';
		return;
	}

	memcpy(dst, f->filename, n);
	dst[n] = '\0';
}

static inline int strcmp_or_strverscmp(const char *s1, const char *s2)
{
	if (!opt.version_sort)
		return(strcmp(s1, s2));
	else
		return(strverscmp(s1, s2));
}

int feh_cmp_filename(void *file1, void *file2)
{
	return(strcmp_or_strverscmp(FEH_FILE(file1)->filename, FEH_FILE(file2)->filename));
}

int feh_cmp_name(void *file1, void *file2)
{
	return(strcmp_or_strverscmp(FEH_FILE(file1)->name, FEH_FILE(file2)->name));
}

int feh_cmp_dirname(void *file1, void *file2)
{
	char dir1[PATH_MAX], dir2[PATH_MAX];
	int cmp;
	feh_file_dirname(dir1, FEH_FILE(file1), PATH_MAX);
	feh_file_dirname(dir2, FEH_FILE(file2), PATH_MAX);
	if ((cmp = strcmp_or_strverscmp(dir1, dir2)) != 0)
		return(cmp);
	return(feh_cmp_name(file1, file2));
}

/* Return -1 if file1 is _newer_ than file2 */
int feh_cmp_mtime(void *file1, void *file2)
{
	/* gib_list_sort is not stable, so explicitly return 0 as -1 */
	return(FEH_FILE(file1)->mtime >= FEH_FILE(file2)->mtime ? -1 : 1);
}

int feh_cmp_width(void *file1, void *file2)
{
	return((FEH_FILE(file1)->info->width - FEH_FILE(file2)->info->width));
}

int feh_cmp_height(void *file1, void *file2)
{
	return((FEH_FILE(file1)->info->height - FEH_FILE(file2)->info->height));
}

int feh_cmp_pixels(void *file1, void *file2)
{
	return((FEH_FILE(file1)->info->pixels - FEH_FILE(file2)->info->pixels));
}

int feh_cmp_size(void *file1, void *file2)
{
	return((FEH_FILE(file1)->size - FEH_FILE(file2)->size));
}

int feh_cmp_format(void *file1, void *file2)
{
	return(strcmp(FEH_FILE(file1)->info->format, FEH_FILE(file2)->info->format));
}

void feh_prepare_filelist(void)
{
	/*
	 * list and customlist mode as well as the somewhat more fancy sort modes
	 * need access to file infos. Preloading them is also useful for
	 * list/customlist as --min-dimension/--max-dimension may filter images
	 * which should not be processed.
	 * Finally, if --min-dimension/--max-dimension (-> opt.filter_by_dimensions)
	 * is set and we're in thumbnail mode, we need to filter images first so
	 * we can create a properly sized thumbnail list.
	 */
	if (opt.list || opt.preload || opt.customlist || (opt.sort >= SORT_WIDTH)
			|| (opt.filter_by_dimensions && (opt.index || opt.thumbs || opt.bgmode))) {
		/* For these sort options, we have to preload images */
		filelist = feh_file_info_preload(filelist, TRUE);
		if (!gib_list_length(filelist))
			show_mini_usage();
	} else if (opt.sort >= SORT_SIZE) {
		/* For these sort options, we need stat(2) information on the files,
		 * but there is no need to load the images. */
		filelist = feh_file_info_preload(filelist, FALSE);
		if (!gib_list_length(filelist))
			show_mini_usage();
	}

	D(("sort mode requested is: %d\n", opt.sort));
	switch (opt.sort) {
	case SORT_NONE:
		if (opt.randomize) {
			/* Randomize the filename order */
			filelist = gib_list_randomize(filelist);
		} else if (!opt.reverse) {
			/* Let's reverse the list. Its back-to-front right now ;) */
			filelist = gib_list_reverse(filelist);
		}
		break;
	case SORT_NAME:
		filelist = gib_list_sort(filelist, feh_cmp_name);
		break;
	case SORT_FILENAME:
		filelist = gib_list_sort(filelist, feh_cmp_filename);
		break;
	case SORT_DIRNAME:
		filelist = gib_list_sort(filelist, feh_cmp_dirname);
		break;
	case SORT_MTIME:
		filelist = gib_list_sort(filelist, feh_cmp_mtime);
		break;
	case SORT_WIDTH:
		filelist = gib_list_sort(filelist, feh_cmp_width);
		break;
	case SORT_HEIGHT:
		filelist = gib_list_sort(filelist, feh_cmp_height);
		break;
	case SORT_PIXELS:
		filelist = gib_list_sort(filelist, feh_cmp_pixels);
		break;
	case SORT_SIZE:
		filelist = gib_list_sort(filelist, feh_cmp_size);
		break;
	case SORT_FORMAT:
		filelist = gib_list_sort(filelist, feh_cmp_format);
		break;
	default:
		break;
	}

	/* no point reversing a random list */
	if (opt.reverse && (opt.sort != SORT_NONE)) {
		D(("Reversing filelist as requested\n"));
		filelist = gib_list_reverse(filelist);
	}

	return;
}

int feh_write_filelist(gib_list * list, char *filename)
{
	FILE *fp;
	gib_list *l;

	if (!list || !filename || !strcmp(filename, "/dev/stdin"))
		return(0);

	errno = 0;
	if ((fp = fopen(filename, "w")) == NULL) {
		weprintf("can't write filelist %s:", filename);
		return(0);
	}

	for (l = list; l; l = l->next)
		fprintf(fp, "%s\n", (FEH_FILE(l->data)->filename));

	fclose(fp);

	return(1);
}

gib_list *feh_read_filelist(char *filename)
{
	FILE *fp;
	gib_list *list = NULL;
	char s[1024], s1[1024];
	Imlib_Load_Error err = IMLIB_LOAD_ERROR_NONE;
	Imlib_Image tmp_im;
	struct stat st;
	signed short tmp_conversion_timeout;

	if (!filename)
		return(NULL);

	/*
	 * feh_load_image will fail horribly if filename is not seekable
	 */
	tmp_conversion_timeout = opt.conversion_timeout;
	opt.conversion_timeout = -1;
	if (!stat(filename, &st) && S_ISREG(st.st_mode)) {
		tmp_im = imlib_load_image_with_error_return(filename, &err);
		if (err == IMLIB_LOAD_ERROR_NONE) {
			gib_imlib_free_image_and_decache(tmp_im);
			weprintf("Filelist file %s is an image, refusing to use it.\n"
				"Did you mix up -f and -F?", filename);
			opt.filelistfile = NULL;
			return NULL;
		}
	}
	opt.conversion_timeout = tmp_conversion_timeout;

	errno = 0;

	if (!strcmp(filename, "/dev/stdin"))
		fp = stdin;
	else
		fp = fopen(filename, "r");

	if (fp == NULL) {
		/* return quietly, as it's okay to specify a filelist file that doesn't
		   exist. In that case we create it on exit. */
		return(NULL);
	}

	for (; fgets(s, sizeof(s), fp);) {
		D(("Got line '%s'\n", s));
		s1[0] = '\0';
		sscanf(s, "%[^\r\n]", (char *) &s1);
		if (!(*s1) || (*s1 == '\n'))
			continue;
		D(("Got filename %s from filelist file\n", s1));
		/* Add it to the new list */
		list = gib_list_add_front(list, feh_file_new(s1));
	}
	if (strcmp(filename, "/dev/stdin"))
		fclose(fp);

	return(list);
}

char *feh_absolute_path(char *path)
{
	char cwd[PATH_MAX];
	char fullpath[PATH_MAX];
	char temp[PATH_MAX];
	char *ret;

	if (!path)
		return(NULL);
	if (path[0] == '/' || path_is_url(path))
		return(estrdup(path));
	/* This path is not relative. We're gonna convert it, so that a
	   filelist file can be saved anywhere and feh will still find the
	   images */
	D(("Need to convert %s to an absolute form\n", path));
	/* I SHOULD be able to just use a simple realpath() here, but dumb *
	   old Solaris's realpath doesn't return an absolute path if the
	   path you give it is relative. Linux and BSD get this right... */
	if (getcwd(cwd, sizeof(cwd)) == NULL)
		eprintf("Cannot determine working directory:");
	if ((size_t) snprintf(temp, sizeof(temp), "%s/%s", cwd, path) >= sizeof(temp))
		eprintf("Absolute path for working directory was truncated");
	if (realpath(temp, fullpath) != NULL) {
		ret = estrdup(fullpath);
	} else {
		ret = estrdup(temp);
	}
	D(("Converted path to %s\n", ret));
	return(ret);
}

void feh_save_filelist(void)
{
	char *tmpname;
	char *base_dir = "";

	if (opt.output_dir) {
		base_dir = estrjoin("", opt.output_dir, "/", NULL);
	}

	tmpname = feh_unique_filename(base_dir, "filelist");

	if (opt.output_dir) {
		free(base_dir);
	}

	if (opt.verbose)
		fprintf(stderr, "saving filelist to filename '%s'\n", tmpname);

	feh_write_filelist(filelist, tmpname);
	free(tmpname);
	return;
}

#ifdef HAVE_LIBCURL

char *feh_http_unescape(char *url)
{
	CURL *curl = curl_easy_init();
	if (!curl) {
		return NULL;
	}
	char *tmp_url = curl_easy_unescape(curl, url, 0, NULL);
	char *new_url = estrdup(tmp_url);
	curl_free(tmp_url);
	curl_easy_cleanup(curl);
	return new_url;
}

#else

char *feh_http_unescape(char *url)
{
	return NULL;
}

#endif
