/* keyevents.c

Copyright (C) 1999-2003 Tom Gilbert.
Copyright (C) 2010-2020 Birte Kristina Friesel.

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
#include "thumbnail.h"
#include "filelist.h"
#include "winwidget.h"
#include "options.h"
#include "timers.h"
#include <termios.h>

struct __fehkey keys[EVENT_LIST_END];
struct termios old_term_settings;
unsigned char control_via_stdin = 0;

void setup_stdin(void) {
	struct termios ctrl;

	control_via_stdin = 1;

	if (tcgetattr(STDIN_FILENO, &old_term_settings) == -1)
		eprintf("tcgetattr failed");
	if (tcgetattr(STDIN_FILENO, &ctrl) == -1)
		eprintf("tcgetattr failed");

	ctrl.c_iflag &= ~(PARMRK | ISTRIP
			| INLCR | IGNCR | IXON);
	ctrl.c_lflag &= ~(ECHO | ICANON | IEXTEN);
	ctrl.c_cflag &= ~(CSIZE | PARENB);
	ctrl.c_cflag |= CS8;

	if (tcsetattr(STDIN_FILENO, TCSANOW, &ctrl) == -1)
		eprintf("tcsetattr failed");
}

void restore_stdin(void) {
	if (tcsetattr(STDIN_FILENO, TCSANOW, &old_term_settings) == -1)
		eprintf("tcsetattr failed");
}

static void feh_set_kb(char *name, unsigned int s0, unsigned int y0,
		unsigned int s1, unsigned int y1, unsigned int s2, unsigned int y2) {
	static int key_index = 0;
	fehkey *key = &keys[key_index];
	key->keystates[0] = s0;
	key->keystates[1] = s1;
	key->keystates[2] = s2;
	key->keysyms[0] = y0;
	key->keysyms[1] = y1;
	key->keysyms[2] = y2;
	key->state = 0;
	key->button = 0;
	key->name = name;
	key_index++;
}

static inline int ignore_space(int keysym) {
	/*
	 * Passing values which do not fit inside a signed 8bit char to isprint,
	 * isspace and the likes is undefined behaviour... which glibc (for some
	 * values) implements as a segmentation fault. So let's not do that.
	 */
	return ((keysym <= 127) && (keysym >= -128) && isprint(keysym) && !isspace(keysym));
}

static void feh_set_parse_kb_partial(fehkey *key, int index, char *ks) {
	char *cur = ks;
	int mod = 0;

	if (!*ks) {
		key->keysyms[index] = 0;
		return;
	}

	while (cur[1] == '-') {
		switch (cur[0]) {
			case 'C':
				mod |= ControlMask;
				break;
			case 'S':
				mod |= ShiftMask;
				break;
			case '1':
				mod |= Mod1Mask;
				break;
			case '4':
				mod |= Mod4Mask;
				break;
			default:
				weprintf("keys: invalid modifier %c in \"%s\"", cur[0], ks);
				break;
		}
		cur += 2;
	}

	key->keysyms[index] = XStringToKeysym(cur);
	if (ignore_space(key->keysyms[index]))
		mod &= ~ShiftMask;
	key->keystates[index] = mod;

	if (key->keysyms[index] == NoSymbol)
		weprintf("keys: Invalid keysym: %s", cur);
}

