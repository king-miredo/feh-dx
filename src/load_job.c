/* load_job.c

Copyright (C) 2024 Birte Kristina Friesel.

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

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "feh.h"
#include "filelist.h"
#include "load_job.h"
#include "options.h"
#include "signals.h"
#include "timers.h"
#include "thumbnail.h"
#include "winwidget.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>

#define LOAD_KILL_AFTER 2.0

enum load_phase {
	LOAD_PHASE_READ = FEH_LOAD_PHASE_READ,
	LOAD_PHASE_DECODE = FEH_LOAD_PHASE_DECODE,
	LOAD_PHASE_DONE = 3
};

struct load_progress_msg {
	int phase;
	int percent;
	long long done;
	long long total;
};

struct load_result_msg {
	int status;
	int width;
	int height;
	int has_alpha;
	long long canvas_bytes;
	char format[32];
	int frame_count;
	int frame_delay;
	int prev_flags;
	int prev_x;
	int prev_y;
	int prev_w;
	int prev_h;
	int prev_width;
	int prev_height;
	long long prev_bytes;
	long long anim_data_bytes;
	int anim_unlink;
	char anim_file[PATH_MAX];
	char error[160];
};

struct __load_job {
	struct __load_job *next;

	pid_t pid;
	int memfd;
	int prog_fd;
	int res_fd;

	feh_file *file;
	char *name;

	int want_anim;
	int quiet;
	int is_thumb;
	int thumb_w;
	int thumb_h;
	int state;
	int cancelled;
	int killed;
	int reaped;
	double started;
	double cancel_time;

	int res_off;
	int have_result;
	struct load_result_msg result;

	struct load_progress_msg progress;

	int built;
	Imlib_Image image;
#ifdef IMLIB_IMAGE_ANIMATED
	feh_anim *anim;
#endif
};

typedef struct {
	pid_t pid;
	double cancel_time;
	int killed;
} orphan_job;

static load_job *jobs = NULL;
static orphan_job *orphans = NULL;
static int orphan_count = 0;
static void cb_orphan_reap(void *data);

/* Only used in the child process. */
static int child_progress_fd = -1;
static load_job *child_job = NULL;
static char *child_tmpfile = NULL;

/*
 * Remove a temporary file created while loading in the child.  The parent
 * never sees non-animation temporaries, so the child has to clean them up
 * itself.  Animation temporaries are kept and handed over to the parent.
 */
static void child_discard_tempfile(void)
{
	if (child_tmpfile && child_job && child_job->file
			&& !(opt.keep_http && path_is_url(child_job->file->filename)))
		unlink(child_tmpfile);
	child_tmpfile = NULL;
}

static double job_now(void)
{
	return feh_get_time();
}

void feh_load_progress_report(int phase, int percent, long long done,
		long long total)
{
	struct load_progress_msg msg;
	ssize_t rc;

	if (child_progress_fd < 0)
		return;

	msg.phase = phase;
	msg.percent = percent;
	msg.done = done;
	msg.total = total;

	do {
		rc = write(child_progress_fd, &msg, sizeof(msg));
	} while (rc < 0 && errno == EINTR);
}

static void orphan_reap(void)
{
	int i = 0;

	while (i < orphan_count) {
		pid_t pid = orphans[i].pid;
		int status;

		if (waitpid(pid, &status, WNOHANG) == pid) {
			orphans[i] = orphans[--orphan_count];
			continue;
		}
		if (!orphans[i].killed
				&& job_now() - orphans[i].cancel_time > LOAD_KILL_AFTER) {
			kill(pid, SIGKILL);
			kill(-pid, SIGKILL);
			orphans[i].killed = 1;
		}
		i++;
	}
}

static void orphan_add(pid_t pid, double cancel_time)
{
	orphan_job *tmp;

	tmp = realloc(orphans, sizeof(*orphans) * (orphan_count + 1));
	if (!tmp) {
		/* Leaving a zombie behind is better than blocking here. */
		return;
	}
	orphans = tmp;
	orphans[orphan_count].pid = pid;
	orphans[orphan_count].cancel_time = cancel_time;
	orphans[orphan_count].killed = 0;
	orphan_count++;
	feh_add_timer(cb_orphan_reap, NULL, 0.05, "LOAD_ORPHAN_REAP");
}

