/* thumbnail.c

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
#include "winwidget.h"
#include "options.h"
#include "thumbnail.h"
#include "load_job.h"
#include "timers.h"
#include "signals.h"
#include "md5.h"
#include "feh_png.h"
#include "index.h"

#define GRID_MARGIN 16
#define GRID_PAD_X 10
#define GRID_PAD_Y 10
#define GRID_SPACING 10
#define GRID_LABEL_GAP 4
#define GRID_MAX_JOBS 4
#define GRID_TILE_POLL_DELAY 0.03
#define GRID_SCAN_POLL_DELAY 0.05
#define GRID_SCROLL_ROWS 3
#define GRID_KEEP_ROWS 3
#define GRID_DCLICK_MS 350

typedef struct grid_cell {
	feh_file *file;
	gib_list *node;
	Imlib_Image im;
	load_job *job;
	int failed;
} grid_cell;

typedef struct grid_state {
	int initialized;
	int configured;
	winwidget win;
	int viewer_mode;
	int viewer_title_from_grid;
	grid_cell *cells;
	int n_cells;
	int selected;
	int scroll;
	int pending_reveal;
	int cell_w, cell_h;
	int label_w, label_h;
	int thumb_w, thumb_h;
	int scanning;
	int scan_prepares;
	int initial_scan;
	int waiting_viewer_scan;
	char *saved_selection;
	Time last_click_time;
	int last_click_index;
	unsigned int last_click_button;
} grid_state;

static grid_state g;
static int shutting_down = 0;
static Imlib_Font grid_font = NULL;
static int cache_configured = 0;
static int cache_enabled = 0;
static int cache_dim = 128;
static char *cache_dir = NULL;

static void cb_grid_tile_poll(void *data);
static void cb_grid_scan_poll(void *data);
static void grid_show_viewer_at(feh_file *file);
static int grid_label_wrap_width(void);
static gib_list *grid_wrap_label_lines(const char *text, int max_width);
static void grid_label_dim(feh_file *file, int *w, int *h);

static void grid_focus_window(winwidget w)
{
	if (!w || !w->win)
		return;
	XRaiseWindow(disp, w->win);
	XSetInputFocus(disp, w->win, RevertToPointerRoot, CurrentTime);
}

static char *thumbnail_get_prefix(void);
static void thumbnail_setup_thumbnail_dir(void);
static void thumbnail_ensure_config(void);

static int grid_columns(winwidget w, int *cols, int *offset_x)
{
	int c, total;

	if (!w || w->w <= 0 || g.cell_w <= 0) {
		*cols = 1;
		*offset_x = GRID_MARGIN;
		return 0;
	}

	c = (w->w - 2 * GRID_MARGIN + GRID_SPACING) /
		(g.cell_w + GRID_SPACING);
	if (c < 1)
		c = 1;
	total = c * g.cell_w + (c - 1) * GRID_SPACING;
	*cols = c;
	*offset_x = (w->w - total) / 2;
	if (*offset_x < 0)
		*offset_x = 0;
	return total;
}

static int grid_row_height(void)
{
	return g.cell_h + GRID_SPACING;
}

static int grid_content_height(winwidget w)
{
	int cols, off, rows;
	(void) off;

	if (!w || g.n_cells <= 0)
		return 0;
	grid_columns(w, &cols, &off);
	rows = (g.n_cells + cols - 1) / cols;
	if (rows < 1)
		rows = 1;
	return 2 * GRID_MARGIN + rows * g.cell_h + (rows - 1) * GRID_SPACING;
}

static int grid_max_scroll(winwidget w)
{
	int m = grid_content_height(w) - (w ? w->h : 0);
	return m > 0 ? m : 0;
}

static void grid_clamp_scroll(winwidget w)
{
	int max = grid_max_scroll(w);
	if (g.scroll < 0)
		g.scroll = 0;
	if (g.scroll > max)
		g.scroll = max;
}

static void grid_cell_rect(winwidget w, int idx, int *x, int *y)
{
	int cols, off, col, row;

	grid_columns(w, &cols, &off);
	col = idx % cols;
	row = idx / cols;
	*x = off + col * (g.cell_w + GRID_SPACING);
	*y = GRID_MARGIN + row * grid_row_height() - g.scroll;
}

static void grid_ensure_visible(winwidget w, int idx)
{
	int cols, off, col, row, y, top, bottom;

	if (!w || idx < 0 || idx >= g.n_cells)
		return;
	grid_columns(w, &cols, &off);
	(void) off;
	col = idx % cols;
	(void) col;
	row = idx / cols;
	y = GRID_MARGIN + row * grid_row_height();
	top = g.scroll + GRID_MARGIN;
	bottom = g.scroll + w->h - GRID_MARGIN;

	if (y < top)
		g.scroll = y - GRID_MARGIN;
	else if (y + g.cell_h > bottom)
		g.scroll = y + g.cell_h - w->h + GRID_MARGIN;
	grid_clamp_scroll(w);
}

static void grid_cancel_cell_jobs(void)
{
	int i;

	if (!g.cells)
		return;
	for (i = 0; i < g.n_cells; i++) {
		if (g.cells[i].job) {
			load_job_free(g.cells[i].job);
			g.cells[i].job = NULL;
		}
	}
	feh_remove_timer_by_name("GRID_TILE_POLL");
}

static void grid_clear_cells(void)
{
	int i;

	grid_cancel_cell_jobs();
	if (g.cells) {
		for (i = 0; i < g.n_cells; i++) {
			if (g.cells[i].im) {
				gib_imlib_free_image_and_decache(g.cells[i].im);
				g.cells[i].im = NULL;
			}
		}
		free(g.cells);
		g.cells = NULL;
	}
	g.n_cells = 0;
	g.selected = -1;
	if (g.win && !g.viewer_mode)
		g.win->file = NULL;
}

static int grid_find_cell_file(feh_file *file)
{
	int i;
	for (i = 0; i < g.n_cells; i++)
		if (g.cells[i].file == file)
			return i;
	return -1;
}

static int grid_find_cell_node(gib_list *node)
{
	int i;
	for (i = 0; i < g.n_cells; i++)
		if (g.cells[i].node == node)
			return i;
	return -1;
}

static int grid_match_filename(const char *filename, int fuzzy)
{
	int i;
	const char *base;

	if (!filename)
		return -1;
	for (i = 0; i < g.n_cells; i++) {
		if (g.cells[i].file && g.cells[i].file->filename &&
				!strcmp(g.cells[i].file->filename, filename))
			return i;
	}
	if (!fuzzy)
		return -1;
	base = strrchr(filename, '/');
	base = base ? base + 1 : filename;
	for (i = 0; i < g.n_cells; i++) {
		const char *cur;
		if (!g.cells[i].file || !g.cells[i].file->filename)
			continue;
		cur = strrchr(g.cells[i].file->filename, '/');
		cur = cur ? cur + 1 : g.cells[i].file->filename;
		if (!strcmp(cur, base))
			return i;
	}
	return -1;
}

static void grid_set_selected(int idx)
{
	if (idx < 0 || idx >= g.n_cells) {
		g.selected = -1;
		if (g.win && !g.viewer_mode) {
			g.win->file = NULL;
			current_file = NULL;
		}
		return;
	}
	g.selected = idx;
	if (g.win && !g.viewer_mode)
		g.win->file = g.cells[idx].node;
	if (!g.viewer_mode)
		current_file = g.cells[idx].node;
}

static void grid_measure_cells(void)
{
	int i, max_w = 0, max_h = 0;

	g.label_w = 0;
	g.label_h = 0;
	if (opt.index_info && opt.index_info[0] && grid_font) {
		for (i = 0; i < g.n_cells; i++) {
			int fw = 0, fh = 0;
			grid_label_dim(g.cells[i].file, &fw, &fh);
			if (fw > max_w)
				max_w = fw;
			if (fh > max_h)
				max_h = fh;
		}
	}
	g.label_w = max_w;
	g.label_h = max_h;
	g.thumb_w = opt.thumb_w > 0 ? opt.thumb_w : 60;
	g.thumb_h = opt.thumb_h > 0 ? opt.thumb_h : 60;
	g.cell_w = (g.thumb_w > g.label_w ? g.thumb_w : g.label_w) +
		2 * GRID_PAD_X;
	g.cell_h = g.thumb_h + 2 * GRID_PAD_Y;
	if (g.label_h > 0)
		g.cell_h += g.label_h + GRID_LABEL_GAP;
}

/* Build cells from the current filelist.  Returns the selected index or -1. */
static int grid_build_cells(const char *wanted_filename, int fallback_index,
		int fuzzy)
{
	gib_list *l;
	int count = 0, i = 0, found = -1;

	grid_clear_cells();
	filelist_len = gib_list_length(filelist);
	count = filelist_len;
	if (count <= 0) {
		grid_measure_cells();
		current_file = NULL;
		return -1;
	}
	g.cells = calloc(count, sizeof(grid_cell));
	if (!g.cells)
		return -1;
	g.n_cells = count;
	for (l = filelist; l && i < count; l = l->next, i++) {
		g.cells[i].file = FEH_FILE(l->data);
		g.cells[i].node = l;
	}
	if (i < g.n_cells)
		g.n_cells = i;

	grid_measure_cells();

	if (wanted_filename)
		found = grid_match_filename(wanted_filename, fuzzy);
	if (found >= 0) {
		grid_set_selected(found);
		g.pending_reveal = 1;
	} else if (fallback_index >= 0) {
		if (fallback_index >= g.n_cells)
			fallback_index = g.n_cells - 1;
		grid_set_selected(fallback_index);
	} else {
		grid_set_selected(0);
	}
	if (!wanted_filename || found >= 0)
		return g.selected;
	return found;
}