void init_keyevents(void) {
	char *home = NULL;
	char *confhome = NULL;
	char *confpath = NULL;
	char line[128];
	char action[32], k1[32], k2[32], k3[32];
	fehkey *cur_kb = NULL;
	FILE *conf = NULL;
	int read = 0;

	/*
	 * The feh_set_kb statements must have the same order as the key_action
	 * enum.
	 */

	feh_set_kb("menu_close" , 0, XK_Escape    , 0, 0            , 0, 0);
	feh_set_kb("menu_parent", 0, XK_Left      , 0, 0            , 0, 0);
	feh_set_kb("menu_down", 0, XK_Down      , 0, 0            , 0, 0);
	feh_set_kb("menu_up", 0, XK_Up        , 0, 0            , 0, 0);
	feh_set_kb("menu_child", 0, XK_Right     , 0, 0            , 0, 0);
	feh_set_kb("menu_select", 0, XK_Return    , 0, XK_space     , 0, 0);
	feh_set_kb("scroll_left",0, XK_KP_Left   , 4, XK_Left      , 0, 0);
	feh_set_kb("scroll_right", 0,XK_KP_Right  , 4, XK_Right     , 0, 0);
	feh_set_kb("scroll_down",0, XK_KP_Down   , 4, XK_Down      , 0, 0);
	feh_set_kb("scroll_up",  0, XK_KP_Up     , 4, XK_Up        , 0, 0);
	feh_set_kb("scroll_left_page" , 8, XK_Left , 0, 0          , 0, 0);
	feh_set_kb("scroll_right_page", 8, XK_Right, 0, 0          , 0, 0);
	feh_set_kb("scroll_down_page" , 8, XK_Down , 0, 0          , 0, 0);
	feh_set_kb("scroll_up_page" , 8, XK_Up   , 0, 0          , 0, 0);
	feh_set_kb("prev_img"  , 0, XK_Left      , 0, XK_p         , 0, XK_BackSpace);
	/* feh-dx: Enter advances to the next picture; action_0 stays on 0/KP 0. */
	feh_set_kb("next_img"  , 0, XK_Right     , 0, XK_n         , 0, XK_Return);
	feh_set_kb("jump_back" , 0, XK_Page_Up   , 0, XK_KP_Page_Up, 0, 0);
	feh_set_kb("jump_fwd"  , 0, XK_Page_Down , 0, XK_KP_Page_Down,0,0);
	feh_set_kb("prev_dir"  , 0, XK_bracketleft, 0, 0           , 0, 0);
	feh_set_kb("next_dir"  , 0, XK_bracketright, 0, 0          , 0, 0);
	feh_set_kb("jump_random" ,0, XK_z         , 0, 0            , 0, 0);
	feh_set_kb("randomize" , 4, XK_r         , 0, 0            , 0, 0);
	feh_set_kb("quit"      , 0, XK_Escape    , 0, XK_q         , 0, 0);
	feh_set_kb("close"     , 0, XK_x         , 0, 0            , 0, 0);
	feh_set_kb("remove"    , 0, XK_Delete    , 0, 0            , 0, 0);
	feh_set_kb("delete"    , 4, XK_Delete    , 0, 0            , 0, 0);
	feh_set_kb("jump_first" , 0, XK_Home      , 0, XK_KP_Home   , 0, 0);
	feh_set_kb("jump_last" , 0, XK_End       , 0, XK_KP_End    , 0, 0);
	feh_set_kb("action_0"  , 0, XK_0         , 0, XK_KP_0      , 0, 0);
	feh_set_kb("action_1"  , 0, XK_1         , 0, XK_KP_1      , 0, 0);
	feh_set_kb("action_2"  , 0, XK_2         , 0, XK_KP_2      , 0, 0);
	feh_set_kb("action_3"  , 0, XK_3         , 0, XK_KP_3      , 0, 0);
	feh_set_kb("action_4"  , 0, XK_4         , 0, XK_KP_4      , 0, 0);
	feh_set_kb("action_5"  , 0, XK_5         , 0, XK_KP_5      , 0, 0);
	feh_set_kb("action_6"  , 0, XK_6         , 0, XK_KP_6      , 0, 0);
	feh_set_kb("action_7"  , 0, XK_7         , 0, XK_KP_7      , 0, 0);
	feh_set_kb("action_8"  , 0, XK_8         , 0, XK_KP_8      , 0, 0);
	feh_set_kb("action_9"  , 0, XK_9         , 0, XK_KP_9      , 0, 0);
	/* feh-dx: Up/Down rotate on screen; -/= zoom */
	feh_set_kb("zoom_in"   , 0, XK_equal     , 0, XK_KP_Add    , 0, XK_plus);
	feh_set_kb("zoom_out"  , 0, XK_minus     , 0, XK_KP_Subtract,0, 0);
	feh_set_kb("zoom_default" , 0, XK_KP_Multiply, 0, XK_asterisk,0, 0);
	/* feh-dx: Space toggles fit-to-window / 100% */
	feh_set_kb("zoom_fit"  , 0, XK_space     , 0, XK_KP_Divide , 0, 0);
	feh_set_kb("zoom_fill" , 0, XK_exclam    , 0, 0            , 0, 0);
	feh_set_kb("size_to_image" , 0, XK_w      , 0, 0            , 0, 0);
	feh_set_kb("render"    , 0, XK_KP_Begin  , 0, XK_R         , 0, 0);
	feh_set_kb("toggle_actions" , 0, XK_a, 0, 0, 0, 0);
	feh_set_kb("toggle_aliasing" , 0, XK_A, 0, 0, 0, 0);
	feh_set_kb("toggle_auto_zoom" , 0, XK_Z, 0, 0, 0, 0);
#ifdef HAVE_LIBEXIF
	feh_set_kb("toggle_exif" , 0, XK_e, 0, 0, 0, 0);
#endif
	feh_set_kb("toggle_filenames" , 0, XK_d, 0, 0, 0, 0);
	feh_set_kb("toggle_info" , 0, XK_i, 0, 0, 0, 0);
	feh_set_kb("toggle_pointer" , 0, XK_o, 0, 0, 0, 0);
	feh_set_kb("toggle_caption" , 0, XK_c, 0, 0, 0, 0);
	feh_set_kb("toggle_pause" , 0, XK_h, 0, 0, 0, 0);
	feh_set_kb("toggle_menu" , 0, XK_m, 0, 0, 0, 0);
	feh_set_kb("toggle_fullscreen" , 0, XK_f, 0, 0, 0, 0);
	feh_set_kb("reload_image" , 0, XK_r, 0, 0, 0, 0);
	feh_set_kb("save_image" , 0, XK_s, 0, 0, 0, 0);
	feh_set_kb("save_filelist" , 0, XK_L, 0, 0, 0, 0);
	feh_set_kb("orient_1" , 0, XK_Up, 0, XK_greater, 0, 0);
	feh_set_kb("orient_3" , 0, XK_Down, 0, XK_less, 0, 0);
	feh_set_kb("flip" , 0, XK_underscore, 0, 0, 0, 0);
	feh_set_kb("mirror" , 0, XK_bar, 0, 0, 0, 0);
	feh_set_kb("reload_minus" , 0, 0, 0, 0, 0, 0);
	feh_set_kb("reload_plus" , 0, 0, 0, 0, 0, 0);
	feh_set_kb("toggle_keep_vp" , 0, XK_k, 0, 0, 0, 0);
	feh_set_kb("toggle_fixed_geometry" , 0, XK_g, 0, 0, 0, 0);
	feh_set_kb("pan" , 0, 0, 0, 0, 0, 0);
	feh_set_kb("zoom" , 0, 0, 0, 0, 0, 0);
	feh_set_kb("blur" , 0, 0, 0, 0, 0, 0);
	feh_set_kb("rotate" , 0, 0, 0, 0, 0, 0);
	feh_set_kb("prev_frame" , 0, XK_comma, 0, 0, 0, 0);
	feh_set_kb("next_frame" , 0, XK_period, 0, 0, 0, 0);
	feh_set_kb("toggle_animation" , 0, XK_slash, 0, 0, 0, 0);
	/* feh-dx: Ctrl+c copies the image; Ctrl+Shift+c reports keysym XK_C and
	 * Shift is stripped for printable keys, so bind it as XK_C + Shift. */
	feh_set_kb("copy_image" , 4, XK_c, 0, 0, 0, 0);
	feh_set_kb("copy_path" , 4, XK_C, 0, 0, 0, 0);
	feh_set_kb("grid_left", 0, XK_Left, 0, 0, 0, 0);
	feh_set_kb("grid_right", 0, XK_Right, 0, 0, 0, 0);
	feh_set_kb("grid_up", 0, XK_Up, 0, 0, 0, 0);
	feh_set_kb("grid_down", 0, XK_Down, 0, 0, 0, 0);
	feh_set_kb("grid_page_up", 0, XK_Page_Up, 0, XK_KP_Page_Up, 0, 0);
	feh_set_kb("grid_page_down", 0, XK_Page_Down, 0, XK_KP_Page_Down, 0, 0);
	feh_set_kb("grid_first", 0, XK_Home, 0, XK_KP_Home, 0, 0);
	feh_set_kb("grid_last", 0, XK_End, 0, XK_KP_End, 0, 0);
	feh_set_kb("grid_open", 0, XK_Return, 0, XK_KP_Enter, 0, 0);
	feh_set_kb("toggle_thumbnails", 0, XK_t, 0, 0, 0, 0);

	home = getenv("HOME");
	confhome = getenv("XDG_CONFIG_HOME");

	if (confhome)
		confpath = estrjoin("/", confhome, "feh-dx/keys", NULL);
	else if (home)
		confpath = estrjoin("/", home, ".config/feh-dx/keys", NULL);
	else
		return;

	conf = fopen(confpath, "r");

	free(confpath);

	if (!conf && ((conf = fopen("/etc/feh-dx/keys", "r")) == NULL))
		return;

	while (fgets(line, sizeof(line), conf)) {
		*action = '\0';
		*k1 = '\0';
		*k2 = '\0';
		*k3 = '\0';
		cur_kb = NULL;

		read = sscanf(line, "%31s %31s %31s %31s\n",
			(char *) &action, (char *) &k1, (char* ) &k2, (char *) &k3);

		if ((read == EOF) || (read == 0) || (line[0] == '#'))
			continue;

		cur_kb = feh_str_to_kb(action);

		if (cur_kb) {
			feh_set_parse_kb_partial(cur_kb, 0, k1);
			feh_set_parse_kb_partial(cur_kb, 1, k2);
			feh_set_parse_kb_partial(cur_kb, 2, k3);
		} else {
			weprintf("keys: Invalid action: %s", action);
		}
	}
	fclose(conf);
}