static void cb_orphan_reap(void *data)
{
	(void) data;

	orphan_reap();
	if (orphan_count > 0)
		feh_add_timer(cb_orphan_reap, NULL, 0.05, "LOAD_ORPHAN_REAP");
}

static int create_transfer_fd(void)
{
	int fd;
#ifdef __linux__
	fd = memfd_create("feh-load", MFD_CLOEXEC);
	if (fd >= 0)
		return fd;
#endif
	{
		char tmpl[] = "/tmp/feh-load-XXXXXX";
		fd = mkstemp(tmpl);
		if (fd >= 0)
			unlink(tmpl);
	}
	return fd;
}

static void child_terminate(int signo)
{
	(void) signo;

	/* Cancellation must not leave partial downloads or conversions behind. */
	if (feh_load_tempfile)
		unlink(feh_load_tempfile);
	if (child_tmpfile && child_tmpfile != feh_load_tempfile)
		unlink(child_tmpfile);
	_exit(0);
}

/*
 * Conversion timeout: stop the helper process, but let feh_magick_load_image()
 * see the alarm and remove its temporary output itself.
 */
static void child_alarm(int signo)
{
	(void) signo;

	if (childpid)
		killpg(childpid, SIGINT);
}

static void child_reset_signals(void)
{
	struct sigaction sa;
	sigset_t set;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = SIG_DFL;
	sigemptyset(&sa.sa_mask);

	sigaction(SIGALRM, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGPIPE, &sa, NULL);
	sigaction(SIGQUIT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGUSR1, &sa, NULL);
	sigaction(SIGUSR2, &sa, NULL);
	sigaction(SIGTTIN, &sa, NULL);

	/* The parent may close the progress pipe while cancelling.  A write
	 * must fail with EPIPE instead of killing the child before it has
	 * removed its temporary files. */
	sa.sa_handler = SIG_IGN;
	sigaction(SIGPIPE, &sa, NULL);

	sa.sa_handler = child_alarm;
	sigaction(SIGALRM, &sa, NULL);

	sa.sa_handler = child_terminate;
	sigaction(SIGHUP, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGQUIT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);

	sigemptyset(&set);
	sigprocmask(SIG_SETMASK, &set, NULL);

	sig_exit = 0;
	sig_received = 0;
}

static int child_progress_cb(Imlib_Image im, char percent,
		int update_x, int update_y, int update_w, int update_h)
{
	(void) im;
	(void) update_x;
	(void) update_y;
	(void) update_w;
	(void) update_h;

	feh_load_progress_report(LOAD_PHASE_DECODE,
			(int) (unsigned char) percent, percent, 100);
	/* Imlib2 aborts the loader when this returns 0. */
	return 1;
}

/*
 * Read the file once, reporting progress as we go.  Up to FEH_LOAD_MEM_MAX the
 * data is returned so the decoder can use it directly; that way a file on a
 * slow share is transferred once instead of once for the progress bar and
 * again for the decoder.  Larger files return NULL and are loaded from the
 * path as before.
 */
static unsigned char *child_read_file(const char *filename, size_t * size_out)
{
	struct stat st;
	unsigned char *buf;
	long long done = 0;
	long long total;
	int fd;

	*size_out = 0;

	if (path_is_url((char *)filename))
		return NULL;

	fd = open(filename, O_RDONLY);
	if (fd < 0)
		return NULL;

	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
		close(fd);
		return NULL;
	}

	total = (long long) st.st_size;
	if (total > FEH_LOAD_MEM_MAX) {
		close(fd);
		return NULL;
	}

	buf = malloc((size_t) total);
	if (!buf) {
		close(fd);
		return NULL;
	}

	while (done < total) {
		ssize_t got;

		got = read(fd, buf + done, (size_t) (total - done));
		if (got < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (got == 0)
			break;
		done += got;
		feh_load_progress_report(LOAD_PHASE_READ,
				(int) (done * 100 / total), done, total);
	}
	close(fd);

	if (done <= 0) {
		free(buf);
		return NULL;
	}

	*size_out = (size_t) done;
	return buf;
}

static void child_send_result(int fd, struct load_result_msg *result)
{
	ssize_t rc;

	do {
		rc = write(fd, result, sizeof(*result));
	} while (rc < 0 && errno == EINTR);
}