static int grid_label_wrap_width(void)
{
	int w = opt.thumb_w > 0 ? opt.thumb_w : 60;
	return w * 3;
}

static int grid_utf8_char_len(const char *s)
{
	unsigned char c = (unsigned char) *s;

	if (c < 0x80)
		return 1;
	if ((c & 0xE0) == 0xC0 && s[1] && (s[1] & 0xC0) == 0x80)
		return 2;
	if ((c & 0xF0) == 0xE0 && s[1] && s[2] && (s[1] & 0xC0) == 0x80
			&& (s[2] & 0xC0) == 0x80)
		return 3;
	if ((c & 0xF8) == 0xF0 && s[1] && s[2] && s[3]
			&& (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80
			&& (s[3] & 0xC0) == 0x80)
		return 4;
	return 1;
}

/* Wrap grid labels by word, and break single long words (such as file names
 * without spaces) at character boundaries so they cannot widen grid cells. */
static void grid_wrap_label_paragraph(const char *p, int max_width,
		gib_list **lines)
{
	char *line;
	char *word;
	int line_w = 0, word_w, space_w;
	int tw = 0, mw = 0;
	const char *q = p;

	line = emalloc(strlen(p) + 2);
	line[0] = '\0';
	if (!*p) {
		*lines = gib_list_add_end(*lines, estrdup(""));
		free(line);
		return;
	}

	gib_imlib_get_text_size(grid_font, "M M", NULL, &tw, NULL,
			IMLIB_TEXT_TO_RIGHT);
	gib_imlib_get_text_size(grid_font, "M", NULL, &mw, NULL,
			IMLIB_TEXT_TO_RIGHT);
	space_w = tw - 2 * mw;
	if (space_w < 0)
		space_w = 0;

	while (*q) {
		const char *start;

		while (*q == ' ')
			q++;
		if (!*q)
			break;
		start = q;
		while (*q && *q != ' ')
			q++;
		word = emalloc(q - start + 1);
		memcpy(word, start, q - start);
		word[q - start] = '\0';
		gib_imlib_get_text_size(grid_font, word, NULL, &word_w, NULL,
				IMLIB_TEXT_TO_RIGHT);

		if (line[0] && line_w + space_w + word_w <= max_width) {
			strcat(line, " ");
			strcat(line, word);
			line_w += space_w + word_w;
		} else if (!line[0] && word_w <= max_width) {
			strcpy(line, word);
			line_w = word_w;
		} else {
			if (line[0]) {
				*lines = gib_list_add_end(*lines, estrdup(line));
				line[0] = '\0';
				line_w = 0;
			}
			if (word_w <= max_width) {
				strcpy(line, word);
				line_w = word_w;
			} else {
				char *ch = word;
				while (*ch) {
					int clen = grid_utf8_char_len(ch);
					char saved = ch[clen];
					size_t ll = strlen(line);

					ch[clen] = '\0';
					memcpy(line + ll, ch, clen);
					line[ll + clen] = '\0';
					gib_imlib_get_text_size(grid_font, line,
							NULL, &line_w, NULL,
							IMLIB_TEXT_TO_RIGHT);
					if (line_w > max_width && ll > 0) {
						line[ll] = '\0';
						*lines = gib_list_add_end(*lines,
								estrdup(line));
						memcpy(line, ch, clen);
						line[clen] = '\0';
						gib_imlib_get_text_size(grid_font,
								line, NULL, &line_w, NULL,
								IMLIB_TEXT_TO_RIGHT);
					}
					ch[clen] = saved;
					ch += clen;
				}
			}
		}
		free(word);
	}
	if (line[0])
		*lines = gib_list_add_end(*lines, estrdup(line));
	free(line);
}

static gib_list *grid_wrap_label_lines(const char *text, int max_width)
{
	gib_list *lines = NULL;
	char *copy, *p, *nl;

	if (!text)
		return NULL;
	copy = estrdup((char *) text);
	p = copy;
	for (;;) {
		nl = strchr(p, '\n');
		if (nl)
			*nl = '\0';
		grid_wrap_label_paragraph(p, max_width, &lines);
		if (!nl)
			break;
		p = nl + 1;
	}
	free(copy);
	return lines;
}

static void grid_label_lines_dim(gib_list *lines, int *w, int *h)
{
	gib_list *line;
	int lw, lh, max_w = 0, total_h = 0;

	for (line = lines; line; line = line->next) {
		if (!line->data)
			continue;
		gib_imlib_get_text_size(grid_font, (char *) line->data, NULL,
				&lw, &lh, IMLIB_TEXT_TO_RIGHT);
		if (lw > max_w)
			max_w = lw;
		total_h += lh + 2;
	}
	*w = max_w;
	*h = total_h;
}

static void grid_label_dim(feh_file *file, int *w, int *h)
{
	char *tmp;
	gib_list *lines;

	*w = 0;
	*h = 0;
	if (!opt.index_info || !opt.index_info[0] || !grid_font || !file)
		return;
	tmp = create_index_string(file);
	if (!tmp)
		return;
	lines = grid_wrap_label_lines(tmp, grid_label_wrap_width());
	free(tmp);
	grid_label_lines_dim(lines, w, h);
	gib_list_free_and_data(lines);
}

static void grid_draw_text_lines(Imlib_Image canvas,
		feh_file *file, int x, int y, int cell_w)
{
	char *tmp;
	gib_list *line, *lines;
	int fw, fh;

	if (!opt.index_info || !opt.index_info[0] || !grid_font)
		return;

	tmp = create_index_string(file);
	if (!tmp)
		return;
	lines = grid_wrap_label_lines(tmp, grid_label_wrap_width());
	free(tmp);

	for (line = lines; line; line = line->next) {
		if (!line->data)
			continue;
		gib_imlib_get_text_size(grid_font, (char *) line->data, NULL,
				&fw, &fh, IMLIB_TEXT_TO_RIGHT);
		gib_imlib_text_draw(canvas, grid_font, NULL,
				x + ((cell_w - fw) >> 1), y,
				(char *) line->data, IMLIB_TEXT_TO_RIGHT,
				255, 255, 255, 255);
		y += fh + 2;
	}
	gib_list_free_and_data(lines);
}

static void grid_draw_cell(winwidget w, int idx)
{
	grid_cell *cell = &g.cells[idx];
	int cx, cy, cols, off;
	int tx, ty, tw, th;

	grid_columns(w, &cols, &off);
	(void) cols;
	(void) off;
	grid_cell_rect(w, idx, &cx, &cy);

	tw = g.thumb_w;
	th = g.thumb_h;
	tx = cx + (g.cell_w - tw) / 2;
	ty = cy + GRID_PAD_Y;

	if (cell->im) {
		int iw = gib_imlib_image_get_width(cell->im);
		int ih = gib_imlib_image_get_height(cell->im);
		int dx = cx + (g.cell_w - iw) / 2;
		int dy = cy + GRID_PAD_Y + (g.thumb_h - ih) / 2;
		gib_imlib_blend_image_onto_image(w->im, cell->im,
				gib_imlib_image_has_alpha(cell->im),
				0, 0, iw, ih, dx, dy, iw, ih,
				1, gib_imlib_image_has_alpha(cell->im), 0);
	} else if (cell->failed) {
		int fw = 0, fh = 0;
		gib_imlib_image_fill_rectangle(w->im, tx, ty, tw, th,
				55, 24, 24, 255);
		if (grid_font) {
			gib_imlib_get_text_size(grid_font, "X", NULL,
					&fw, &fh, IMLIB_TEXT_TO_RIGHT);
			gib_imlib_text_draw(w->im, grid_font, NULL,
					tx + ((tw - fw) >> 1),
					ty + ((th - fh) >> 1), "X",
					IMLIB_TEXT_TO_RIGHT, 220, 100, 100, 255);
		}
	} else {
		gib_imlib_image_fill_rectangle(w->im, tx, ty, tw, th,
				32, 32, 32, 255);
	}

	if (g.label_h > 0)
		grid_draw_text_lines(w->im, cell->file,
				cx, cy + GRID_PAD_Y + g.thumb_h + GRID_LABEL_GAP,
				g.cell_w);

	if (idx == g.selected) {
		Imlib_Image tint;
		int tw_tint = g.cell_w - 4, th_tint = g.cell_h - 4;
		tint = imlib_create_image(tw_tint, th_tint);
		if (tint) {
			/* The previous thumbnail blend may have left blending
			 * enabled.  Disable it so the semi-transparent fill replaces
			 * the new image's uninitialised pixels instead of blending
			 * with stale memory. */
			imlib_context_set_image(tint);
			imlib_context_set_blend(0);
			gib_imlib_image_set_has_alpha(tint, 1);
			gib_imlib_image_fill_rectangle(tint, 0, 0, tw_tint,
					th_tint, 50, 50, 255, 100);
			gib_imlib_blend_image_onto_image(w->im, tint, 1,
					0, 0, tw_tint, th_tint,
					cx + 2, cy + 2, tw_tint, th_tint,
					1, 1, 0);
			gib_imlib_free_image_and_decache(tint);
		}
		gib_imlib_image_draw_rectangle(w->im, cx + 1, cy + 1,
				g.cell_w - 2, g.cell_h - 2, 255, 255, 255, 255);
		gib_imlib_image_draw_rectangle(w->im, cx + 2, cy + 2,
				g.cell_w - 4, g.cell_h - 4, 0, 0, 0, 255);
		gib_imlib_image_draw_rectangle(w->im, cx + 3, cy + 3,
				g.cell_w - 6, g.cell_h - 6, 255, 255, 255, 255);
	}
}

static int grid_cancel_offscreen_jobs(int first_idx, int last_idx)
{
	int i;
	int keep_before = first_idx - GRID_KEEP_ROWS * 64;
	int keep_after = last_idx + GRID_KEEP_ROWS * 64;
	int active = 0;

	if (keep_before < 0)
		keep_before = 0;
	if (keep_after >= g.n_cells)
		keep_after = g.n_cells - 1;

	for (i = 0; i < g.n_cells; i++) {
		grid_cell *c = &g.cells[i];
		if (c->job && (i < first_idx || i > last_idx)) {
			load_job_free(c->job);
			c->job = NULL;
		}
		if (c->im && (i < keep_before || i > keep_after)) {
			gib_imlib_free_image_and_decache(c->im);
			c->im = NULL;
		}
		if (c->job)
			active++;
	}
	return active;
}

static void grid_schedule_jobs(winwidget w, int first_idx, int last_idx)
{
	int i, active = 0;
	int cols, off;

	grid_columns(w, &cols, &off);
	(void) off;

	active = grid_cancel_offscreen_jobs(first_idx, last_idx);

	for (i = first_idx; i <= last_idx && i < g.n_cells; i++) {
		grid_cell *c = &g.cells[i];
		if (c->im || c->job || c->failed)
			continue;
		if (active >= GRID_MAX_JOBS)
			break;
		c->job = load_job_start_thumb(c->file, g.thumb_w, g.thumb_h);
		if (!c->job)
			c->failed = 1;
		else
			active++;
	}

	if (active > 0)
		feh_add_timer(cb_grid_tile_poll, w, GRID_TILE_POLL_DELAY,
				"GRID_TILE_POLL");
	else
		feh_remove_timer_by_name("GRID_TILE_POLL");
}

static void cb_grid_tile_poll(void *data)
{
	winwidget w = (winwidget) data;
	int i, changed = 0, active = 0;

	if (!g.initialized || w != g.win || !w || !w->visible || g.viewer_mode)
		return;

	for (i = 0; i < g.n_cells; i++) {
		grid_cell *c = &g.cells[i];
		load_job_state state;

		if (!c->job)
			continue;
		state = load_job_poll(c->job);
		if (state == LOAD_JOB_RUNNING) {
			active++;
			continue;
		}
		if (state == LOAD_JOB_OK) {
			Imlib_Image im = load_job_take_image(c->job);
			if (im && !feh_should_ignore_image(im)) {
				c->im = im;
			} else {
				if (im)
					gib_imlib_free_image_and_decache(im);
				c->failed = 1;
			}
		} else {
			c->failed = 1;
		}
		load_job_free(c->job);
		c->job = NULL;
		changed = 1;
	}

	if (changed)
		winwidget_render_image(w, 0, 0);

	/* Render may have scheduled new jobs. */
	active = 0;
	for (i = 0; i < g.n_cells; i++)
		if (g.cells[i].job)
			active++;
	if (active > 0)
		feh_add_timer(cb_grid_tile_poll, w, GRID_TILE_POLL_DELAY,
				"GRID_TILE_POLL");
}

void feh_thumbnail_prepare_render(winwidget w)
{
	int cols, off, row_h, first_row, last_row, first_idx, last_idx;
	int i, need_canvas;

	if (!g.initialized || w != g.win || !w || g.viewer_mode)
		return;

	grid_clamp_scroll(w);
	if (g.pending_reveal && g.selected >= 0) {
		grid_ensure_visible(w, g.selected);
		g.pending_reveal = 0;
	}

	need_canvas = (!w->im || w->im_w != w->w || w->im_h != w->h);
	if (need_canvas) {
		if (w->im)
			gib_imlib_free_image_and_decache(w->im);
		if (w->w < 1)
			w->w = 1;
		if (w->h < 1)
			w->h = 1;
		w->im = imlib_create_image(w->w, w->h);
		if (!w->im)
			return;
		w->im_w = w->w;
		w->im_h = w->h;
		w->placeholder = 0;
		w->zoom = 1.0;
		w->old_zoom = 1.0;
		w->im_x = 0;
		w->im_y = 0;
		w->has_rotated = 0;
		w->orient = 0;
		w->flip = 0;
		w->mirror = 0;
	}

	imlib_context_set_image(w->im);
	gib_imlib_image_fill_rectangle(w->im, 0, 0, w->w, w->h,
			0, 0, 0, 255);

	grid_columns(w, &cols, &off);
	row_h = grid_row_height();
	if (g.n_cells > 0 && row_h > 0) {
		first_row = (g.scroll - GRID_MARGIN) / row_h;
		if (first_row < 0)
			first_row = 0;
		last_row = (g.scroll + w->h - GRID_MARGIN) / row_h;
		if (last_row < first_row)
			last_row = first_row;
		first_idx = first_row * cols;
		last_idx = (last_row + 1) * cols - 1;
		if (first_idx < 0)
			first_idx = 0;
		if (last_idx >= g.n_cells)
			last_idx = g.n_cells - 1;
	} else {
		first_idx = 0;
		last_idx = -1;
	}

	grid_schedule_jobs(w, first_idx, last_idx);

	for (i = first_idx; i <= last_idx; i++)
		grid_draw_cell(w, i);
}

static int grid_hit_test(winwidget w, int x, int y)
{
	int cols, off, col, row, idx, cx, cy, row_h;

	if (!w || g.n_cells <= 0)
		return -1;
	grid_columns(w, &cols, &off);
	row_h = grid_row_height();
	if (g.cell_w <= 0 || row_h <= 0)
		return -1;
	col = (x - off) / (g.cell_w + GRID_SPACING);
	if (col < 0 || col >= cols)
		return -1;
	row = (y + g.scroll - GRID_MARGIN) / row_h;
	if (row < 0)
		return -1;
	idx = row * cols + col;
	if (idx < 0 || idx >= g.n_cells)
		return -1;
	grid_cell_rect(w, idx, &cx, &cy);
	if (!XY_IN_RECT(x, y, cx, cy, g.cell_w, g.cell_h))
		return -1;
	return idx;
}

int feh_thumbnail_mouse_press(winwidget w, unsigned int button,
		unsigned int state, int x, int y, Time time)
{
	int idx;

	(void) state;
	if (!g.initialized || w != g.win)
		return 0;

	grid_clamp_scroll(w);

	if (button == Button4 || button == Button5) {
		feh_thumbnail_scroll(button == Button4 ? -GRID_SCROLL_ROWS :
				GRID_SCROLL_ROWS);
		return 1;
	}

	if (button == Button1) {
		idx = grid_hit_test(w, x, y);
		if (idx < 0)
			return 1;
		if (g.last_click_button == Button1 && g.last_click_index == idx
				&& g.last_click_time &&
				(time - g.last_click_time) <= GRID_DCLICK_MS) {
			g.last_click_time = 0;
			g.last_click_index = -1;
			g.last_click_button = 0;
			grid_set_selected(idx);
			feh_thumbnail_grid_open();
			return 1;
		}
		g.last_click_time = time;
		g.last_click_index = idx;
		g.last_click_button = Button1;
		if (idx != g.selected) {
			grid_set_selected(idx);
			winwidget_render_image(w, 0, 0);
		}
		return 1;
	}

	if (button == Button3) {
		idx = grid_hit_test(w, x, y);
		if (idx >= 0 && idx != g.selected) {
			grid_set_selected(idx);
			winwidget_render_image(w, 0, 0);
		}
		winwidget_show_menu(w);
		return 1;
	}

	return 1;
}

void feh_thumbnail_scroll(int rows)
{
	if (!g.initialized || !g.win || g.viewer_mode)
		return;
	g.scroll += rows * grid_row_height();
	grid_clamp_scroll(g.win);
	winwidget_render_image(g.win, 0, 0);
}

static void grid_move_to(int idx)
{
	if (!g.initialized || !g.win || g.n_cells <= 0)
		return;
	if (idx < 0)
		idx = 0;
	if (idx >= g.n_cells)
		idx = g.n_cells - 1;
	grid_set_selected(idx);
	g.pending_reveal = 1;
	winwidget_render_image(g.win, 0, 0);
}

void feh_thumbnail_grid_left(void)
{
	int cols, off, col;
	if (!g.win || g.selected < 0)
		return;
	grid_columns(g.win, &cols, &off);
	(void) off;
	col = g.selected % cols;
	if (col > 0)
		grid_move_to(g.selected - 1);
}

void feh_thumbnail_grid_right(void)
{
	int cols, off, col;
	if (!g.win || g.selected < 0)
		return;
	grid_columns(g.win, &cols, &off);
	(void) off;
	col = g.selected % cols;
	if (col + 1 < cols && g.selected + 1 < g.n_cells)
		grid_move_to(g.selected + 1);
}

void feh_thumbnail_grid_up(void)
{
	int cols, off;
	if (!g.win || g.selected < 0)
		return;
	grid_columns(g.win, &cols, &off);
	(void) off;
	grid_move_to(g.selected - cols);
}

void feh_thumbnail_grid_down(void)
{
	int cols, off;
	if (!g.win || g.selected < 0)
		return;
	grid_columns(g.win, &cols, &off);
	(void) off;
	grid_move_to(g.selected + cols);
}

static int grid_page_step(void)
{
	int cols, off, rows;
	if (!g.win)
		return 1;
	grid_columns(g.win, &cols, &off);
	(void) off;
	rows = (g.win->h - 2 * GRID_MARGIN) / (g.cell_h + GRID_SPACING);
	if (rows < 1)
		rows = 1;
	return rows * cols;
}

void feh_thumbnail_grid_page_up(void)
{
	int step;
	if (!g.win || g.selected < 0)
		return;
	step = grid_page_step();
	grid_move_to(g.selected - step);
}

void feh_thumbnail_grid_page_down(void)
{
	int step;
	if (!g.win || g.selected < 0)
		return;
	step = grid_page_step();
	grid_move_to(g.selected + step);
}

void feh_thumbnail_grid_first(void)
{
	grid_move_to(0);
}

void feh_thumbnail_grid_last(void)
{
	if (g.n_cells > 0)
		grid_move_to(g.n_cells - 1);
}

void feh_thumbnail_grid_random(void)
{
	int idx;
	if (!g.win || g.n_cells <= 0)
		return;
	if (g.n_cells == 1) {
		grid_move_to(0);
		return;
	}
	idx = random() % (g.n_cells - 1);
	if (idx >= g.selected)
		idx++;
	grid_move_to(idx);
}

feh_file *feh_thumbnail_get_selected_file(void)
{
	if (g.initialized && g.selected >= 0 && g.selected < g.n_cells)
		return g.cells[g.selected].file;
	return NULL;
}

static void feh_thumbnail_action0(void)
{
	feh_file *file = feh_thumbnail_get_selected_file();
	if (!file)
		return;
	feh_action_run(file, opt.actions[0], g.win);
	if (!opt.hold_actions[0])
		feh_thumbnail_remove_selected(0);
}

void feh_thumbnail_grid_open(void)
{
	feh_file *file;

	if (!g.initialized || !g.win)
		return;
	file = feh_thumbnail_get_selected_file();
	if (!file)
		return;
	if (opt.actions[0]) {
		feh_thumbnail_action0();
		return;
	}
	grid_show_viewer_at(file);
}

static void grid_show_viewer_at(feh_file *file)
{
	winwidget w;
	gib_list *node;

	if (!g.initialized || !g.win || !file)
		return;
	node = gib_list_find_by_data(filelist, file);
	if (!node)
		return;
	w = g.win;

	grid_cancel_cell_jobs();
	slideshow_window_closing(w);
#ifdef HAVE_INOTIFY
	winwidget_inotify_remove(w);
#endif
	winwidget_free_image(w);
	winwidget_reset_image(w);
	winwidget_set_status(w, NULL);
	w->file = NULL;
	current_file = NULL;

	g.viewer_mode = 1;
	w->type = WIN_TYPE_SLIDESHOW;
	w->thumb_viewer = g.viewer_title_from_grid ? 1 : 0;
	w->mode = MODE_NORMAL;
	opt.mode = MODE_NORMAL;
	w->file = node;
	current_file = node;
	grid_focus_window(w);
	slideshow_reload_image(w, 1, 0);
	if (opt.slideshow_delay > 0.0)
		feh_add_timer(cb_slide_timer, w, opt.slideshow_delay,
				"SLIDE_CHANGE");
}

void feh_thumbnail_show_selected(void)
{
	feh_thumbnail_grid_open();
}

void feh_thumbnail_show_fullsize(feh_file *file)
{
	if (!g.initialized || !g.win || !file)
		return;
	if (opt.actions[0]) {
		feh_action_run(file, opt.actions[0], g.win);
		if (!opt.hold_actions[0])
			feh_thumbnail_mark_removed(file, 0);
		return;
	}
	grid_show_viewer_at(file);
}

static void grid_create_window(void)
{
	if (g.win)
		return;
	g.win = winwidget_create_thumbnail();
	if (!g.win)
		return;
	g.viewer_mode = 0;
	g.viewer_title_from_grid = 1;
	winwidget_rename(g.win, PACKAGE " [thumbnails]");
}

static void thumbnail_prepare_state(void)
{
	if (!g.initialized) {
		memset(&g, 0, sizeof(g));
		g.initialized = 1;
		g.selected = -1;
		g.last_click_index = -1;
		g.last_click_button = 0;
		g.viewer_mode = 0;
		g.viewer_title_from_grid = 1;
	}
	thumbnail_ensure_config();
	opt.slideshow = 1;
	mode = "thumbnail";
}

void feh_thumbnail_toggle(winwidget from)
{
	char *wanted = NULL;

	if (!from)
		return;
	if (from->type == WIN_TYPE_THUMBNAIL) {
		feh_thumbnail_grid_open();
		return;
	}
	if (from->type != WIN_TYPE_SLIDESHOW)
		return;

	if (!g.initialized) {
		thumbnail_prepare_state();
		g.viewer_title_from_grid = from->thumb_viewer ? 1 : 0;
	} else {
		thumbnail_ensure_config();
		g.viewer_title_from_grid = from->thumb_viewer ? 1 : 0;
	}
	g.win = from;
	g.viewer_mode = 0;
	from->thumb_viewer = 0;
	opt.thumbs = 1;
	opt.slideshow = 1;
	g.waiting_viewer_scan = 0;

	if (from->file && from->file->data)
		wanted = estrdup(FEH_FILE(from->file->data)->filename);
	else if (g.selected >= 0 && g.selected < g.n_cells &&
			g.cells[g.selected].file)
		wanted = estrdup(g.cells[g.selected].file->filename);

	slideshow_window_closing(from);
	feh_remove_timer_by_name("SLIDE_CHANGE");
	feh_remove_timer_by_name("GRID_SCAN_POLL");
#ifdef HAVE_INOTIFY
	winwidget_inotify_remove(from);
#endif
	winwidget_free_image(from);
	winwidget_reset_image(from);
	from->file = NULL;
	current_file = NULL;
	from->type = WIN_TYPE_THUMBNAIL;
	from->mode = MODE_NORMAL;
	opt.mode = MODE_NORMAL;
	winwidget_rename(from, PACKAGE " [thumbnails]");

	if (feh_scan_pending()) {
		/* The viewer's scanner still owns the file list. */
		grid_clear_cells();
		grid_measure_cells();
		g.waiting_viewer_scan = 1;
		g.scanning = 0;
		g.scan_prepares = 0;
		g.initial_scan = 0;
		winwidget_set_status(from, "Scanning...");
	} else {
		grid_build_cells(wanted, 0, 0);
		winwidget_set_status(from, NULL);
	}
	free(wanted);

	grid_focus_window(from);
	winwidget_render_image(from, 0, 0);
	if (!from->visible)
		winwidget_show(from);
	winwidget_render_image(from, 0, 0);
}

static void grid_update_scan_status(winwidget w)
{
	int found = feh_scan_found_count();
	int listing = feh_scan_is_listing();
	int elapsed = listing ? feh_scan_listing_elapsed() : 0;
	char path[PATH_MAX];
	char status[PATH_MAX + 96];
	const char *base = NULL;

	feh_scan_get_status(path, sizeof(path));
	if (path[0]) {
		base = strrchr(path, '/');
		base = base ? base + 1 : path;
	}
	if (listing) {
		if (base)
			snprintf(status, sizeof(status), "Listing %s... %ds",
					base, elapsed);
		else
			snprintf(status, sizeof(status), "Listing directory... %ds",
					elapsed);
	} else if (base) {
		snprintf(status, sizeof(status), "Scanning %s (%d files found)",
				base, found);
	} else {
		snprintf(status, sizeof(status), "Scanning... (%d files found)",
				found);
	}
	winwidget_set_status(w, status);
}

static void grid_finish_scan(int initial)
{
	char *wanted = NULL;
	int fallback = 0;
	int found = -1;
	int fuzzy = 1;
	const char *auto_dir;

	feh_scan_discard_previews();
	feh_scan_poll();

	auto_dir = feh_scan_auto_dir();
	if (auto_dir && opt.start_list_at) {
		gib_list *l;
		for (l = original_file_items; l; l = l->next) {
			if (l->data && !strcmp((char *) l->data,
						opt.start_list_at)) {
				free(l->data);
				l->data = estrdup((char *) auto_dir);
				break;
			}
		}
	}
	if (feh_scan_start_at_is_dir() && opt.start_list_at) {
		free(opt.start_list_at);
		opt.start_list_at = NULL;
	}

	filelist_len = gib_list_length(filelist);
	if (g.scan_prepares) {
		if (filelist_len > 0)
			feh_prepare_filelist();
		filelist_len = gib_list_length(filelist);
	}

	if (g.saved_selection) {
		wanted = estrdup(g.saved_selection);
		fuzzy = 0;
		free(g.saved_selection);
		g.saved_selection = NULL;
	} else if (opt.start_list_at) {
		wanted = estrdup(opt.start_list_at);
	}

	if (wanted) {
		found = grid_build_cells(wanted, fallback, fuzzy);
		if (found < 0 && opt.start_list_at)
			weprintf("--start-at %s: File not found in filelist",
					opt.start_list_at);
	} else {
		grid_build_cells(NULL, fallback, 0);
	}
	if (opt.start_list_at && (wanted == NULL || found >= 0)) {
		free(opt.start_list_at);
		opt.start_list_at = NULL;
	}
	free(wanted);

	g.scanning = 0;
	g.scan_prepares = 0;
	g.waiting_viewer_scan = 0;
	winwidget_set_status(g.win, NULL);

	if (initial && g.n_cells == 0) {
		show_mini_usage();
	}
	if (g.win) {
		winwidget_render_image(g.win, 0, 0);
		if (!g.win->visible)
			winwidget_show(g.win);
	}
}

static void cb_grid_scan_poll(void *data)
{
	winwidget w = (winwidget) data;

	if (!g.initialized || w != g.win || !w)
		return;

	feh_scan_poll();

	if (!feh_scan_finished()) {
		grid_update_scan_status(w);
		feh_add_timer(cb_grid_scan_poll, w, GRID_SCAN_POLL_DELAY,
				"GRID_SCAN_POLL");
		return;
	}

	grid_finish_scan(g.initial_scan);
}

static void grid_config_cache(void)
{
	if (cache_configured)
		return;
	cache_configured = 1;
	if (!opt.cache_thumbnails) {
		cache_enabled = 0;
		return;
	}
	cache_dim = opt.thumb_w > opt.thumb_h ? opt.thumb_w : opt.thumb_h;
	if (cache_dim > 1024) {
		cache_enabled = 0;
		return;
	} else if (cache_dim > 512) {
		cache_dim = 1024;
		cache_dir = estrdup("xx-large");
	} else if (cache_dim > 256) {
		cache_dim = 512;
		cache_dir = estrdup("x-large");
	} else if (cache_dim > 128) {
		cache_dim = 256;
		cache_dir = estrdup("large");
	} else {
		cache_dim = 128;
		cache_dir = estrdup("normal");
	}
	cache_enabled = 1;
	thumbnail_setup_thumbnail_dir();
}

static void thumbnail_ensure_config(void)
{
	if (!g.configured) {
		g.configured = 1;
		if (!opt.thumb_title)
			opt.thumb_title = estrdup("%n");
		if (!opt.index_info)
			opt.index_info = estrdup("%n");
		if (opt.font)
			grid_font = gib_imlib_load_font(opt.font);
		if (!grid_font)
			grid_font = gib_imlib_load_font(DEFAULT_FONT);
		if (!grid_font)
			eprintf("Error loading font");
		grid_config_cache();
	}
}

void init_thumbnail_mode(void)
{
	thumbnail_prepare_state();

	grid_create_window();
	if (!g.win)
		show_mini_usage();

	if (feh_scan_pending()) {
		g.scanning = 1;
		g.scan_prepares = 1;
		g.initial_scan = 1;
		g.n_cells = 0;
		g.selected = -1;
		winwidget_set_status(g.win, "Scanning...");
		winwidget_render_image(g.win, 0, 0);
		winwidget_show(g.win);
		grid_focus_window(g.win);
		feh_scan_start();
		feh_add_timer(cb_grid_scan_poll, g.win, GRID_SCAN_POLL_DELAY,
				"GRID_SCAN_POLL");
		return;
	}

	filelist_len = gib_list_length(filelist);
	{
		char *wanted = opt.start_list_at ? estrdup(opt.start_list_at) : NULL;
		int found;
		found = grid_build_cells(wanted, 0, 1);
		if (opt.start_list_at) {
			if (found < 0)
				weprintf("--start-at %s: File not found in filelist",
						opt.start_list_at);
			else {
				free(opt.start_list_at);
				opt.start_list_at = NULL;
			}
		}
		free(wanted);
	}
	winwidget_set_status(g.win, NULL);
	winwidget_render_image(g.win, 0, 0);
	winwidget_show(g.win);
	grid_focus_window(g.win);
	winwidget_render_image(g.win, 0, 0);
}

static void grid_clear_viewer_for_remove(void)
{
	if (!g.win || !g.viewer_mode)
		return;
	slideshow_window_closing(g.win);
#ifdef HAVE_INOTIFY
	winwidget_inotify_remove(g.win);
#endif
	winwidget_free_image(g.win);
	g.win->file = NULL;
	winwidget_set_status(g.win, NULL);
}

void feh_thumbnail_remove_selected(int do_delete)
{
	feh_file *file;
	gib_list *node;
	int old_idx;

	if (!g.initialized || !g.win || g.selected < 0 || g.selected >= g.n_cells)
		return;
	old_idx = g.selected;
	file = g.cells[old_idx].file;
	node = g.cells[old_idx].node;
	if (!node || !file)
		return;

	grid_clear_viewer_for_remove();
	current_file = NULL;
	if (do_delete) {
		if (unlink(file->filename) != 0)
			weprintf("could not delete %s:", file->filename);
	}
	grid_clear_cells();
	filelist = feh_file_remove_from_list(filelist, node);
	filelist_len = gib_list_length(filelist);
	if (g.win)
		g.win->file = NULL;

	grid_build_cells(NULL, old_idx, 0);
	g.pending_reveal = 1;
	winwidget_render_image(g.win, 0, 0);
}

void feh_thumbnail_mark_removed(feh_file *file, int deleted)
{
	int idx;
	if (!g.initialized || !file)
		return;
	idx = grid_find_cell_file(file);
	if (idx < 0)
		return;
	grid_set_selected(idx);
	feh_thumbnail_remove_selected(deleted);
}

void feh_thumbnail_rescan(void)
{
	char *sel = NULL;

	if (!g.initialized || !g.win)
		return;
	if (feh_scan_pending())
		return;

	if (g.selected >= 0 && g.selected < g.n_cells &&
			g.cells[g.selected].file)
		sel = estrdup(g.cells[g.selected].file->filename);

	grid_clear_viewer_for_remove();
	current_file = NULL;
	grid_clear_cells();
	grid_measure_cells();

	{
		gib_list *l;
		for (l = filelist; l; l = l->next) {
			if (l->data)
				feh_file_free(l->data);
			l->data = NULL;
		}
		gib_list_free_and_data(filelist);
		filelist = NULL;
		filelist_len = 0;
	}

	free(g.saved_selection);
	g.saved_selection = sel;
	g.scanning = 1;
	g.scan_prepares = 1;
	g.initial_scan = 0;
	g.waiting_viewer_scan = 0;

	if (!feh_scan_restart()
			|| (!feh_scan_pending() && !feh_scan_finished())) {
		g.scanning = 0;
		free(g.saved_selection);
		g.saved_selection = NULL;
		winwidget_set_status(g.win, "Could not start scan");
		winwidget_render_image(g.win, 0, 0);
		return;
	}

	winwidget_set_status(g.win, "Rescanning...");
	winwidget_render_image(g.win, 0, 0);
	feh_add_timer(cb_grid_scan_poll, g.win, GRID_SCAN_POLL_DELAY,
			"GRID_SCAN_POLL");
}

void feh_thumbnail_sort_changed(int jump_first)
{
	char *sel = NULL;
	int idx;

	if (!g.initialized || !g.win)
		return;
	if (!jump_first && g.selected >= 0 && g.selected < g.n_cells &&
			g.cells[g.selected].file)
		sel = estrdup(g.cells[g.selected].file->filename);

	filelist_len = gib_list_length(filelist);
	idx = grid_build_cells(sel, 0, 0);
	if (jump_first)
		grid_set_selected(g.n_cells > 0 ? 0 : -1);
	else if (idx < 0 && g.n_cells > 0)
		grid_set_selected(0);
	free(sel);
	g.pending_reveal = 1;
	if (!g.viewer_mode)
		winwidget_render_image(g.win, 0, 0);
}

int feh_thumbnail_scan_took_over(winwidget w)
{
	return g.initialized && g.win && w == g.win && !g.viewer_mode
		&& w->type == WIN_TYPE_THUMBNAIL && g.waiting_viewer_scan;
}

void feh_thumbnail_viewer_changed(winwidget w, gib_list *node)
{
	int idx;

	if (!g.initialized || !g.win || !g.viewer_mode || w != g.win)
		return;
	if (!node || !node->data)
		return;
	if (gib_list_find_by_data(filelist, node->data) != node)
		return;
	idx = grid_find_cell_node(node);
	if (idx < 0) {
		/* The file list changed behind the grid; rebuild it. */
		grid_build_cells(FEH_FILE(node->data)->filename, 0, 0);
		idx = grid_find_cell_node(node);
	}
	if (idx >= 0) {
		grid_set_selected(idx);
		g.pending_reveal = 1;
	}
}

void feh_thumbnail_viewer_scan_ready(winwidget w, gib_list *target)
{
	const char *wanted = NULL;

	if (!g.initialized || !g.win || w != g.win ||
			!g.waiting_viewer_scan)
		return;
	g.waiting_viewer_scan = 0;
	filelist_len = gib_list_length(filelist);
	if (target && target->data)
		wanted = FEH_FILE(target->data)->filename;
	grid_build_cells(wanted, 0, 0);
	g.pending_reveal = 1;
	winwidget_set_status(g.win, NULL);
	winwidget_render_image(g.win, 0, 0);
}

void feh_thumbnail_viewer_file_removed(winwidget w)
{
	int old = g.selected;
	const char *wanted = NULL;

	if (!g.initialized || !g.win || !g.viewer_mode || w != g.win)
		return;
	if (current_file && current_file->data &&
			gib_list_find_by_data(filelist, current_file->data) == current_file)
		wanted = FEH_FILE(current_file->data)->filename;
	filelist_len = gib_list_length(filelist);
	grid_build_cells(wanted, old, 0);
	g.pending_reveal = 1;
}

int feh_thumbnail_is_linked_viewer(winwidget w)
{
	return g.initialized && g.win && g.viewer_mode && w == g.win;
}

void feh_thumbnail_window_closing(winwidget w)
{
	if (!g.initialized || !w)
		return;

	if (w != g.win)
		return;
	feh_remove_timer_by_name("GRID_SCAN_POLL");
	feh_remove_timer_by_name("GRID_TILE_POLL");
	g.win = NULL;
	grid_clear_cells();
	free(g.saved_selection);
	g.saved_selection = NULL;
	g.viewer_mode = 0;
	g.scanning = 0;
	g.scan_prepares = 0;
	g.initial_scan = 0;
	g.waiting_viewer_scan = 0;
	g.selected = -1;
	g.scroll = 0;
	(void) shutting_down;
}

void feh_thumbnail_shutdown_begin(void)
{
	shutting_down = 1;
}

/* ------------------------------------------------------------------ */
/* Optional XDG thumbnail cache                                       */
/* ------------------------------------------------------------------ */

static char *thumbnail_get_prefix(void)
{
	char *dir = NULL, *home, *xdg_cache_home;

	if (!cache_dir)
		return NULL;
	xdg_cache_home = getenv("XDG_CACHE_HOME");
	if (xdg_cache_home && xdg_cache_home[0] == '/') {
		dir = estrjoin("/", xdg_cache_home, "thumbnails", cache_dir, NULL);
	} else {
		home = getenv("HOME");
		if (home && home[0] == '/')
			dir = estrjoin("/", home, ".cache/thumbnails", cache_dir, NULL);
	}
	return dir;
}

static char *thumbnail_get_name_uri(char *name)
{
	char *cwd, *uri = NULL;

	if (!path_is_url(name)) {
		if (name[0] != '/') {
			if ((strncmp(name, "./", 2)) == 0)
				name += 2;
			cwd = getcwd(NULL, 0);
			uri = estrjoin("/", "file:/", cwd, name, NULL);
			free(cwd);
		} else {
			uri = estrjoin(NULL, "file://", name, NULL);
		}
	} else {
		uri = estrdup(name);
	}
	return uri;
}

static char *thumbnail_get_name_md5(char *uri)
{
	int i;
	char *pos, *md5_name;
	md5_state_t pms;
	md5_byte_t digest[16];

	md5_init(&pms);
	md5_append(&pms, (unsigned char *) uri, strlen(uri));
	md5_finish(&pms, digest);

	md5_name = emalloc(32 + 4 + 1);
	for (i = 0, pos = md5_name; i < 16; i++, pos += 2)
		sprintf(pos, "%02x", digest[i]);
	sprintf(pos, ".png");
	return md5_name;
}

static char *thumbnail_get_name(char *uri)
{
	char *prefix, *thumb_file = NULL, *md5_name;

	prefix = thumbnail_get_prefix();
	if (prefix) {
		md5_name = thumbnail_get_name_md5(uri);
		thumb_file = estrjoin("/", prefix, md5_name, NULL);
		free(md5_name);
		free(prefix);
	}
	return thumb_file;
}

static void thumbnail_setup_thumbnail_dir(void)
{
	struct stat sb;
	char *dir, *p;

	dir = thumbnail_get_prefix();
	if (!dir)
		return;
	if (!stat(dir, &sb)) {
		if (!S_ISDIR(sb.st_mode))
			weprintf("%s should be a directory", dir);
		free(dir);
		return;
	}
	for (p = dir + 1; *p; p++) {
		if (*p != '/')
			continue;
		*p = 0;
		if (stat(dir, &sb) != 0)
			if (mkdir(dir, 0700) == -1)
				weprintf("unable to create directory %s", dir);
		*p = '/';
	}
	if (stat(dir, &sb) != 0)
		if (mkdir(dir, 0700) == -1)
			weprintf("unable to create directory %s", dir);
	free(dir);
}

int feh_thumbnail_cache_read(feh_file *file, Imlib_Image *out,
		int *orig_w, int *orig_h)
{
	struct stat sb;
	char *uri, *thumb_file;
	gib_hash *hash;
	time_t mtime = 0;

	if (!cache_enabled || !file || !file->filename || !out)
		return 0;
	*out = NULL;
	if (orig_w)
		*orig_w = 0;
	if (orig_h)
		*orig_h = 0;
	if (stat(file->filename, &sb) != 0)
		return 0;
	uri = thumbnail_get_name_uri(file->filename);
	if (!uri)
		return 0;
	thumb_file = thumbnail_get_name(uri);
	free(uri);
	if (!thumb_file)
		return 0;

	hash = feh_png_read_comments(thumb_file);
	if (hash != NULL) {
		char *c_mtime = gib_hash_get(hash, "Thumb::MTime");
		char *c_width = gib_hash_get(hash, "Thumb::Image::Width");
		char *c_height = gib_hash_get(hash, "Thumb::Image::Height");
		if (c_mtime)
			mtime = (time_t) strtol(c_mtime, NULL, 10);
		if (orig_w && c_width)
			*orig_w = atoi(c_width);
		if (orig_h && c_height)
			*orig_h = atoi(c_height);
		gib_hash_free_and_data(hash);
	}
	if (mtime != sb.st_mtime) {
		free(thumb_file);
		return 0;
	}
	if (feh_load_image_char(out, thumb_file) == 0 || !*out) {
		free(thumb_file);
		return 0;
	}
	free(thumb_file);
	return 1;
}

void feh_thumbnail_cache_save(feh_file *file, Imlib_Image image,
		int orig_w, int orig_h)
{
	struct stat sb;
	int tw, th;
	Imlib_Image scaled;
	char *uri, *thumb_file, *prefix, *tmp_thumb_file;
	char c_mtime[128], c_width[32], c_height[32];
	int tmp_fd;
	double ratio;

	if (!cache_enabled || !file || !file->filename || !image)
		return;
	if (orig_w <= 0 || orig_h <= 0)
		return;
	if (stat(file->filename, &sb) != 0)
		return;
	tw = orig_w;
	th = orig_h;
	if (tw > cache_dim || th > cache_dim) {
		ratio = (double) orig_w / (double) orig_h;
		if (ratio > 1.0) {
			tw = cache_dim;
			th = (int) ((double) cache_dim / ratio + 0.5);
		} else if (ratio < 1.0) {
			th = cache_dim;
			tw = (int) ((double) cache_dim * ratio + 0.5);
		} else {
			tw = cache_dim;
			th = cache_dim;
		}
		if (tw < 1)
			tw = 1;
		if (th < 1)
			th = 1;
	}
	scaled = gib_imlib_create_cropped_scaled_image(image, 0, 0,
			orig_w, orig_h, tw, th, 1);
	if (!scaled)
		return;

	uri = thumbnail_get_name_uri(file->filename);
	if (!uri) {
		gib_imlib_free_image_and_decache(scaled);
		return;
	}
	thumb_file = thumbnail_get_name(uri);
	prefix = thumbnail_get_prefix();
	if (!thumb_file || !prefix) {
		free(uri);
		free(thumb_file);
		free(prefix);
		gib_imlib_free_image_and_decache(scaled);
		return;
	}
	tmp_thumb_file = estrjoin("/", prefix, ".feh_thumbnail_XXXXXX", NULL);
	free(prefix);
	tmp_fd = mkstemp(tmp_thumb_file);
	if (tmp_fd >= 0) {
		snprintf(c_mtime, sizeof(c_mtime), "%lld",
				(long long) sb.st_mtime);
		snprintf(c_width, sizeof(c_width), "%d", orig_w);
		snprintf(c_height, sizeof(c_height), "%d", orig_h);
		if (!feh_png_write_png_fd(scaled, tmp_fd, "Thumb::URI", uri,
					"Thumb::MTime", c_mtime,
					"Thumb::Image::Width", c_width,
					"Thumb::Image::Height", c_height)) {
			rename(tmp_thumb_file, thumb_file);
		} else {
			unlink(tmp_thumb_file);
		}
		close(tmp_fd);
	}
	free(tmp_thumb_file);
	free(uri);
	free(thumb_file);
	gib_imlib_free_image_and_decache(scaled);
}