static const char *feh_key_sym_name(unsigned int sym)
{
	static char printable[2];

	switch (sym) {
		case XK_Left:
			return "Left";
		case XK_Right:
			return "Right";
		case XK_Up:
			return "Up";
		case XK_Down:
			return "Down";
		case XK_Page_Up:
			return "PageUp";
		case XK_Page_Down:
			return "PageDown";
		case XK_Home:
			return "Home";
		case XK_End:
			return "End";
		case XK_Return:
			return "Enter";
		case XK_Escape:
			return "Esc";
		case XK_BackSpace:
			return "Backspace";
		case XK_Delete:
			return "Delete";
		case XK_Insert:
			return "Insert";
		case XK_Tab:
			return "Tab";
		case XK_space:
			return "Space";
		case XK_KP_Left:
			return "KP Left";
		case XK_KP_Right:
			return "KP Right";
		case XK_KP_Up:
			return "KP Up";
		case XK_KP_Down:
			return "KP Down";
		case XK_KP_Page_Up:
			return "KP PageUp";
		case XK_KP_Page_Down:
			return "KP PageDown";
		case XK_KP_Home:
			return "KP Home";
		case XK_KP_End:
			return "KP End";
		case XK_KP_Begin:
			return "KP 5";
		case XK_KP_Enter:
			return "KP Enter";
		case XK_KP_Add:
			return "KP +";
		case XK_KP_Subtract:
			return "KP -";
		case XK_KP_Multiply:
			return "KP *";
		case XK_KP_Divide:
			return "KP /";
	}

	if ((sym >= XK_space) && (sym <= XK_asciitilde)) {
		printable[0] = (char) sym;
		printable[1] = '\0';
		return printable;
	}

	return XKeysymToString(sym);
}

static void feh_key_append(char *buf, size_t len, const char *text)
{
	size_t used;

	if (!buf || !len)
		return;

	used = strlen(buf);
	if (used + 1 >= len)
		return;
	strncat(buf, text, len - used - 1);
}

char *feh_key_action_string(int action, char *buf, size_t len)
{
	fehkey *key;
	int i;

	if (!buf || !len)
		return NULL;

	buf[0] = '\0';
	if ((action < 0) || (action >= EVENT_LIST_END))
		return NULL;

	key = &keys[action];
	for (i = 0; i < 3; i++) {
		char part[64];
		unsigned int state;
		const char *name;

		if (!key->keysyms[i])
			break;

		name = feh_key_sym_name(key->keysyms[i]);
		if (!name)
			continue;

		part[0] = '\0';
		state = key->keystates[i];
		if (state & ControlMask)
			feh_key_append(part, sizeof(part), "Ctrl+");
		if (state & ShiftMask)
			feh_key_append(part, sizeof(part), "Shift+");
		if (state & Mod1Mask)
			feh_key_append(part, sizeof(part), "Alt+");
		if (state & Mod4Mask)
			feh_key_append(part, sizeof(part), "Super+");
		feh_key_append(part, sizeof(part), name);

		if (buf[0])
			feh_key_append(buf, len, ", ");
		feh_key_append(buf, len, part);

		if (strlen(buf) + 1 >= len)
			break;
	}

	return buf[0] ? buf : NULL;
}

static short feh_is_kp(unsigned int key_index, unsigned int state,
		unsigned int sym, unsigned int button) {
	int i;

	if (sym != NoSymbol) {
		for (i = 0; i < 3; i++) {
			if (
					(keys[key_index].keysyms[i] == sym) &&
					(keys[key_index].keystates[i] == state))
				return 1;
			else if (keys[key_index].keysyms[i] == 0)
				return 0;
		}
		return 0;
	}
	if ((keys[key_index].state == state)
			&& (keys[key_index].button == button)) {
		return 1;
	}
	return 0;
}

void feh_event_invoke_action(winwidget winwid, unsigned char action)
{
	struct stat st;
	if (opt.actions[action]) {
		if (winwid->type == WIN_TYPE_THUMBNAIL) {
			feh_file *thumbfile;
			thumbfile = feh_thumbnail_get_selected_file();

			if (thumbfile) {
				feh_action_run(thumbfile, opt.actions[action], winwid);

				if (!opt.hold_actions[action])
					feh_thumbnail_remove_selected(0);
			}
		} else if (opt.slideshow) {
			feh_action_run(FEH_FILE(winwid->file->data), opt.actions[action], winwid);

			if (opt.hold_actions[action])
				slideshow_reload_image(winwid, 1, 1);
			else if (stat(FEH_FILE(winwid->file->data)->filename, &st) == -1)
				feh_filelist_image_remove(winwid, 0);
			else
				slideshow_change_image(winwid, SLIDE_NEXT, 1);

		} else if ((winwid->type == WIN_TYPE_SINGLE)
				|| (winwid->type == WIN_TYPE_THUMBNAIL_VIEWER)) {
			feh_action_run(FEH_FILE(winwid->file->data), opt.actions[action], winwid);

			if (opt.hold_actions[action])
				slideshow_reload_image(winwid, 1, 1);
			else
				winwidget_destroy(winwid);
		}
	}
	return;
}