static void child_fail(int fd, struct load_result_msg *result, int status,
		const char *message)
{
	result->status = status;
	snprintf(result->error, sizeof(result->error), "%s", message);
	child_send_result(fd, result);
	child_discard_tempfile();
	_exit(0);
}

static void child_scale_thumb(load_job * job, Imlib_Image * image)
{
	Imlib_Image src = *image;
	Imlib_Image scaled;
	int iw, ih, tw, th;
	double ratio;

	if (!src || !job->is_thumb)
		return;
	imlib_context_set_image(src);
	iw = imlib_image_get_width();
	ih = imlib_image_get_height();
	if (iw <= 0 || ih <= 0)
		return;

	if (opt.aspect) {
		ratio = (double) job->thumb_w / (double) iw;
		if ((double) job->thumb_h / (double) ih < ratio)
			ratio = (double) job->thumb_h / (double) ih;
		if (!opt.stretch && ratio > 1.0)
			ratio = 1.0;
		tw = (int) (iw * ratio + 0.5);
		th = (int) (ih * ratio + 0.5);
	} else {
		tw = job->thumb_w;
		th = job->thumb_h;
		if (!opt.stretch) {
			if (tw > iw)
				tw = iw;
			if (th > ih)
				th = ih;
		}
	}
	if (tw < 1)
		tw = 1;
	if (th < 1)
		th = 1;
	if (tw == iw && th == ih) {
		if (opt.alpha) {
			DATA8 atab[256];
			imlib_context_set_image(src);
			gib_imlib_image_set_has_alpha(src, 1);
			memset(atab, opt.alpha_level, sizeof(atab));
			gib_imlib_apply_color_modifier_to_rectangle(src, 0, 0,
					iw, ih, NULL, NULL, NULL, atab);
		}
		return;
	}

	scaled = gib_imlib_create_cropped_scaled_image(src, 0, 0, iw, ih,
			tw, th, 1);
	if (!scaled)
		return;
	if (opt.alpha) {
		DATA8 atab[256];
		imlib_context_set_image(scaled);
		gib_imlib_image_set_has_alpha(scaled, 1);
		memset(atab, opt.alpha_level, sizeof(atab));
		gib_imlib_apply_color_modifier_to_rectangle(scaled, 0, 0, tw, th,
				NULL, NULL, NULL, atab);
	}
	gib_imlib_free_image_and_decache(src);
	*image = scaled;
}

