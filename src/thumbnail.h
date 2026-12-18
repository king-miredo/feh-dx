/* thumbnail.h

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

#ifndef THUMBNAIL_H
#define THUMBNAIL_H

#include "feh.h"
#include "filelist.h"
#include "winwidget.h"

/* feh-dx scrolling thumbnail grid */
void feh_thumbnail_prepare_render(winwidget winwid);
void feh_thumbnail_toggle(winwidget from);
int feh_thumbnail_mouse_press(winwidget winwid, unsigned int button,
		unsigned int state, int x, int y, Time time);
void feh_thumbnail_window_closing(winwidget winwid);
void feh_thumbnail_shutdown_begin(void);

void feh_thumbnail_grid_left(void);
void feh_thumbnail_grid_right(void);
void feh_thumbnail_grid_up(void);
void feh_thumbnail_grid_down(void);
void feh_thumbnail_grid_page_up(void);
void feh_thumbnail_grid_page_down(void);
void feh_thumbnail_grid_first(void);
void feh_thumbnail_grid_last(void);
void feh_thumbnail_grid_open(void);
void feh_thumbnail_grid_random(void);
void feh_thumbnail_scroll(int rows);

void feh_thumbnail_remove_selected(int do_delete);
void feh_thumbnail_rescan(void);
void feh_thumbnail_sort_changed(int jump_first);
void feh_thumbnail_mark_removed(feh_file *file, int deleted);
void feh_thumbnail_show_selected(void);
void feh_thumbnail_show_fullsize(feh_file *file);
feh_file *feh_thumbnail_get_selected_file(void);

/* Viewer synchronization hooks (used by slideshow.c). */
void feh_thumbnail_viewer_changed(winwidget w, gib_list *node);
int feh_thumbnail_is_linked_viewer(winwidget w);
void feh_thumbnail_viewer_scan_ready(winwidget w, gib_list *target);
void feh_thumbnail_viewer_file_removed(winwidget w);
int feh_thumbnail_scan_took_over(winwidget w);

/* Thumbnail cache helpers (used by the load child process). */
int feh_thumbnail_cache_read(feh_file *file, Imlib_Image *out,
		int *orig_w, int *orig_h);
void feh_thumbnail_cache_save(feh_file *file, Imlib_Image image,
		int orig_w, int orig_h);

#endif