void feh_event_handle_stdin(void)
{
	char stdin_buf[2];
	static char is_esc = 0;
	KeySym keysym = NoSymbol;
	if (read(STDIN_FILENO, &stdin_buf, 1) <= 0) {
		control_via_stdin = 0;
		if (isatty(STDIN_FILENO) && getpgrp() == (tcgetpgrp(STDIN_FILENO))) {
			weprintf("reading a command from stdin failed - disabling control via stdin");
			restore_stdin();
		}
		return;
	}
	stdin_buf[1] = '\0';

	// escape?
	if (stdin_buf[0] == 0x1b) {
		is_esc = 1;
		return;
	}
	if ((is_esc == 1) && (stdin_buf[0] == '[')) {
		is_esc = 2;
		return;
	}

	if (stdin_buf[0] == ' ')
		keysym = XK_space;
	else if (stdin_buf[0] == '\n')
		keysym = XK_Return;
	else if ((stdin_buf[0] == '\b') || (stdin_buf[0] == 127))
		keysym = XK_BackSpace;
	else if (is_esc == 2) {
		if (stdin_buf[0] == 'A')
			keysym = XK_Up;
		else if (stdin_buf[0] == 'B')
			keysym = XK_Down;
		else if (stdin_buf[0] == 'C')
			keysym = XK_Right;
		else if (stdin_buf[0] == 'D')
			keysym = XK_Left;
		is_esc = 0;
	}
	else
		keysym = XStringToKeysym(stdin_buf);

	if (window_num && keysym)
		feh_event_handle_generic(windows[0], is_esc * Mod1Mask, keysym, 0, NULL, 0);

	is_esc = 0;
}

void feh_event_handle_keypress(XEvent * ev)
{
	int state;
	char kbuf[20];
	unsigned long int kbuf_used = 0;
	KeySym keysym;
	XKeyEvent *kev;
	winwidget winwid = NULL;
	feh_menu_item *selected_item;
	feh_menu *selected_menu;

	winwid = winwidget_get_from_window(ev->xkey.window);

	/* nuke dupe events, unless we're typing text */
	if (winwid && !winwid->caption_entry) {
		while (XCheckTypedWindowEvent(disp, ev->xkey.window, KeyPress, ev));
	}

	kev = (XKeyEvent *) ev;
	if (input_context != NULL) {
		kbuf_used = Xutf8LookupString(input_context, kev, (char *) kbuf, sizeof(kbuf), &keysym, NULL);
	} else {
		kbuf_used = XLookupString(&ev->xkey, (char *) kbuf, sizeof(kbuf), &keysym, NULL);
	}
	if (kbuf_used < sizeof(kbuf)) {
		kbuf[kbuf_used] = 0;
	} else {
		kbuf[19] = 0;
	}
	D(("X(utf8)LookupString set kbuf = %s, keysym = %08x\n", kbuf, keysym));
	state = kev->state & (ControlMask | ShiftMask | Mod1Mask | Mod4Mask);

	if (ignore_space(keysym))
		state &= ~ShiftMask;

	/* menus are showing, so this is a menu control keypress */
	if (ev->xbutton.window == menu_cover) {
		selected_item = feh_menu_find_selected_r(menu_root, &selected_menu);
		if (feh_is_kp(EVENT_menu_close, state, keysym, 0))
			feh_menu_hide(menu_root, True);
		else if (feh_is_kp(EVENT_menu_parent, state, keysym, 0))
			feh_menu_select_parent(selected_menu);
		else if (feh_is_kp(EVENT_menu_down, state, keysym, 0))
			feh_menu_select_next(selected_menu, selected_item);
		else if (feh_is_kp(EVENT_menu_up, state, keysym, 0))
			feh_menu_select_prev(selected_menu, selected_item);
		else if (feh_is_kp(EVENT_menu_child, state, keysym, 0))
			feh_menu_select_submenu(selected_menu);
		else if (feh_is_kp(EVENT_menu_select, state, keysym, 0))
			feh_menu_item_activate(selected_menu, selected_item);
		return;
	}

	if (winwid == NULL)
		return;

	if (XFilterEvent(ev, None)) {
		D(("Event filtered\n"));
		return;
	}

	feh_event_handle_generic(winwid, state, keysym, 0, kbuf, kbuf_used);
}

fehkey *feh_str_to_kb(char *action)
{
	for (unsigned int i = 0; i < EVENT_LIST_END; i++) {
		if (!strcmp(action, keys[i].name)) {
			return &keys[i];
		}
	}
	return NULL;
}