static void child_serialize(load_job * job, Imlib_Image image
#ifdef IMLIB_IMAGE_ANIMATED
		, feh_anim * anim
#endif
		)
{
	struct load_result_msg *result = &job->result;
	const char *format;
	unsigned char *mapped = NULL;
	void *pixels;
	long long total;
	int width, height;

	memset(result, 0, sizeof(*result));

	imlib_context_set_image(image);
	width = imlib_image_get_width();
	height = imlib_image_get_height();
	format = imlib_image_format();

	result->width = width;
	result->height = height;
	result->has_alpha = imlib_image_has_alpha() ? 1 : 0;
	result->canvas_bytes = (long long) width * height * 4;
	if (format)
		snprintf(result->format, sizeof(result->format), "%s", format);

#ifdef IMLIB_IMAGE_ANIMATED
	if (anim) {
		result->frame_count = anim->frame_count;
		result->frame_delay = anim->frame_delay;
		result->prev_flags = anim->prev_flags;
		result->prev_x = anim->prev_x;
		result->prev_y = anim->prev_y;
		result->prev_w = anim->prev_w;
		result->prev_h = anim->prev_h;
		result->anim_unlink = anim->unlink;
		/* A conversion/HTTP temporary file was never visible to the parent,
		 * so hand it over with the animation and let the parent remove it. */
		if (anim->file && child_tmpfile
				&& !strcmp(anim->file, child_tmpfile)
				&& !(opt.keep_http && job->file
					&& path_is_url(job->file->filename)))
			result->anim_unlink = 1;
		if (anim->file)
			snprintf(result->anim_file, sizeof(result->anim_file), "%s",
					anim->file);

		if (anim->prev_im) {
			imlib_context_set_image(anim->prev_im);
			result->prev_width = imlib_image_get_width();
			result->prev_height = imlib_image_get_height();
			result->prev_bytes =
			    (long long) result->prev_width * result->prev_height * 4;
		}
		if (anim->buf && anim->buf->data && anim->buf->size)
			result->anim_data_bytes = (long long) anim->buf->size;
	}
#endif

	total = result->canvas_bytes + result->prev_bytes
		+ result->anim_data_bytes;
	if (total <= 0)
		child_fail(job->res_fd, result, 2, "empty image");

	if (ftruncate(job->memfd, (off_t) total) != 0)
		child_fail(job->res_fd, result, 2, "ftruncate failed");

	mapped = mmap(NULL, (size_t) total, PROT_READ | PROT_WRITE,
			MAP_SHARED, job->memfd, 0);
	if (mapped == MAP_FAILED)
		child_fail(job->res_fd, result, 2, "mmap failed");

	imlib_context_set_image(image);
	pixels = imlib_image_get_data_for_reading_only();
	if (!pixels)
		child_fail(job->res_fd, result, 2, "image data unavailable");
	memcpy(mapped, pixels, (size_t) result->canvas_bytes);

#ifdef IMLIB_IMAGE_ANIMATED
	if (result->prev_bytes > 0 && anim && anim->prev_im) {
		imlib_context_set_image(anim->prev_im);
		pixels = imlib_image_get_data_for_reading_only();
		if (!pixels)
			child_fail(job->res_fd, result, 2, "frame data unavailable");
		memcpy(mapped + result->canvas_bytes, pixels,
				(size_t) result->prev_bytes);
	}
	if (result->anim_data_bytes > 0 && anim && anim->buf
			&& anim->buf->data) {
		memcpy(mapped + result->canvas_bytes + result->prev_bytes,
				anim->buf->data,
				(size_t) result->anim_data_bytes);
	}
#endif

	munmap(mapped, (size_t) total);

	result->status = 0;
	feh_load_progress_report(LOAD_PHASE_DONE, 100, total, total);
	child_send_result(job->res_fd, result);
}

static void child_main(load_job * job)
{
	Imlib_Context ctx;
	Imlib_Image image = NULL;
#ifdef IMLIB_IMAGE_ANIMATED
	feh_anim *anim = NULL;
#endif
	unsigned char *file_data = NULL;
	size_t file_data_len = 0;
	int ok;
	int cache_hit = 0;

	/* Drop inherited temporary-file state before installing the cleanup
	 * handler, so a stray SIGTERM cannot unlink a parent conversion cache
	 * entry. */
	feh_load_tempfile = NULL;

	child_reset_signals();

	/* Give the child its own process group so cancellation also reaches
	 * dcraw / ImageMagick helper processes. */
	setpgid(0, 0);

	child_job = job;
	/* Do not reuse temporary files inherited from the parent: they belong to
	 * its conversion cache and may still be referenced there. */
	conversion_cache = NULL;

	child_progress_fd = job->prog_fd;
	fcntl(child_progress_fd, F_SETFL, O_NONBLOCK);

	/* Speculative previews may point at a directory; the scanner will report
	 * any real problem with the file itself. */
	if (job->quiet)
		opt.quiet = 1;

	ctx = imlib_context_new();
	if (ctx)
		imlib_context_push(ctx);

	imlib_context_set_progress_function(child_progress_cb);
	imlib_context_set_progress_granularity(1);

	if (job->is_thumb && opt.cache_thumbnails &&
			feh_thumbnail_cache_read(job->file, &image, NULL, NULL)) {
		ok = (image != NULL);
		cache_hit = 1;
	} else {
		file_data = child_read_file(job->file->filename, &file_data_len);
		if (file_data)
			feh_load_image_set_memory(file_data, file_data_len);
#ifdef IMLIB_IMAGE_ANIMATED
		if (job->want_anim)
			ok = feh_load_image_anim(&image, job->file, &anim);
		else
			ok = feh_load_image(&image, job->file);
#else
		(void) job->want_anim;
		ok = feh_load_image(&image, job->file);
#endif
	}

	imlib_context_set_progress_function(NULL);

	child_tmpfile = feh_load_tempfile;
	feh_load_tempfile = NULL;
	if (opt.keep_http && path_is_url(job->file->filename))
		child_tmpfile = NULL;

	if (!ok || !image) {
		memset(&job->result, 0, sizeof(job->result));
		child_fail(job->res_fd, &job->result, 1, "could not load image");
	}

	if (job->is_thumb) {
		if (!cache_hit && opt.cache_thumbnails) {
			int ow, oh;
			imlib_context_set_image(image);
			ow = imlib_image_get_width();
			oh = imlib_image_get_height();
			feh_thumbnail_cache_save(job->file, image, ow, oh);
		}
		child_scale_thumb(job, &image);
	}

#ifdef IMLIB_IMAGE_ANIMATED
	if (anim && file_data) {
		feh_anim_set_data(anim, file_data, file_data_len);
		file_data = NULL;
		file_data_len = 0;
	}
#endif
	free(file_data);
	feh_load_image_set_memory(NULL, 0);

	child_serialize(job, image
#ifdef IMLIB_IMAGE_ANIMATED
			, anim
#endif
			);

#ifdef IMLIB_IMAGE_ANIMATED
	if (anim)
		child_tmpfile = NULL;	/* the parent owns it now */
	else
#endif
		child_discard_tempfile();

	/* Do not free the image or animation: the parser may still need its
	 * temporary file for later animation frames.  _exit() leaves it alone. */
	_exit(0);
}

