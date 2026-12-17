/* imagecache.c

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

/*
 * Small LRU cache for decoded images.
 *
 * Loading an image from a slow filesystem (or decoding a large one) can take
 * a long time, and the viewer is often used to flip back and forth between a
 * few files.  Keep the decoded result around so revisiting a file is
 * immediate.  Entries are keyed by filename only; feh-dx has an explicit
 * reload command, and cached images are marked in the window title so a file
 * that changed on disk does not silently show stale contents.
 *
 * The default budget is 128 MiB and can be changed with --image-cache-size
 * or FEH_IMAGE_CACHE_MB (0 disables the cache).  The command line option
 * takes precedence.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "feh.h"
#include "imagecache.h"
#include "options.h"
#include "winwidget.h"

#include <stdlib.h>
#include <string.h>

#define DEFAULT_CACHE_MB 128
#define DEFAULT_PREVIEW_CACHE_MB 16
#define PREVIEW_MAX_DIM 256

typedef struct cache_entry {
	struct cache_entry *next;
	struct cache_entry *prev;
	char *path;
	Imlib_Image im;
#ifdef IMLIB_IMAGE_ANIMATED
	feh_anim *anim;
#endif
	size_t bytes;
} cache_entry;

static cache_entry *cache_head = NULL;
static cache_entry *cache_tail = NULL;
static size_t cache_bytes = 0;
static size_t cache_limit = 0;
static int cache_ready = 0;

typedef struct preview_entry {
	struct preview_entry *next;
	struct preview_entry *prev;
	char *path;
	Imlib_Image im;
	size_t bytes;
} preview_entry;

static preview_entry *preview_head = NULL;
static preview_entry *preview_tail = NULL;
static size_t preview_bytes = 0;
static size_t preview_limit = 0;

static long cache_env_mb(const char *name, long fallback)
{
	const char *env = getenv(name);
	char *end = NULL;
	long parsed;

	if (!env || !*env)
		return fallback;
	parsed = strtol(env, &end, 10);
	if (!end || *end != '\0' || parsed < 0)
		return fallback;
	return parsed;
}

static void cache_init(void)
{
	long mb;

	if (cache_ready)
		return;
	cache_ready = 1;

	if (opt.image_cache_size >= 0)
		mb = opt.image_cache_size;
	else
		mb = cache_env_mb("FEH_IMAGE_CACHE_MB", DEFAULT_CACHE_MB);
	cache_limit = (size_t) mb * 1024 * 1024;

	/* Keep the preview cache off when the image cache is disabled. */
	if (!cache_limit) {
		preview_limit = 0;
		return;
	}
	mb = cache_env_mb("FEH_PREVIEW_CACHE_MB", DEFAULT_PREVIEW_CACHE_MB);
	preview_limit = (size_t) mb * 1024 * 1024;
}

static void cache_unlink_entry(cache_entry *entry)
{
	if (entry->prev)
		entry->prev->next = entry->next;
	else
		cache_head = entry->next;
	if (entry->next)
		entry->next->prev = entry->prev;
	else
		cache_tail = entry->prev;

	cache_bytes -= entry->bytes;
	entry->next = NULL;
	entry->prev = NULL;
}

static void cache_entry_free(cache_entry *entry, Imlib_Image restore)
{
	if (!entry)
		return;

	if (entry->im)
		gib_imlib_free_image_and_decache(entry->im);
#ifdef IMLIB_IMAGE_ANIMATED
	if (entry->anim)
		feh_anim_free(entry->anim);
#endif
	free(entry->path);
	free(entry);

	if (restore)
		imlib_context_set_image(restore);
}

static void cache_evict_to_fit(size_t wanted)
{
	Imlib_Image restore = imlib_context_get_image();

	while (cache_tail && cache_bytes + wanted > cache_limit) {
		cache_entry *victim = cache_tail;

		cache_unlink_entry(victim);
		cache_entry_free(victim, restore);
	}
}

static cache_entry *cache_find(const char *path)
{
	cache_entry *entry;

	for (entry = cache_head; entry; entry = entry->next)
		if (!strcmp(entry->path, path))
			return entry;

	return NULL;
}

static void cache_make_head(cache_entry *entry)
{
	if (entry == cache_head)
		return;

	cache_unlink_entry(entry);
	entry->prev = NULL;
	entry->next = cache_head;
	if (cache_head)
		cache_head->prev = entry;
	cache_head = entry;
	if (!cache_tail)
		cache_tail = entry;

	cache_bytes += entry->bytes;
}

static void preview_unlink_entry(preview_entry *entry)
{
	if (entry->prev)
		entry->prev->next = entry->next;
	else
		preview_head = entry->next;
	if (entry->next)
		entry->next->prev = entry->prev;
	else
		preview_tail = entry->prev;

	preview_bytes -= entry->bytes;
	entry->next = NULL;
	entry->prev = NULL;
}