void feh_event_handle_generic(winwidget winwid, unsigned int state, KeySym keysym, unsigned int button, char *buf, unsigned int buf_len) {
	int curr_screen = 0;

	if (winwid->caption_entry && (keysym != NoSymbol)) {
		switch (keysym) {
		case XK_Return:
			if (state & ControlMask) {
				/* insert actual newline */
				ESTRAPPEND(FEH_FILE(winwid->file->data)->caption, "\n");
				winwidget_render_image_cached(winwid);
			} else {
				/* finish caption entry, write to captions file */
				FILE *fp;
				char *caption_filename;
				caption_filename =
					build_caption_filename(FEH_FILE(winwid->file->data), 1);
				winwid->caption_entry = 0;
				winwidget_render_image_cached(winwid);
				XFreePixmap(disp, winwid->bg_pmap_cache);
				winwid->bg_pmap_cache = 0;
				fp = fopen(caption_filename, "w");
				if (!fp) {
					eprintf("couldn't write to captions file %s:", caption_filename);
					return;
				}
				fprintf(fp, "%s", FEH_FILE(winwid->file->data)->caption);
				free(caption_filename);
				fclose(fp);
			}
			break;
		case XK_Escape:
			/* revert caption */
			winwid->caption_entry = 0;
			free(FEH_FILE(winwid->file->data)->caption);
			FEH_FILE(winwid->file->data)->caption = NULL;
			winwidget_render_image_cached(winwid);
			XFreePixmap(disp, winwid->bg_pmap_cache);
			winwid->bg_pmap_cache = 0;
			break;
		case XK_BackSpace:
			/*
			 * The C grammar is funny. Labels (e.g., this case block) must precede a statement (e.g., a function call) – a variable declaration is not a statement.
			 * This load-bearing semicolon satisfies -Wfree-labels; otherwise we'd get "a label can only be part of a statement and a declaration is not a statement".
			 */
			;
			char *caption = FEH_FILE(winwid->file->data)->caption;
			if (caption && *caption) {
				size_t cpos = strlen(caption);
				while (--cpos && (caption[cpos] & 0x80) && !(caption[cpos] & 0x40)) {}
				caption[cpos] = '\0';
				winwidget_render_image_cached(winwid);
			}
			break;
		default:
			/* append to caption */
			if ((buf != NULL) && buf_len) {
				ESTRAPPEND(FEH_FILE(winwid->file->data)->caption, buf);
			} else if (isascii(keysym)) {
				// TODO update feh_event_handle_stdin to pass buf as well.
				ESTRAPPEND_CHAR(FEH_FILE(winwid->file->data)->caption, keysym);
			}
			winwidget_render_image_cached(winwid);
			break;
		}
		return;
	}

	if (winwid->type == WIN_TYPE_SLIDESHOW
			&& feh_is_kp(EVENT_toggle_thumbnails, state, keysym, button)) {
		feh_thumbnail_toggle(winwid);
		return;
	}
	if (winwid->type == WIN_TYPE_THUMBNAIL) {
		if (feh_is_kp(EVENT_grid_left, state, keysym, button)) {
			feh_thumbnail_grid_left();
			return;
		}
		if (feh_is_kp(EVENT_grid_right, state, keysym, button)) {
			feh_thumbnail_grid_right();
			return;
		}
		if (feh_is_kp(EVENT_grid_up, state, keysym, button)) {
			feh_thumbnail_grid_up();
			return;
		}
		if (feh_is_kp(EVENT_grid_down, state, keysym, button)) {
			feh_thumbnail_grid_down();
			return;
		}
		if (feh_is_kp(EVENT_grid_page_up, state, keysym, button)) {
			feh_thumbnail_grid_page_up();
			return;
		}
		if (feh_is_kp(EVENT_grid_page_down, state, keysym, button)) {
			feh_thumbnail_grid_page_down();
			return;
		}
		if (feh_is_kp(EVENT_grid_first, state, keysym, button)) {
			feh_thumbnail_grid_first();
			return;
		}
		if (feh_is_kp(EVENT_grid_last, state, keysym, button)) {
			feh_thumbnail_grid_last();
			return;
		}
		if (feh_is_kp(EVENT_grid_open, state, keysym, button)
				|| feh_is_kp(EVENT_render, state, keysym, button)) {
			feh_thumbnail_grid_open();
			return;
		}
		if (feh_is_kp(EVENT_toggle_thumbnails, state, keysym, button)) {
			feh_thumbnail_toggle(winwid);
			return;
		}
		if (feh_is_kp(EVENT_next_img, state, keysym, button)) {
			feh_thumbnail_grid_right();
			return;
		}
		if (feh_is_kp(EVENT_prev_img, state, keysym, button)) {
			feh_thumbnail_grid_left();
			return;
		}
		if (feh_is_kp(EVENT_jump_back, state, keysym, button)) {
			feh_thumbnail_grid_page_up();
			return;
		}
		if (feh_is_kp(EVENT_jump_fwd, state, keysym, button)) {
			feh_thumbnail_grid_page_down();
			return;
		}
		if (feh_is_kp(EVENT_jump_first, state, keysym, button)) {
			feh_thumbnail_grid_first();
			return;
		}
		if (feh_is_kp(EVENT_jump_last, state, keysym, button)) {
			feh_thumbnail_grid_last();
			return;
		}
		if (feh_is_kp(EVENT_jump_random, state, keysym, button)) {
			feh_thumbnail_grid_random();
			return;
		}
		if (feh_is_kp(EVENT_reload_image, state, keysym, button)) {
			feh_thumbnail_rescan();
			return;
		}
		if (feh_is_kp(EVENT_remove, state, keysym, button)) {
			feh_thumbnail_remove_selected(0);
			return;
		}
		if (feh_is_kp(EVENT_delete, state, keysym, button)) {
			feh_thumbnail_remove_selected(1);
			return;
		}
		if (feh_is_kp(EVENT_save_filelist, state, keysym, button)) {
			feh_save_filelist();
			return;
		}
		/* Keys which transform the viewer image do not apply to the grid. */
		if (feh_is_kp(EVENT_scroll_left, state, keysym, button)
				|| feh_is_kp(EVENT_scroll_right, state, keysym, button)
				|| feh_is_kp(EVENT_scroll_down, state, keysym, button)
				|| feh_is_kp(EVENT_scroll_up, state, keysym, button)
				|| feh_is_kp(EVENT_scroll_left_page, state, keysym, button)
				|| feh_is_kp(EVENT_scroll_right_page, state, keysym, button)
				|| feh_is_kp(EVENT_scroll_down_page, state, keysym, button)
				|| feh_is_kp(EVENT_scroll_up_page, state, keysym, button)
				|| feh_is_kp(EVENT_zoom_in, state, keysym, button)
				|| feh_is_kp(EVENT_zoom_out, state, keysym, button)
				|| feh_is_kp(EVENT_zoom_default, state, keysym, button)
				|| feh_is_kp(EVENT_zoom_fit, state, keysym, button)
				|| feh_is_kp(EVENT_zoom_fill, state, keysym, button)
				|| feh_is_kp(EVENT_size_to_image, state, keysym, button)
				|| feh_is_kp(EVENT_toggle_caption, state, keysym, button)
				|| feh_is_kp(EVENT_toggle_pause, state, keysym, button)
				|| feh_is_kp(EVENT_orient_1, state, keysym, button)
				|| feh_is_kp(EVENT_orient_3, state, keysym, button)
				|| feh_is_kp(EVENT_flip, state, keysym, button)
				|| feh_is_kp(EVENT_mirror, state, keysym, button))
			return;
	}

	if (feh_is_kp(EVENT_next_img, state, keysym, button)) {
		if (winwid->type == WIN_TYPE_SLIDESHOW)
			slideshow_change_image(winwid, SLIDE_NEXT, 1);
	}
	else if (feh_is_kp(EVENT_prev_img, state, keysym, button)) {
		if (winwid->type == WIN_TYPE_SLIDESHOW)
			slideshow_change_image(winwid, SLIDE_PREV, 1);
	}
	else if (feh_is_kp(EVENT_scroll_right, state, keysym, button)) {
		winwid->im_x -= opt.scroll_step;;
		winwidget_sanitise_offsets(winwid);
		/* feh-dx: fine scroll should not force nearest-neighbor */
		winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_scroll_left, state, keysym, button)) {
		winwid->im_x += opt.scroll_step;
		winwidget_sanitise_offsets(winwid);
		winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_scroll_down, state, keysym, button)) {
		winwid->im_y -= opt.scroll_step;
		winwidget_sanitise_offsets(winwid);
		winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_scroll_up, state, keysym, button)) {
		winwid->im_y += opt.scroll_step;
		winwidget_sanitise_offsets(winwid);
		winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_scroll_right_page, state, keysym, button)) {
		winwid->im_x -= winwid->w;
		winwidget_sanitise_offsets(winwid);
		winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_scroll_left_page, state, keysym, button)) {
		winwid->im_x += winwid->w;
		winwidget_sanitise_offsets(winwid);
		winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_scroll_down_page, state, keysym, button)) {
		winwid->im_y -= winwid->h;
		winwidget_sanitise_offsets(winwid);
		winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_scroll_up_page, state, keysym, button)) {
		winwid->im_y += winwid->h;
		winwidget_sanitise_offsets(winwid);
		winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_jump_back, state, keysym, button)) {
		if (winwid->type == WIN_TYPE_THUMBNAIL)
			feh_thumbnail_grid_page_up();
		else if (winwid->type == WIN_TYPE_SLIDESHOW)
			slideshow_change_image(winwid, SLIDE_JUMP_BACK, 1);
	}
	else if (feh_is_kp(EVENT_jump_fwd, state, keysym, button)) {
		if (winwid->type == WIN_TYPE_THUMBNAIL)
			feh_thumbnail_grid_page_down();
		else if (winwid->type == WIN_TYPE_SLIDESHOW)
			slideshow_change_image(winwid, SLIDE_JUMP_FWD, 1);
	}
	else if (feh_is_kp(EVENT_next_dir, state, keysym, button)) {
		if (opt.slideshow)
			slideshow_change_image(winwid, SLIDE_JUMP_NEXT_DIR, 1);
	}
	else if (feh_is_kp(EVENT_prev_dir, state, keysym, button)) {
		if (opt.slideshow)
			slideshow_change_image(winwid, SLIDE_JUMP_PREV_DIR, 1);
	}
	else if (feh_is_kp(EVENT_quit, state, keysym, button)) {
		winwidget_destroy_all();
	}
	else if (feh_is_kp(EVENT_delete, state, keysym, button)) {
		if (winwid->type == WIN_TYPE_THUMBNAIL_VIEWER)
			feh_thumbnail_mark_removed(FEH_FILE(winwid->file->data), 1);
		feh_filelist_image_remove(winwid, 1);
	}
	else if (feh_is_kp(EVENT_remove, state, keysym, button)) {
		if (winwid->type == WIN_TYPE_THUMBNAIL_VIEWER)
			feh_thumbnail_mark_removed(FEH_FILE(winwid->file->data), 0);
		feh_filelist_image_remove(winwid, 0);
	}
	else if (feh_is_kp(EVENT_jump_first, state, keysym, button)) {
		if (opt.slideshow)
			slideshow_change_image(winwid, SLIDE_FIRST, 1);
	}
	else if (feh_is_kp(EVENT_jump_last, state, keysym, button)) {
		if (opt.slideshow)
			slideshow_change_image(winwid, SLIDE_LAST, 1);
	}
	else if (feh_is_kp(EVENT_action_0, state, keysym, button)) {
		feh_event_invoke_action(winwid, 0);
	}
	else if (feh_is_kp(EVENT_action_1, state, keysym, button)) {
		feh_event_invoke_action(winwid, 1);
	}
	else if (feh_is_kp(EVENT_action_2, state, keysym, button)) {
		feh_event_invoke_action(winwid, 2);
	}
	else if (feh_is_kp(EVENT_action_3, state, keysym, button)) {
		feh_event_invoke_action(winwid, 3);
	}
	else if (feh_is_kp(EVENT_action_4, state, keysym, button)) {
		feh_event_invoke_action(winwid, 4);
	}
	else if (feh_is_kp(EVENT_action_5, state, keysym, button)) {
		feh_event_invoke_action(winwid, 5);
	}
	else if (feh_is_kp(EVENT_action_6, state, keysym, button)) {
		feh_event_invoke_action(winwid, 6);
	}
	else if (feh_is_kp(EVENT_action_7, state, keysym, button)) {
		feh_event_invoke_action(winwid, 7);
	}
	else if (feh_is_kp(EVENT_action_8, state, keysym, button)) {
		feh_event_invoke_action(winwid, 8);
	}
	else if (feh_is_kp(EVENT_action_9, state, keysym, button)) {
		feh_event_invoke_action(winwid, 9);
	}
	else if (feh_is_kp(EVENT_zoom_in, state, keysym, button)) {
		winwid->old_zoom = winwid->zoom;
		winwid->zoom = winwid->zoom * opt.zoom_rate;

		if (winwid->zoom > ZOOM_MAX)
			winwid->zoom = ZOOM_MAX;

		winwid->im_x = (winwid->w / 2) - (((winwid->w / 2) - winwid->im_x) /
			winwid->old_zoom * winwid->zoom);
		winwid->im_y = (winwid->h / 2) - (((winwid->h / 2) - winwid->im_y) /
			winwid->old_zoom * winwid->zoom);
		winwidget_sanitise_offsets(winwid);
		winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_zoom_out, state, keysym, button)) {
		winwid->old_zoom = winwid->zoom;
		winwid->zoom = winwid->zoom / opt.zoom_rate;

		if (winwid->zoom < ZOOM_MIN)
			winwid->zoom = ZOOM_MIN;

		winwid->im_x = (winwid->w / 2) - (((winwid->w / 2) - winwid->im_x) /
			winwid->old_zoom * winwid->zoom);
		winwid->im_y = (winwid->h / 2) - (((winwid->h / 2) - winwid->im_y) /
			winwid->old_zoom * winwid->zoom);
		winwidget_sanitise_offsets(winwid);
		winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_zoom_default, state, keysym, button)) {
		winwid->zoom = 1.0;
		winwidget_center_image(winwid);
		winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_zoom_fit, state, keysym, button)) {
		double fit_zoom = 1.0;
		int save_zoom_mode = opt.zoom_mode;

		/* feh-dx: spacebar behavior - fit whole image; if already fit, toggle to 100% */
		opt.zoom_mode = ZOOM_MODE_MAX;
		feh_calc_needed_zoom(&fit_zoom, winwid->im_w, winwid->im_h, winwid->w, winwid->h);
		opt.zoom_mode = save_zoom_mode;

		if (fabs(winwid->zoom - fit_zoom) < 0.001)
			winwid->zoom = 1.0;
		else
			winwid->zoom = fit_zoom;
		winwidget_center_image(winwid);
		winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_zoom_fill, state, keysym, button)) {
		int save_zoom = opt.zoom_mode;
		opt.zoom_mode = ZOOM_MODE_FILL;
		feh_calc_needed_zoom(&winwid->zoom, winwid->im_w, winwid->im_h, winwid->w, winwid->h);
		winwidget_center_image(winwid);
		winwidget_render_image(winwid, 0, 0);
		opt.zoom_mode = save_zoom;
	}
	else if (feh_is_kp(EVENT_render, state, keysym, button)) {
		if (winwid->type == WIN_TYPE_THUMBNAIL)
			feh_thumbnail_show_selected();
		else
			winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_toggle_actions, state, keysym, button)) {
		opt.draw_actions = !opt.draw_actions;
		winwidget_rerender_all(0);
	}
	else if (feh_is_kp(EVENT_toggle_aliasing, state, keysym, button)) {
		opt.force_aliasing = !opt.force_aliasing;
		winwid->force_aliasing = opt.force_aliasing;
		winwidget_rerender_all(0);
	}
	else if (feh_is_kp(EVENT_toggle_auto_zoom, state, keysym, button)) {
		opt.zoom_mode = (opt.zoom_mode == 0 ? ZOOM_MODE_MAX : 0);
		winwidget_rerender_all(1);
	}
	else if (feh_is_kp(EVENT_toggle_filenames, state, keysym, button)) {
		opt.draw_filename = !opt.draw_filename;
		winwidget_rerender_all(0);
	}