static load_job *load_job_start_full(feh_file * file, int want_anim, int quiet,
		int is_thumb, int thumb_w, int thumb_h)
{
	load_job *job;
	int prog_pipe[2];
	int res_pipe[2];
	pid_t pid;

	if (!file || !file->filename)
		return NULL;

	orphan_reap();

	job = calloc(1, sizeof(*job));
	if (!job)
		return NULL;

	job->memfd = create_transfer_fd();
	if (job->memfd < 0)
		goto fail;
	fcntl(job->memfd, F_SETFD, FD_CLOEXEC);

	if (pipe(prog_pipe) != 0)
		goto fail;
	if (pipe(res_pipe) != 0) {
		close(prog_pipe[0]);
		close(prog_pipe[1]);
		goto fail;
	}
	fcntl(prog_pipe[0], F_SETFD, FD_CLOEXEC);
	fcntl(prog_pipe[1], F_SETFD, FD_CLOEXEC);
	fcntl(res_pipe[0], F_SETFD, FD_CLOEXEC);
	fcntl(res_pipe[1], F_SETFD, FD_CLOEXEC);

	job->file = file;
	job->name = estrdup(file->name);
	job->want_anim = want_anim;
	job->quiet = quiet;
	job->is_thumb = is_thumb;
	job->thumb_w = thumb_w > 0 ? thumb_w : 1;
	job->thumb_h = thumb_h > 0 ? thumb_h : 1;
	job->state = LOAD_JOB_RUNNING;
	job->started = job_now();

	pid = fork();
	if (pid < 0) {
		close(prog_pipe[0]);
		close(prog_pipe[1]);
		close(res_pipe[0]);
		close(res_pipe[1]);
		goto fail;
	}

	if (pid == 0) {
		close(prog_pipe[0]);
		close(res_pipe[0]);
		job->prog_fd = prog_pipe[1];
		job->res_fd = res_pipe[1];
		child_main(job);
		_exit(1);
	}

	close(prog_pipe[1]);
	close(res_pipe[1]);

	job->pid = pid;
	job->prog_fd = prog_pipe[0];
	job->res_fd = res_pipe[0];
	fcntl(job->prog_fd, F_SETFL, O_NONBLOCK);
	fcntl(job->res_fd, F_SETFL, O_NONBLOCK);

	job->next = jobs;
	jobs = job;

	return job;

fail:
	if (job) {
		if (job->memfd >= 0)
			close(job->memfd);
		if (job->name)
			free(job->name);
		free(job);
	}
	return NULL;
}

load_job *load_job_start(feh_file * file, int want_anim, int quiet)
{
	return load_job_start_full(file, want_anim, quiet, 0, 0, 0);
}

load_job *load_job_start_thumb(feh_file * file, int max_w, int max_h)
{
	return load_job_start_full(file, 0, 1, 1, max_w, max_h);
}

