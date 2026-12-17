/* imagecache.h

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

#ifndef IMAGECACHE_H
#define IMAGECACHE_H

#include "structs.h"

/* Look up a decoded image.  Returns a copy owned by the caller, or NULL on a
 * miss.  A cached animation state is returned through anim_out. */
Imlib_Image feh_image_cache_get(const char *path
#ifdef IMLIB_IMAGE_ANIMATED
		, feh_anim ** anim_out
#endif
		);

/* Store a copy of a decoded image (and animation state, if any). */
void feh_image_cache_put(const char *path, Imlib_Image image
#ifdef IMLIB_IMAGE_ANIMATED
		, const feh_anim * anim
#endif
		);

/* Look up a small preview of a decoded image.  Returns a copy owned by the
 * caller, or NULL on a miss. */
Imlib_Image feh_preview_cache_get(const char *path);

/* Return non-zero if path is currently cached (no copy is made). */
int feh_image_cache_has(const char *path);

/* Forget a single entry, e.g. before reloading a file from disk. */
void feh_image_cache_drop(const char *path);

void feh_image_cache_reset(void);
size_t feh_image_cache_size(void);
size_t feh_image_cache_limit(void);

#endif