#ifdef HAVE_LIBEXIF
	else if (feh_is_kp(EVENT_toggle_exif, state, keysym, button)) {
		opt.draw_exif = !opt.draw_exif;
		winwidget_rerender_all(0);
	}
#endif
	else if (feh_is_kp(EVENT_toggle_info, state, keysym, button)) {
		opt.draw_info = !opt.draw_info;
		winwidget_rerender_all(0);
	}
	else if (feh_is_kp(EVENT_toggle_pointer, state, keysym, button)) {
		winwidget_set_pointer(winwid, opt.hide_pointer);
		opt.hide_pointer = !opt.hide_pointer;
	}
	else if (feh_is_kp(EVENT_jump_random, state, keysym, button)) {
		if (winwid->type == WIN_TYPE_THUMBNAIL)
			feh_thumbnail_grid_random();
		else
			slideshow_change_image(winwid, SLIDE_RAND, 1);
	}
	else if (feh_is_kp(EVENT_randomize, state, keysym, button)) {
		/* Re-enter random mode: draw a fresh order.  Wrapping alone no
		 * longer reshuffles, so this is the explicit way to do it. */
		if (winwid->type == WIN_TYPE_SLIDESHOW && filelist_len > 1
				&& winwid->file && winwid->file->data) {
			slideshow_preload_cancel();
			filelist = gib_list_randomize(filelist);
			filelist_len = gib_list_length(filelist);
			current_file = gib_list_find_by_data(filelist,
					FEH_FILE(winwid->file->data));

			if (opt.jump_on_resort)
				slideshow_change_image(winwid, SLIDE_FIRST, 1);
			else {
				winwidget_render_image(winwid, 0, 0);
				slideshow_preload_refresh(winwid);
			}
		}
	}
	else if (feh_is_kp(EVENT_toggle_caption, state, keysym, button)) {
		if (opt.caption_path && path_is_url(FEH_FILE(winwid->file->data)->filename)) {
			im_weprintf(winwid, "Caption entry is not supported on URLs");
		}
		else if (opt.caption_path) {
			/*
			 * editing captions in slideshow mode does not make any sense
			 * at all; this is just in case someone accidentally does it...
			 */
			if (opt.slideshow_delay)
				opt.paused = 1;
			winwid->caption_entry = 1;
		}
		winwidget_render_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_reload_image, state, keysym, button)) {
		slideshow_reload_image(winwid, 0, 0);
	}
	else if (feh_is_kp(EVENT_toggle_pause, state, keysym, button)) {
		slideshow_pause_toggle(winwid);
		/* We need to re-render the image to update the info string immediately. */
		winwidget_render_image(winwid, 0, 0);
	}
