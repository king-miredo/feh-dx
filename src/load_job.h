/* load_job.h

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

#ifndef LOAD_JOB_H
#define LOAD_JOB_H

#include "structs.h"

typedef enum {
	LOAD_JOB_RUNNING = 0,
	LOAD_JOB_OK,
	LOAD_JOB_FAILED
} load_job_state;

/* Start decoding file in an isolated child process.  Returns NULL if the job
 * could not be created (e.g. out of memory or fork failure). */
load_job *load_job_start(feh_file * file, int want_anim, int quiet);
/* feh-dx: decode and scale a thumbnail tile in the child process. */
load_job *load_job_start_thumb(feh_file * file, int max_w, int max_h);
load_job_state load_job_poll(load_job * job);

/* Ask the child to stop.  This does not wait for it to disappear. */
void load_job_cancel(load_job * job);

/* Release all resources.  A still running child is cancelled and reaped
 * asynchronously. */
void load_job_free(load_job * job);

/* Transfer ownership of the decoded image / animation state to the caller. */
Imlib_Image load_job_take_image(load_job * job);
#ifdef IMLIB_IMAGE_ANIMATED
feh_anim *load_job_take_anim(load_job * job);
#endif

/* Progress information for status display. */
const char *load_job_name(load_job * job);
double load_job_elapsed(load_job * job);
int load_job_phase(load_job * job);
int load_job_percent(load_job * job);
long long load_job_done(load_job * job);
long long load_job_total(load_job * job);
const char *load_job_error(load_job * job);
int load_job_was_quiet(load_job * job);

/* Number of jobs which have not finished yet. */
int feh_load_job_active(void);

/* Cancel and free every job (used at exit). */
void feh_load_job_cancel_all(void);

#endif