static void preview_entry_free(preview_entry *entry, Imlib_Image restore)
{
	if (!entry)
		return;

	if (entry->im) {
		imlib_context_set_image(entry->im);
		imlib_free_image_and_decache();
	}
	free(entry->path);
	free(entry);

	if (restore)
		imlib_context_set_image(restore);
}

static void preview_make_head(preview_entry *entry)
{
	if (entry == preview_head)
		return;

	preview_unlink_entry(entry);
	entry->prev = NULL;
	entry->next = preview_head;
	if (preview_head)
		preview_head->prev = entry;
	preview_head = entry;
	if (!preview_tail)
		preview_tail = entry;

	preview_bytes += entry->bytes;
}

static preview_entry *preview_find(const char *path)
{
	preview_entry *entry;

	for (entry = preview_head; entry; entry = entry->next)
		if (!strcmp(entry->path, path))
			return entry;
	return NULL;
}

static void preview_evict_to_fit(size_t wanted, Imlib_Image restore)
{
	while (preview_tail && preview_bytes + wanted > preview_limit) {
		preview_entry *victim = preview_tail;

		preview_unlink_entry(victim);
		preview_entry_free(victim, restore);
	}
}

static void preview_cache_reset(void)
{
	Imlib_Image restore = imlib_context_get_image();

	while (preview_head) {
		preview_entry *entry = preview_head;

		preview_unlink_entry(entry);
		preview_entry_free(entry, restore);
	}
	preview_bytes = 0;
	preview_head = NULL;
	preview_tail = NULL;
}

static void preview_cache_store(const char *path, Imlib_Image image,
		int width, int height, int alpha)
{
	Imlib_Image restore;
	Imlib_Image scaled;
	preview_entry *entry;
	size_t bytes;
	int nw, nh;

	if (!path || !image || !preview_limit || width <= 0 || height <= 0)
		return;

	if (width >= height) {
		nw = PREVIEW_MAX_DIM;
		nh = (int) (((double) height * PREVIEW_MAX_DIM) / width + 0.5);
	} else {
		nh = PREVIEW_MAX_DIM;
		nw = (int) (((double) width * PREVIEW_MAX_DIM) / height + 0.5);
	}
	if (nw < 1)
		nw = 1;
	if (nh < 1)
		nh = 1;
	if (width <= PREVIEW_MAX_DIM && height <= PREVIEW_MAX_DIM) {
		nw = width;
		nh = height;
	}

	bytes = (size_t) nw * (size_t) nh * 4;
	if (!bytes || bytes > preview_limit / 2)
		return;

	restore = imlib_context_get_image();

	entry = preview_find(path);
	if (entry) {
		preview_unlink_entry(entry);
		preview_entry_free(entry, restore);
	}

	preview_evict_to_fit(bytes, restore);

	scaled = gib_imlib_create_cropped_scaled_image(image, 0, 0, width,
			height, nw, nh, 1);
	if (!scaled) {
		if (restore)
			imlib_context_set_image(restore);
		return;
	}

	imlib_context_set_image(scaled);
	imlib_image_set_has_alpha(alpha);

	entry = calloc(1, sizeof(*entry));
	if (!entry) {
		imlib_free_image_and_decache();
		if (restore)
			imlib_context_set_image(restore);
		return;
	}

	entry->path = estrdup((char *) path);
	entry->im = scaled;
	entry->bytes = bytes;

	entry->next = preview_head;
	if (preview_head)
		preview_head->prev = entry;
	preview_head = entry;
	if (!preview_tail)
		preview_tail = entry;

	preview_bytes += bytes;

	if (restore)
		imlib_context_set_image(restore);
}

static void preview_cache_drop(const char *path)
{
	Imlib_Image restore;
	preview_entry *entry;

	if (!path)
		return;
	entry = preview_find(path);
	if (!entry)
		return;

	restore = imlib_context_get_image();
	preview_unlink_entry(entry);
	preview_entry_free(entry, restore);
}

Imlib_Image feh_preview_cache_get(const char *path)
{
	Imlib_Image restore;
	Imlib_Image image;
	preview_entry *entry;
	int alpha;

	if (!path)
		return NULL;

	cache_init();
	if (!preview_limit)
		return NULL;

	entry = preview_find(path);
	if (!entry)
		return NULL;

	restore = imlib_context_get_image();
	imlib_context_set_image(entry->im);
	alpha = imlib_image_has_alpha();
	image = imlib_clone_image();
	if (image) {
		imlib_context_set_image(image);
		imlib_image_set_has_alpha(alpha);
	}
	if (restore)
		imlib_context_set_image(restore);

	if (!image)
		return NULL;

	preview_make_head(entry);
	return image;
}

void feh_image_cache_reset(void)
{
	Imlib_Image restore = imlib_context_get_image();

	cache_init();

	while (cache_head) {
		cache_entry *entry = cache_head;

		cache_unlink_entry(entry);
		cache_entry_free(entry, restore);
	}

	cache_bytes = 0;
	cache_head = NULL;
	cache_tail = NULL;

	preview_cache_reset();
}

size_t feh_image_cache_size(void)
{
	cache_init();
	return cache_bytes;
}