#ifdef IMLIB_IMAGE_ANIMATED
	else if (feh_is_kp(EVENT_prev_frame, state, keysym, button)) {
		if (winwid->anim
				&& feh_anim_step_frame(winwid->im, winwid->anim, -1, feh_get_time())) {
			winwidget_clear_view_cache(winwid);
			winwidget_render_image(winwid, 0, 0);
		}
	}
	else if (feh_is_kp(EVENT_next_frame, state, keysym, button)) {
		if (winwid->anim
				&& feh_anim_step_frame(winwid->im, winwid->anim, 1, feh_get_time())) {
			winwidget_clear_view_cache(winwid);
			winwidget_render_image(winwid, 0, 0);
		}
	}
	else if (feh_is_kp(EVENT_toggle_animation, state, keysym, button)) {
		if (winwid->anim) {
			feh_anim_toggle_pause(winwid->anim);
			winwidget_render_image(winwid, 0, 0);
		}
	}
#endif
	else if (feh_is_kp(EVENT_save_image, state, keysym, button)) {
		slideshow_save_image(winwid);
	}
	else if (feh_is_kp(EVENT_save_filelist, state, keysym, button)) {
		if ((winwid->type == WIN_TYPE_THUMBNAIL)
				|| (winwid->type == WIN_TYPE_THUMBNAIL_VIEWER))
			weprintf("Filelist saving is not supported in thumbnail mode");
		else
			feh_save_filelist();
	}
	else if (feh_is_kp(EVENT_size_to_image, state, keysym, button)) {
		winwidget_size_to_image(winwid);
	}
	else if (feh_is_kp(EVENT_copy_image, state, keysym, button)) {
		if (!feh_clipboard_copy_image(winwid))
			weprintf("Failed to copy image to clipboard (need wl-copy or xclip)");
	}
	else if (feh_is_kp(EVENT_copy_path, state, keysym, button)) {
		if (!feh_clipboard_copy_path(winwid))
			weprintf("Failed to copy image path to clipboard (need wl-copy, xclip, or xsel)");
	}
	else if (!opt.no_menus && feh_is_kp(EVENT_toggle_menu, state, keysym, button)) {
		winwidget_show_menu(winwid);
	}
	else if (feh_is_kp(EVENT_close, state, keysym, button)) {
		winwidget_destroy(winwid);
	}
	else if (feh_is_kp(EVENT_orient_1, state, keysym, button)) {
		feh_edit_inplace(winwid, 1);
	}
	else if (feh_is_kp(EVENT_orient_3, state, keysym, button)) {
		feh_edit_inplace(winwid, 3);
	}
	else if (feh_is_kp(EVENT_flip, state, keysym, button)) {
		feh_edit_inplace(winwid, INPLACE_EDIT_FLIP);
	}
	else if (feh_is_kp(EVENT_mirror, state, keysym, button)) {
		feh_edit_inplace(winwid, INPLACE_EDIT_MIRROR);
	}
	else if (feh_is_kp(EVENT_toggle_fullscreen, state, keysym, button)) {
#ifdef HAVE_LIBXINERAMA
		if (opt.xinerama && xinerama_screens) {
			int i, rect[4];

			winwidget_get_geometry(winwid, rect);
			for (i = 0; i < num_xinerama_screens; i++) {
				xinerama_screen = 0;
				if (XY_IN_RECT(rect[0], rect[1],
							xinerama_screens[i].x_org,
							xinerama_screens[i].y_org,
							xinerama_screens[i].width,
							xinerama_screens[i].height)) {
					curr_screen = xinerama_screen = i;
					break;
				}
			}
			if (opt.xinerama_index >= 0)
				curr_screen = xinerama_screen = opt.xinerama_index;
		}
#endif				/* HAVE_LIBXINERAMA */
		if (!winwid->full_screen) {
			/* feh-dx: query the real geometry; winwid->x/y may be stale
			 * if the window manager moved us. */
			winwidget_get_geometry(winwid, NULL);
			winwid->old_w = winwid->w;
			winwid->old_h = winwid->h;
			winwid->old_x = winwid->x;
			winwid->old_y = winwid->y;
		}
		{
			int was_full = winwid->full_screen;
			int restore_w = (was_full && winwid->old_w > 0) ? winwid->old_w : winwid->im_w;
			int restore_h = (was_full && winwid->old_h > 0) ? winwid->old_h : winwid->im_h;
			int restore_x = winwid->old_x;
			int restore_y = winwid->old_y;

			winwid->full_screen = !winwid->full_screen;
			winwidget_destroy_xwin(winwid);
			winwidget_create_window(winwid,
				winwid->full_screen ? winwid->im_w : restore_w,
				winwid->full_screen ? winwid->im_h : restore_h);

			if (!winwid->full_screen && (winwid->old_w > 0 || winwid->old_h > 0)) {
				/* feh-dx: restore previous windowed size/position when leaving fullscreen */
				if (restore_w > 0 && restore_h > 0)
					winwidget_resize(winwid, restore_w, restore_h, 1);
				winwidget_move(winwid, restore_x, restore_y);
			}

			winwidget_render_image(winwid, 1, 0);
			winwidget_show(winwid);

			if (!winwid->full_screen && winwid->old_w > 0) {
				/* Some window managers ignore pre-map moves and place the
				 * window themselves; move once more after it is mapped. */
				winwidget_move(winwid, restore_x, restore_y);
			}
#ifdef HAVE_LIBXINERAMA
			/* if we have xinerama and we're using it, then full screen the window
			 * on the head that the window was active on */
			if (winwid->full_screen == TRUE && opt.xinerama && xinerama_screens) {
				xinerama_screen = curr_screen;
				winwidget_move(winwid,
						xinerama_screens[curr_screen].x_org, xinerama_screens[curr_screen].y_org);
			}
#endif				/* HAVE_LIBXINERAMA */
		}
	}
	else if (feh_is_kp(EVENT_reload_plus, state, keysym, button)){
		if (opt.reload < SLIDESHOW_RELOAD_MAX)
			opt.reload++;
		else if (opt.verbose)
			weprintf("Cannot set RELOAD higher than %f seconds.", opt.reload);
	}
	else if (feh_is_kp(EVENT_reload_minus, state, keysym, button)) {
		if (opt.reload > 1)
			opt.reload--;
		else if (opt.verbose)
			weprintf("Cannot set RELOAD lower than 1 second.");
	}
	else if (feh_is_kp(EVENT_toggle_keep_vp, state, keysym, button)) {
		opt.keep_zoom_vp = !opt.keep_zoom_vp;
	}
	else if (feh_is_kp(EVENT_toggle_fixed_geometry, state, keysym, button)) {
		if (opt.geom_flags & ((WidthValue | HeightValue))) {
			opt.geom_flags &= ~(WidthValue | HeightValue);
		} else {
			opt.geom_flags |= (WidthValue | HeightValue);
			opt.geom_w = winwid->w;
			opt.geom_h = winwid->h;
		}
		winwidget_render_image(winwid, 1, 0);
	}
	return;
}