static void job_drain_progress(load_job * job)
{
	struct load_progress_msg msg;

	for (;;) {
		ssize_t rc = read(job->prog_fd, &msg, sizeof(msg));

		if (rc != (ssize_t) sizeof(msg))
			break;
		job->progress = msg;
	}
}

static void job_drain_result(load_job * job)
{
	for (;;) {
		ssize_t rc;

		if (job->res_off >= (int) sizeof(job->result))
			break;
		rc = read(job->res_fd,
				((char *) &job->result) + job->res_off,
				sizeof(job->result) - job->res_off);
		if (rc > 0) {
			job->res_off += rc;
			if (job->res_off == (int) sizeof(job->result))
				job->have_result = 1;
			continue;
		}
		break;
	}
}

load_job_state load_job_poll(load_job * job)
{
	int status;

	if (!job)
		return LOAD_JOB_FAILED;

	orphan_reap();

	if (job->state != LOAD_JOB_RUNNING)
		return job->state;

	job_drain_progress(job);
	job_drain_result(job);

	if (job->have_result) {
		if (!job->reaped) {
			if (waitpid(job->pid, &status, WNOHANG) == job->pid)
				job->reaped = 1;
		}
		job->state = job->result.status == 0 ? LOAD_JOB_OK : LOAD_JOB_FAILED;
		return job->state;
	}

	if (!job->reaped) {
		pid_t rc = waitpid(job->pid, &status, WNOHANG);

		if (rc == job->pid) {
			job->reaped = 1;
			job_drain_result(job);
			if (!job->have_result)
				job->state = LOAD_JOB_FAILED;
			else
				job->state =
				    job->result.status == 0 ? LOAD_JOB_OK : LOAD_JOB_FAILED;
			return job->state;
		}
	}

	if (job->cancelled) {
		if (!job->killed && job_now() - job->cancel_time > LOAD_KILL_AFTER) {
			kill(job->pid, SIGKILL);
			job->killed = 1;
		}
		return LOAD_JOB_RUNNING;
	}

	return LOAD_JOB_RUNNING;
}

void load_job_cancel(load_job * job)
{
	if (!job || job->state != LOAD_JOB_RUNNING || job->cancelled)
		return;

	job->cancelled = 1;
	job->cancel_time = job_now();

	if (job->pid > 0) {
		kill(job->pid, SIGTERM);
		/* Also terminate helper processes in the child's process group. */
		kill(-job->pid, SIGTERM);
	}
}

static void job_remove_from_list(load_job * job)
{
	load_job **p = &jobs;

	while (*p) {
		if (*p == job) {
			*p = job->next;
			return;
		}
		p = &(*p)->next;
	}
}

void load_job_free(load_job * job)
{
	if (!job)
		return;

	if (job->state == LOAD_JOB_RUNNING)
		load_job_cancel(job);

	if (job->image) {
		imlib_context_set_image(job->image);
		imlib_free_image();
		job->image = NULL;
	}
#ifdef IMLIB_IMAGE_ANIMATED
	if (job->anim) {
		feh_anim_free(job->anim);
		job->anim = NULL;
	}
#endif

	if (job->prog_fd >= 0)
		close(job->prog_fd);
	if (job->res_fd >= 0)
		close(job->res_fd);
	if (job->memfd >= 0)
		close(job->memfd);

	if (!job->reaped && job->pid > 0)
		orphan_add(job->pid, job->cancelled ? job->cancel_time : job_now());

	job_remove_from_list(job);

	free(job->name);
	free(job);
}