size_t feh_image_cache_limit(void)
{
	cache_init();
	return cache_limit;
}

Imlib_Image feh_image_cache_get(const char *path
#ifdef IMLIB_IMAGE_ANIMATED
		, feh_anim ** anim_out
#endif
		)
{
	Imlib_Image restore;
	Imlib_Image image;
	cache_entry *entry;
	char *format = NULL;
	int alpha;
	int width, height;

#ifdef IMLIB_IMAGE_ANIMATED
	if (anim_out)
		*anim_out = NULL;
#endif

	if (!path)
		return NULL;

	cache_init();
	if (!cache_limit)
		return NULL;

	entry = cache_find(path);
	if (!entry)
		return NULL;

	restore = imlib_context_get_image();

	imlib_context_set_image(entry->im);
	alpha = imlib_image_has_alpha();
	if (imlib_image_format())
		format = estrdup((char *) imlib_image_format());

	image = imlib_clone_image();
	if (image) {
		imlib_context_set_image(image);
		width = imlib_image_get_width();
		height = imlib_image_get_height();
		if (width <= 0 || height <= 0) {
			imlib_free_image_and_decache();
			image = NULL;
		} else {
			if (format)
				imlib_image_set_format(format);
			imlib_image_set_has_alpha(alpha);
		}
	}

	free(format);

#ifdef IMLIB_IMAGE_ANIMATED
	if (image && anim_out && entry->anim)
		*anim_out = feh_anim_clone(entry->anim);
#endif

	if (restore)
		imlib_context_set_image(restore);

	if (!image)
		return NULL;

	cache_make_head(entry);
	return image;
}

void feh_image_cache_put(const char *path, Imlib_Image image
#ifdef IMLIB_IMAGE_ANIMATED
		, const feh_anim * anim
#endif
		)
{
	Imlib_Image restore;
	Imlib_Image clone;
	cache_entry *entry;
	size_t bytes;
	const char *fmt;
	char *format = NULL;
	int width, height, alpha;

	if (!path || !image)
		return;

	cache_init();
	if (!cache_limit)
		return;

#ifdef IMLIB_IMAGE_ANIMATED
	/* Animation frames are read back from a file; a converted temporary
	 * file is deleted as soon as the animation is freed, so it cannot be
	 * cached. */
	if (anim && anim->unlink)
		return;
#endif

	restore = imlib_context_get_image();

	imlib_context_set_image(image);
	width = imlib_image_get_width();
	height = imlib_image_get_height();
	alpha = imlib_image_has_alpha();
	fmt = imlib_image_format();
	if (fmt)
		format = estrdup((char *) fmt);
	bytes = (size_t) width * (size_t) height * 4;
#ifdef IMLIB_IMAGE_ANIMATED
	if (anim && anim->buf)
		bytes += anim->buf->size;
#endif

	/* Keep a small preview even when the full image is too large for the
	 * main cache or gets evicted later. */
	preview_cache_store(path, image, width, height, alpha);

	/* Do not let a single huge image evict everything else. */
	if (width <= 0 || height <= 0 || bytes == 0 || bytes > cache_limit / 2) {
		free(format);
		if (restore)
			imlib_context_set_image(restore);
		return;
	}

	entry = cache_find(path);
	if (entry) {
		cache_unlink_entry(entry);
		cache_entry_free(entry, restore);
	}

	cache_evict_to_fit(bytes);

	imlib_context_set_image(image);
	clone = imlib_clone_image();
	if (!clone) {
		free(format);
		if (restore)
			imlib_context_set_image(restore);
		return;
	}

	imlib_context_set_image(clone);
	if (format)
		imlib_image_set_format(format);
	imlib_image_set_has_alpha(alpha);
	free(format);

	entry = calloc(1, sizeof(*entry));
	if (!entry) {
		gib_imlib_free_image_and_decache(clone);
		if (restore)
			imlib_context_set_image(restore);
		return;
	}

	entry->path = estrdup((char *) path);
	entry->im = clone;
	entry->bytes = bytes;
#ifdef IMLIB_IMAGE_ANIMATED
	if (anim)
		entry->anim = feh_anim_clone(anim);
#endif

	entry->next = cache_head;
	if (cache_head)
		cache_head->prev = entry;
	cache_head = entry;
	if (!cache_tail)
		cache_tail = entry;

	cache_bytes += bytes;

	if (restore)
		imlib_context_set_image(restore);
}

int feh_image_cache_has(const char *path)
{
	if (!path)
		return 0;

	cache_init();
	if (!cache_limit)
		return 0;

	return cache_find(path) != NULL;
}

void feh_image_cache_drop(const char *path)
{
	Imlib_Image restore;
	cache_entry *entry;

	if (!path)
		return;

	cache_init();
	entry = cache_find(path);
	if (entry) {
		restore = imlib_context_get_image();
		cache_unlink_entry(entry);
		cache_entry_free(entry, restore);
	}

	/* Previews are stored even when the full image was too large for the
	 * main cache, so always drop the preview as well. */
	preview_cache_drop(path);
}