static int job_build_images(load_job * job)
{
	struct load_result_msg *result;
	unsigned char *mapped;
	size_t total;
	Imlib_Image image;
#ifdef IMLIB_IMAGE_ANIMATED
	Imlib_Image prev = NULL;
	unsigned char *anim_data = NULL;
#endif

	if (job->built)
		return job->built > 0;

	/* Mark the build as failed up front; only a successful build flips this
	 * to a positive value.  load_job_take_image() and load_job_take_anim()
	 * both call this function, so a second call must report the outcome of
	 * the first build instead of failing because nothing is left to do. */
	job->built = -1;

	if (!job->have_result || job->result.status != 0)
		return 0;

	result = &job->result;
	if (result->canvas_bytes < 0 || result->prev_bytes < 0
			|| result->anim_data_bytes < 0)
		return 0;
	total = (size_t) result->canvas_bytes + (size_t) result->prev_bytes
		+ (size_t) result->anim_data_bytes;
	if (total == 0)
		return 0;

	mapped = mmap(NULL, total, PROT_READ, MAP_SHARED, job->memfd, 0);
	if (mapped == MAP_FAILED)
		return 0;

	image = imlib_create_image_using_copied_data(result->width,
			result->height, (DATA32 *) mapped);
	if (!image) {
		munmap(mapped, total);
		return 0;
	}

	imlib_context_set_image(image);
	if (result->format[0])
		imlib_image_set_format(result->format);
	imlib_image_set_has_alpha(result->has_alpha);

#ifdef IMLIB_IMAGE_ANIMATED
	if (result->prev_bytes > 0 && result->prev_width > 0
			&& result->prev_height > 0) {
		prev = imlib_create_image_using_copied_data(result->prev_width,
				result->prev_height, (DATA32 *) (mapped + result->canvas_bytes));
		if (prev) {
			imlib_context_set_image(prev);
			imlib_image_set_has_alpha(1);
		}
	}

	if (result->frame_count > 1) {
		if (result->anim_unlink && result->anim_file[0])
			add_file_to_rm_filelist(result->anim_file);
		job->anim = feh_anim_from_meta(
				result->anim_file[0] ? result->anim_file :
				job->file->filename,
				result->anim_unlink,
				result->frame_count,
				result->frame_delay,
				result->prev_flags,
				result->prev_x,
				result->prev_y,
				result->prev_w,
				result->prev_h,
				prev);
		if (job->anim && result->anim_data_bytes > 0) {
			anim_data = malloc((size_t) result->anim_data_bytes);
			if (anim_data) {
				memcpy(anim_data,
					mapped + result->canvas_bytes
						+ result->prev_bytes,
					(size_t) result->anim_data_bytes);
				feh_anim_set_data(job->anim, anim_data,
						(size_t) result->anim_data_bytes);
			}
		}
		if (!job->anim && prev) {
			imlib_context_set_image(prev);
			imlib_free_image();
			prev = NULL;
		}
	} else if (prev) {
		imlib_context_set_image(prev);
		imlib_free_image();
		prev = NULL;
	}
#endif

	munmap(mapped, total);

	job->built = 1;
	job->image = image;
	return 1;
}

Imlib_Image load_job_take_image(load_job * job)
{
	Imlib_Image image;

	if (!job || job->state != LOAD_JOB_OK)
		return NULL;

	if (!job_build_images(job))
		return NULL;

	image = job->image;
	job->image = NULL;
	return image;
}

#ifdef IMLIB_IMAGE_ANIMATED
feh_anim *load_job_take_anim(load_job * job)
{
	feh_anim *anim;

	if (!job || job->state != LOAD_JOB_OK)
		return NULL;

	if (!job_build_images(job))
		return NULL;

	anim = job->anim;
	job->anim = NULL;
	return anim;
}
#endif

const char *load_job_name(load_job * job)
{
	return job ? job->name : "";
}

double load_job_elapsed(load_job * job)
{
	return job ? job_now() - job->started : 0.0;
}

int load_job_phase(load_job * job)
{
	return job ? job->progress.phase : 0;
}

int load_job_percent(load_job * job)
{
	return job ? job->progress.percent : -1;
}

long long load_job_done(load_job * job)
{
	return job ? job->progress.done : 0;
}

long long load_job_total(load_job * job)
{
	return job ? job->progress.total : 0;
}

const char *load_job_error(load_job * job)
{
	if (!job || !job->have_result)
		return "";
	return job->result.error;
}

int load_job_was_quiet(load_job * job)
{
	return job ? job->quiet : 0;
}

int feh_load_job_active(void)
{
	return jobs != NULL;
}

void feh_load_job_cancel_all(void)
{
	load_job *job = jobs;

	while (job) {
		load_job *next = job->next;

		load_job_cancel(job);
		load_job_free(job);
		job = next;
	}

	feh_remove_timer_by_name("LOAD_ORPHAN_REAP");
	orphan_reap();
	free(orphans);
	orphans = NULL;
	orphan_count = 0;
}
