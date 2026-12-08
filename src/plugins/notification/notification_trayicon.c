/* Notification plugin for Claws Mail
 * Copyright (C) 2005-2022 Holger Berndt and the Claws Mail Team.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 */

/* This module is of course inspired by the trayicon plugin which is
 * shipped with Claws Mail, copyrighted by the Claws Mail Team. */

#ifdef HAVE_CONFIG_H
#  include "config.h"
#  include "claws-features.h"
#endif

#include <glib.h>
#include <glib/gi18n.h>

#ifdef NOTIFICATION_TRAYICON

#include "notification_trayicon.h"
#include "notification_prefs.h"
#include "notification_core.h"
#include "notification_hotkeys.h"
#include "notification_pixbuf.h"
#include "notification_foldercheck.h"

#include "main.h"
#include "account.h"
#include "mainwindow.h"
#include "prefs_common.h"
#include "alertpanel.h"
#include "gtk/menu.h"
#ifndef USE_ALT_ADDRBOOK
    #include "addressbook.h"
    #include "addrindex.h"
#else
    #include "addressbook-dbus.h"
#endif

#include "gtk/manage_window.h"
#include "common/utils.h"
#include "gtk/gtkutils.h"
#include "inc.h"

static void notification_trayicon_account_list_reset(const gchar *,
														gpointer,
														gboolean);

static GdkPixbuf* notification_trayicon_create(void);

static void notification_trayicon_on_popup_menu(GtkStatusIcon*,guint,
						guint,gpointer);
static gboolean notification_trayicon_on_size_changed(GtkStatusIcon*,
						      gint, gpointer);

static void trayicon_get_all_cb(GtkAction*, gpointer);
static void trayicon_get_from_account_cb(GtkAction*, gpointer);
static void trayicon_compose_cb(GtkAction*, gpointer);
static void trayicon_compose_acc_cb(GtkMenuItem*, gpointer);
static void trayicon_addressbook_cb(GtkAction*, gpointer);
static void trayicon_exit_cb(GtkAction*,gpointer);
static void trayicon_toggle_offline_cb(GtkAction*,gpointer);
#ifdef HAVE_LIBNOTIFY
static void trayicon_toggle_notify_cb(GtkAction*,gpointer);
#endif

#ifdef HAVE_LIBNOTIFY
#include <libnotify/notify.h>

#ifndef NOTIFY_CHECK_VERSION
# define NOTIFY_CHECK_VERSION(a,b,c) 0
#endif

typedef struct {
  gint count;
  gint num_mail;
  gint num_news;
  gint num_calendar;
  gint num_rss;
  gchar *msg_path;
  NotifyNotification *notification;
  GError *error;
} NotificationTrayiconPopup;

static NotificationTrayiconPopup popup;

static gboolean notification_trayicon_popup_add_msg(MsgInfo*,
						    NotificationFolderType);
static gboolean notification_trayicon_popup_create(MsgInfo*,
						   NotificationFolderType);
static void popup_timeout_fun(NotifyNotification*, gpointer);
static void notification_trayicon_popup_free_func(gpointer);
static void notification_trayicon_popup_default_action_cb(NotifyNotification*,
							  const char*,void*);
static gchar* notification_trayicon_popup_assemble_summary(void);
static gchar* notification_trayicon_popup_assemble_body(MsgInfo*);
static void   notification_trayicon_popup_count_msgs(NotificationFolderType);

G_LOCK_DEFINE_STATIC(trayicon_popup);

#endif

static GtkStatusIcon *trayicon;

#ifdef G_OS_WIN32
/* ------------------------------------------------------------------------
 * Native Windows tray icon
 *
 * GtkStatusIcon registers its icon without a GUID and with a per-process
 * counter id, so Windows 11 treats it as a new icon on every start and
 * keeps it in the hidden overflow area.  Here the icon is registered with
 * a fixed GUID (Windows remembers "always show" for it), re-added when
 * Explorer restarts, scaled to the system tray size, and new mail is shown
 * as a red letter.
 * ------------------------------------------------------------------------ */
#include <windows.h>
#include <shellapi.h>
#include <gdk/gdkwin32.h>
#include "compose.h"
#include "logwindow.h"
#include "hooks.h"

#define W32TRAY_MSG	(WM_APP + 0x51)

/* {6F2C3A1E-9B4D-4C7A-8E21-5D3F7A901B44} */
static const GUID w32tray_guid =
	{ 0x6f2c3a1e, 0x9b4d, 0x4c7a, { 0x8e, 0x21, 0x5d, 0x3f, 0x7a, 0x90, 0x1b, 0x44 } };

typedef struct _W32Tray {
	HWND hwnd;
	HICON hicon;
	gboolean use_guid;
	gboolean added;
	gunichar2 tip[128];
} W32Tray;

static W32Tray *w32tray = NULL;
static UINT w32tray_taskbar_created = 0;
static HICON w32tray_hicons[4];
static gulong w32tray_err_hook_id;
static void w32tray_state_free(void);
static gboolean w32tray_err_hook(gpointer source, gpointer data);
static void w32tray_show_menu(HWND hwnd);
static gboolean w32tray_window_was_active(void);
static void w32tray_hook_active(void);
static void app_exit_cb(MainWindow *mainwin, guint action, GtkWidget *widget);

static void w32tray_error_ack(void);

static gboolean w32tray_activate_idle(gpointer data)
{
	MainWindow *mainwin = mainwindow_get_mainwindow();
	GdkWindow *gw;

	w32tray_error_ack();
	if (!mainwin)
		return G_SOURCE_REMOVE;
	gw = gtk_widget_get_window(mainwin->window);

	/* like the taskbar button: in front -> minimize, else bring back */
	if (gtk_widget_get_visible(mainwin->window) && gw &&
	    !(gdk_window_get_state(gw) & GDK_WINDOW_STATE_ICONIFIED) &&
	    w32tray_window_was_active()) {
		gtk_window_iconify(GTK_WINDOW(mainwin->window));
		return G_SOURCE_REMOVE;
	}
	if (gw && (gdk_window_get_state(gw) & GDK_WINDOW_STATE_ICONIFIED))
		gtk_window_deiconify(GTK_WINDOW(mainwin->window));
	main_window_popup(mainwin);
	return G_SOURCE_REMOVE;
}

/* menu at the mouse position (popup_at_pointer needs a GDK event, which
 * a tray click does not have) */
static void w32tray_menu_pos(GtkMenu *menu, gint *x, gint *y,
			     gboolean *push_in, gpointer data)
{
	POINT pt;
	gint scale = gtk_widget_get_scale_factor(GTK_WIDGET(menu));

	GetCursorPos(&pt);
	if (scale < 1)
		scale = 1;
	*x = pt.x / scale;
	*y = pt.y / scale;
	*push_in = TRUE;
}

static gboolean w32tray_popup_idle(gpointer data)
{
	notification_trayicon_on_popup_menu(NULL, 3, GDK_CURRENT_TIME, NULL);
	return G_SOURCE_REMOVE;
}

static void w32tray_fill(NOTIFYICONDATAW *nid, UINT flags)
{
	memset(nid, 0, sizeof(*nid));
	nid->cbSize = sizeof(*nid);
	nid->hWnd = w32tray->hwnd;
	nid->uFlags = flags;
	if (w32tray->use_guid) {
		nid->uFlags |= NIF_GUID;
		nid->guidItem = w32tray_guid;
	} else {
		nid->uID = 1;
	}
}

static void w32tray_add(void)
{
	NOTIFYICONDATAW nid;

	w32tray_fill(&nid, NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP);
	nid.uCallbackMessage = W32TRAY_MSG;
	nid.hIcon = w32tray->hicon;
	memcpy(nid.szTip, w32tray->tip, sizeof(nid.szTip) < sizeof(w32tray->tip) ?
	       sizeof(nid.szTip) : sizeof(w32tray->tip));

	w32tray->added = Shell_NotifyIconW(NIM_ADD, &nid);
	if (!w32tray->added && w32tray->use_guid) {
		/* stale registration (e.g. after a crash): remove and retry */
		NOTIFYICONDATAW del;
		w32tray_fill(&del, 0);
		Shell_NotifyIconW(NIM_DELETE, &del);
		w32tray->added = Shell_NotifyIconW(NIM_ADD, &nid);
	}
	if (!w32tray->added && w32tray->use_guid) {
		/* the GUID is bound to the exe path; if it was registered from
		 * another location, fall back to a plain id */
		debug_print("Notification plugin: tray GUID rejected, using id\n");
		w32tray->use_guid = FALSE;
		w32tray_fill(&nid, NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP);
		nid.uCallbackMessage = W32TRAY_MSG;
		nid.hIcon = w32tray->hicon;
		memcpy(nid.szTip, w32tray->tip, sizeof(nid.szTip));
		w32tray->added = Shell_NotifyIconW(NIM_ADD, &nid);
	}
	debug_print("Notification plugin: tray icon add: %s (guid %d, err %lu)\n",
		    w32tray->added ? "ok" : "FAILED", w32tray->use_guid, GetLastError());
	if (w32tray->added) {
		nid.uVersion = NOTIFYICON_VERSION_4;
		Shell_NotifyIconW(NIM_SETVERSION, &nid);
	}
}

static LRESULT CALLBACK w32tray_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	if (msg == W32TRAY_MSG) {
		switch (LOWORD(lp)) {
		case NIN_SELECT:
		case NIN_KEYSELECT:
			g_idle_add(w32tray_activate_idle, NULL);
			return 0;
		case WM_CONTEXTMENU:
			w32tray_show_menu(hwnd);
			return 0;
		}
		return 0;
	}
	if (w32tray_taskbar_created && msg == w32tray_taskbar_created) {
		/* Explorer restarted: register again */
		if (w32tray)
			w32tray_add();
		return 0;
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

/* 32-bit ARGB icon from a pixbuf (GTK3 no longer exports a helper) */
static HICON w32tray_pixbuf_to_hicon(GdkPixbuf *pixbuf)
{
	GdkPixbuf *rgba = gdk_pixbuf_get_has_alpha(pixbuf) ? g_object_ref(pixbuf)
				: gdk_pixbuf_add_alpha(pixbuf, FALSE, 0, 0, 0);
	gint w = gdk_pixbuf_get_width(rgba), h = gdk_pixbuf_get_height(rgba);
	gint rs = gdk_pixbuf_get_rowstride(rgba);
	const guchar *src = gdk_pixbuf_get_pixels(rgba);
	BITMAPV5HEADER bi;
	ICONINFO ii;
	HDC hdc;
	HBITMAP color, mask;
	guchar *bits = NULL;
	HICON icon = NULL;
	gint x, y;

	memset(&bi, 0, sizeof(bi));
	bi.bV5Size = sizeof(bi);
	bi.bV5Width = w;
	bi.bV5Height = -h;		/* top-down */
	bi.bV5Planes = 1;
	bi.bV5BitCount = 32;
	bi.bV5Compression = BI_BITFIELDS;
	bi.bV5RedMask = 0x00ff0000;
	bi.bV5GreenMask = 0x0000ff00;
	bi.bV5BlueMask = 0x000000ff;
	bi.bV5AlphaMask = 0xff000000;

	hdc = GetDC(NULL);
	color = CreateDIBSection(hdc, (BITMAPINFO *)&bi, DIB_RGB_COLORS,
				 (void **)&bits, NULL, 0);
	ReleaseDC(NULL, hdc);
	if (!color || !bits) {
		g_object_unref(rgba);
		return NULL;
	}
	for (y = 0; y < h; y++) {
		const guchar *p = src + y * rs;
		guchar *q = bits + y * w * 4;
		for (x = 0; x < w; x++, p += 4, q += 4) {
			q[0] = p[2]; q[1] = p[1]; q[2] = p[0]; q[3] = p[3];
		}
	}
	mask = CreateBitmap(w, h, 1, 1, NULL);
	memset(&ii, 0, sizeof(ii));
	ii.fIcon = TRUE;
	ii.hbmColor = color;
	ii.hbmMask = mask;
	icon = CreateIconIndirect(&ii);
	DeleteObject(color);
	DeleteObject(mask);
	g_object_unref(rgba);
	return icon;
}

/* scale to the tray size and convert */
static HICON w32tray_hicon_from_pixbuf(GdkPixbuf *pixbuf)
{
	gint size = GetSystemMetrics(SM_CXSMICON);
	GdkPixbuf *scaled;
	HICON icon;

	if (size <= 0)
		size = 16;
	if (gdk_pixbuf_get_width(pixbuf) != size)
		scaled = gdk_pixbuf_scale_simple(pixbuf, size, size, GDK_INTERP_BILINEAR);
	else
		scaled = g_object_ref(pixbuf);
	icon = w32tray_pixbuf_to_hicon(scaled);
	g_object_unref(scaled);
	return icon;
}

/* retrieval problems: same icons, only the envelope light red */
static const char *tray_nomail_err_xpm[] = {
"16 16 7 1",
" 	c None",
".	c #8A2A2A",
"+	c #E07070",
"@	c #F0A0A0",
"#	c #F8C8C8",
"$	c #FFE0E0",
"%	c #B04848",
"                ",
"                ",
"                ",
"    ........    ",
"   .+@######.   ",
"  .++@@@@@@@+.  ",
" .++@@@@@@@@@+. ",
"....@@@@@@@@....",
".$@+.@@@@@@.++%.",
".$@+.@@@@@@.++%.",
".$@+.@@@@@@.++%.",
".$@++......+++%.",
".$@+++++++++++%.",
".$@+++++++++++%.",
" .@+++++++++++. ",
"  ............  "};

static const char *tray_unreadmail_err_xpm[] = {
"16 16 10 1",
" 	c None",
".	c #000000",
"+	c #FFFFFF",
"@	c #808080",
"#	c #FF0000",
"$	c #8A2A2A",
"%	c #F0A0A0",
"&	c #E07070",
"*	c #B04848",
"=	c #FFE0E0",
"                ",
"                ",
" .............. ",
" .++++++++++++. ",
" .+@@@@++++##+. ",
" .+++++++++##+. ",
" .++++++++++++. ",
"$$$$++@@@@++$$$$",
"$=%&$++++++$&&*$",
"$=%&$+++@@+$&&*$",
"$=%&$++++++$&&*$",
"$=%&&$$$$$$&&&*$",
"$=%&&&&&&&&&&&*$",
"$=%&&&&&&&&&&&*$",
" $%&&&&&&&&&&&$ ",
"  $$$$$$$$$$$$  "};

static gboolean w32tray_create(GdkPixbuf *pixbuf)
{
	static gboolean class_registered = FALSE;
	HINSTANCE hinst = GetModuleHandleW(NULL);

	if (!class_registered) {
		WNDCLASSW wc;
		memset(&wc, 0, sizeof(wc));
		wc.lpfnWndProc = w32tray_wndproc;
		wc.hInstance = hinst;
		wc.lpszClassName = L"ClawsMailTrayWindow";
		if (!RegisterClassW(&wc)) {
			debug_print("Notification plugin: RegisterClassW failed (%lu)\n", GetLastError());
			return FALSE;
		}
		class_registered = TRUE;
		w32tray_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
	}

	w32tray = g_new0(W32Tray, 1);
	/* a hidden top-level window (not message-only) also receives the
	 * broadcast TaskbarCreated message */
	w32tray->hwnd = CreateWindowExW(0, L"ClawsMailTrayWindow", L"Claws Mail tray",
					0, 0, 0, 0, 0, NULL, NULL, hinst, NULL);
	if (!w32tray->hwnd) {
		debug_print("Notification plugin: tray window failed (%lu)\n", GetLastError());
		g_free(w32tray);
		w32tray = NULL;
		return FALSE;
	}
	w32tray->use_guid = TRUE;
	w32tray->hicon = w32tray_hicon_from_pixbuf(pixbuf);
	if (!w32tray_err_hook_id)
		w32tray_err_hook_id = hooks_register_hook(INC_ERRORS_HOOKLIST,
							  w32tray_err_hook, NULL);
	wcscpy((wchar_t *)w32tray->tip, L"Claws Mail");
	w32tray_add();
	return TRUE;
}

static void w32tray_destroy(void)
{
	NOTIFYICONDATAW nid;

	if (!w32tray)
		return;
	if (w32tray->added) {
		w32tray_fill(&nid, 0);
		Shell_NotifyIconW(NIM_DELETE, &nid);
	}
	if (w32tray->hicon && w32tray->hicon != w32tray_hicons[0] &&
	    w32tray->hicon != w32tray_hicons[1] &&
	    w32tray->hicon != w32tray_hicons[2] &&
	    w32tray->hicon != w32tray_hicons[3])
		DestroyIcon(w32tray->hicon);
	DestroyWindow(w32tray->hwnd);
	w32tray_state_free();
	g_free(w32tray);
	w32tray = NULL;
}

static void w32tray_set_tooltip(const gchar *text)
{
	NOTIFYICONDATAW nid;
	gunichar2 *w;
	glong len = 0;

	if (!w32tray)
		return;
	w = g_utf8_to_utf16(text, -1, NULL, &len, NULL);
	memset(w32tray->tip, 0, sizeof(w32tray->tip));
	if (w) {
		memcpy(w32tray->tip, w, MIN(len, 127) * sizeof(gunichar2));
		g_free(w);
	}
	if (!w32tray->added)
		return;
	w32tray_fill(&nid, NIF_TIP | NIF_SHOWTIP);
	memcpy(nid.szTip, w32tray->tip, sizeof(nid.szTip));
	Shell_NotifyIconW(NIM_MODIFY, &nid);
}
/* --- icon state: closed envelope (nothing unread) / open envelope with
 * letter (unread or new); after retrieval problems the envelope is light
 * red until an error-free run.  New mail: blink 3 s.  Problems: blink
 * until seen (problem window closed, click on the icon, menu). --- */
#define W32TRAY_ICON(unread, err) (((unread) ? 1 : 0) | ((err) ? 2 : 0))
static HICON w32tray_hicons[4] = { NULL, NULL, NULL, NULL };
static GdkPixbuf *w32tray_winicons[4] = { NULL, NULL, NULL, NULL };
static gboolean w32tray_unread = FALSE;
static gboolean w32tray_error = FALSE;		/* envelope red */
static gboolean w32tray_error_alarm = FALSE;	/* blinking, not yet seen */
static gint w32tray_last_new = -1;
static guint w32tray_blink_tag = 0;
static gint w32tray_blink_phase = 0;
static gint64 w32tray_blink_until = 0;
static gulong w32tray_err_hook_id = 0;
static gchar *w32tray_tip_base = NULL;
static gint w32tray_shown = -1;

static void w32tray_set_tooltip(const gchar *text);

static void w32tray_load_icons(void)
{
	GdkPixbuf *pb[4];
	gint i;

	if (w32tray_hicons[0])
		return;
	pb[0] = g_object_ref(notification_pixbuf_get(NOTIFICATION_TRAYICON_NOMAIL));
	pb[1] = g_object_ref(notification_pixbuf_get(NOTIFICATION_TRAYICON_UNREADMAIL));
	pb[2] = gdk_pixbuf_new_from_xpm_data(tray_nomail_err_xpm);
	pb[3] = gdk_pixbuf_new_from_xpm_data(tray_unreadmail_err_xpm);
	for (i = 0; i < 4; i++) {
		if (!pb[i])
			pb[i] = g_object_ref(pb[i & 1]);
		w32tray_hicons[i] = w32tray_hicon_from_pixbuf(pb[i]);
		w32tray_winicons[i] = gdk_pixbuf_scale_simple(pb[i], 32, 32,
							      GDK_INTERP_BILINEAR);
		g_object_unref(pb[i]);
	}
}

static void w32tray_show(gint which)
{
	NOTIFYICONDATAW nid;
	MainWindow *mainwin;

	if (!w32tray || which == w32tray_shown)
		return;
	w32tray_load_icons();
	w32tray_shown = which;

	w32tray_fill(&nid, NIF_ICON);
	nid.hIcon = w32tray_hicons[which];
	if (!w32tray->added || !Shell_NotifyIconW(NIM_MODIFY, &nid)) {
		w32tray->hicon = w32tray_hicons[which];
		w32tray_add();
	}
	/* same icon in the taskbar */
	mainwin = mainwindow_get_mainwindow();
	if (mainwin && mainwin->window)
		gtk_window_set_icon(GTK_WINDOW(mainwin->window),
				    w32tray_winicons[which]);
}

static void w32tray_show_steady(void)
{
	w32tray_show(W32TRAY_ICON(w32tray_unread, w32tray_error));
}

static gboolean w32tray_blink_cb(gpointer data)
{
	gboolean newmail = g_get_monotonic_time() <= w32tray_blink_until;

	if (!newmail && !w32tray_error_alarm) {
		w32tray_blink_tag = 0;
		w32tray_show_steady();
		return G_SOURCE_REMOVE;
	}
	w32tray_blink_phase ^= 1;
	if (newmail)	/* letter in and out */
		w32tray_show(W32TRAY_ICON(w32tray_blink_phase, w32tray_error));
	else		/* envelope red and normal */
		w32tray_show(W32TRAY_ICON(w32tray_unread, w32tray_blink_phase));
	return G_SOURCE_CONTINUE;
}

static void w32tray_start_blink(gint64 duration_us)
{
	gint64 until = g_get_monotonic_time() + duration_us;

	if (duration_us > 0 && until > w32tray_blink_until)
		w32tray_blink_until = until;
	if (!w32tray_blink_tag)
		w32tray_blink_tag = g_timeout_add(500, w32tray_blink_cb, NULL);
}

static void w32tray_update_tooltip(void)
{
	gchar *tip;

	if (w32tray_error)
		tip = g_strdup_printf("%s\n%s", w32tray_tip_base ? w32tray_tip_base : "Claws Mail",
				      _("Problems while retrieving mail - see log"));
	else
		tip = g_strdup(w32tray_tip_base ? w32tray_tip_base : "Claws Mail");
	w32tray_set_tooltip(tip);
	g_free(tip);
}

static void w32tray_update_state(gint new_msgs, gint unread_msgs)
{
	w32tray_hook_active();
	w32tray_unread = (new_msgs > 0 || unread_msgs > 0);
	if (w32tray_last_new >= 0 && new_msgs > w32tray_last_new)
		w32tray_start_blink(3 * G_USEC_PER_SEC);	/* new mail */
	w32tray_last_new = new_msgs;
	if (!w32tray_blink_tag)
		w32tray_show_steady();
}

static gchar *w32tray_err_text = NULL;

/* the problems were seen (report / log shown, icon clicked): back to the
 * normal icon; the problem lines stay in the tray menu */
static void w32tray_error_ack(void)
{
	if (!w32tray_error_alarm && !w32tray_error)
		return;
	w32tray_error_alarm = FALSE;
	w32tray_error = FALSE;
	w32tray_update_tooltip();
	if (!w32tray_blink_tag)
		w32tray_show_steady();
}

static gboolean w32tray_err_hook(gpointer source, gpointer data)
{
	IncErrorsHookData *hd = (IncErrorsHookData *)source;
	gboolean had_errors = hd ? hd->had_errors : FALSE;

	if (hd && hd->acknowledged) {
		w32tray_error_ack();
		return FALSE;
	}
	g_free(w32tray_err_text);
	w32tray_err_text = (hd && hd->text) ? g_strdup(hd->text) : NULL;
	w32tray_error = had_errors;
	w32tray_error_alarm = had_errors;
	if (had_errors)
		w32tray_start_blink(0);	/* until seen / fixed */
	else if (!w32tray_blink_tag)
		w32tray_show_steady();
	w32tray_update_tooltip();
	return FALSE;
}


/* --- main window activity (to decide minimize vs. restore on click; the
 * click itself already moved the focus to the taskbar) --- */
static gint64 w32tray_inactive_since = 0;
static gboolean w32tray_active_hooked = FALSE;

static void w32tray_active_changed(GObject *obj, GParamSpec *pspec, gpointer data)
{
	if (gtk_window_is_active(GTK_WINDOW(obj)))
		w32tray_inactive_since = 0;
	else
		w32tray_inactive_since = g_get_monotonic_time();
}

static void w32tray_log_shown(GtkWidget *widget, gpointer data)
{
	w32tray_error_ack();
}

static void w32tray_hook_active(void)
{
	MainWindow *mainwin = mainwindow_get_mainwindow();

	if (w32tray_active_hooked || !mainwin || !mainwin->window)
		return;
	g_signal_connect(mainwin->window, "notify::is-active",
			 G_CALLBACK(w32tray_active_changed), NULL);
	/* log opened from anywhere (main menu too) = problems seen */
	if (mainwin->logwin && mainwin->logwin->window)
		g_signal_connect(mainwin->logwin->window, "show",
				 G_CALLBACK(w32tray_log_shown), NULL);
	w32tray_active_hooked = TRUE;
}

static gboolean w32tray_window_was_active(void)
{
	MainWindow *mainwin = mainwindow_get_mainwindow();

	if (!mainwin)
		return FALSE;
	if (gtk_window_is_active(GTK_WINDOW(mainwin->window)))
		return TRUE;
	return w32tray_inactive_since != 0 &&
	       g_get_monotonic_time() - w32tray_inactive_since < 700 * 1000;
}

/* --- native context menu (a GTK menu needs a pointer grab, which from a
 * tray click without GDK event got stuck and blocked all input) --- */
enum {
	W32M_GETMAIL = 1, W32M_COMPOSE, W32M_OFFLINE, W32M_LOG,
	W32M_SHOW, W32M_EXIT, W32M_ERRLINE, W32M_ERRWIN
};

static void w32tray_menu_add(HMENU m, UINT flags, UINT id, const gchar *utf8)
{
	gunichar2 *w = g_utf8_to_utf16(utf8, -1, NULL, NULL, NULL);
	AppendMenuW(m, flags, id, (LPCWSTR)w);
	g_free(w);
}

static gboolean w32tray_menu_cmd_idle(gpointer data)
{
	MainWindow *mainwin = mainwindow_get_mainwindow();
	gint cmd = GPOINTER_TO_INT(data);

	if (!mainwin)
		return G_SOURCE_REMOVE;
	switch (cmd) {
	case W32M_GETMAIL:
		inc_all_account_mail_cb(mainwin, 0, NULL);
		break;
	case W32M_COMPOSE:
		compose_mail_cb(mainwin, 0, NULL);
		break;
	case W32M_OFFLINE:
		main_window_toggle_work_offline(mainwin,
			!prefs_common_get_prefs()->work_offline, TRUE);
		break;
	case W32M_LOG:
		w32tray_error_ack();
		if (mainwin->logwin)
			log_window_show(mainwin->logwin);
		break;
	case W32M_ERRLINE:
	case W32M_ERRWIN:
		w32tray_error_ack();
		inc_show_last_errors();
		break;
	case W32M_SHOW:
		w32tray_error_ack();
		main_window_popup(mainwin);
		break;
	case W32M_EXIT:
		/* allowed while mail is being retrieved: exit cancels it */
		app_exit_cb(mainwin, 0, NULL);
		break;
	}
	return G_SOURCE_REMOVE;
}

static void w32tray_show_menu(HWND hwnd)
{
	HMENU m = CreatePopupMenu();
	POINT pt;
	UINT cmd;

	if (!m)
		return;
	if (w32tray_err_text && *w32tray_err_text) {
		gchar **lines = g_strsplit(w32tray_err_text, "\n", -1);
		gint i, n = 0;

		w32tray_menu_add(m, MF_STRING | MF_GRAYED, 0,
				 _("Last retrieval problems:"));
		for (i = 0; lines[i] && n < 12; i++) {
			gchar *line;
			if (!*lines[i])
				continue;
			line = g_utf8_strlen(lines[i], -1) > 90 ?
				g_strdup_printf("%.*s...", (int)(g_utf8_offset_to_pointer(lines[i], 87) - lines[i]), lines[i]) :
				g_strdup(lines[i]);
			w32tray_menu_add(m, MF_STRING, W32M_ERRLINE, line);
			g_free(line);
			n++;
		}
		g_strfreev(lines);
		w32tray_menu_add(m, MF_STRING, W32M_ERRWIN,
				 _("Show problem report..."));
		AppendMenuW(m, MF_SEPARATOR, 0, NULL);
	}
	w32tray_menu_add(m, MF_STRING, W32M_GETMAIL, _("Get mail"));
	w32tray_menu_add(m, MF_STRING, W32M_COMPOSE, _("New message"));
	w32tray_menu_add(m, MF_STRING | (prefs_common_get_prefs()->work_offline ? MF_CHECKED : 0),
			 W32M_OFFLINE, _("Work offline"));
	w32tray_menu_add(m, MF_STRING, W32M_LOG, _("Show log"));
	AppendMenuW(m, MF_SEPARATOR, 0, NULL);
	w32tray_menu_add(m, MF_STRING, W32M_SHOW, _("Show Claws Mail"));
	w32tray_menu_add(m, MF_STRING, W32M_EXIT, _("Exit"));
	SetMenuDefaultItem(m, W32M_SHOW, FALSE);

	GetCursorPos(&pt);
	SetForegroundWindow(hwnd);	/* required, or the menu won't close */
	cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
			     pt.x, pt.y, 0, hwnd, NULL);
	PostMessageW(hwnd, WM_NULL, 0, 0);
	DestroyMenu(m);
	if (cmd)
		g_idle_add(w32tray_menu_cmd_idle, GINT_TO_POINTER(cmd));
}

static void w32tray_state_free(void)
{
	gint i;

	if (w32tray_blink_tag) {
		g_source_remove(w32tray_blink_tag);
		w32tray_blink_tag = 0;
	}
	if (w32tray_err_hook_id) {
		hooks_unregister_hook(INC_ERRORS_HOOKLIST, w32tray_err_hook_id);
		w32tray_err_hook_id = 0;
	}
	for (i = 0; i < 4; i++) {
		if (w32tray_hicons[i])
			DestroyIcon(w32tray_hicons[i]);
		w32tray_hicons[i] = NULL;
		if (w32tray_winicons[i])
			g_object_unref(w32tray_winicons[i]);
		w32tray_winicons[i] = NULL;
	}
	w32tray_shown = -1;
	w32tray_last_new = -1;
}
#endif /* G_OS_WIN32 */


static gboolean updating_menu = FALSE;
static GtkWidget *traymenu_popup;
static GtkWidget *focused_widget = NULL;

static GtkActionEntry trayicon_popup_menu_entries[] = {
	{"SysTrayiconPopup", NULL, "SysTrayiconPopup", NULL, NULL, NULL },
	{"SysTrayiconPopup/GetMail", NULL, N_("Get Mail"), NULL, NULL, G_CALLBACK(trayicon_get_all_cb) },
	{"SysTrayiconPopup/GetMailAcc", NULL, N_("Get Mail from account"), NULL, NULL, NULL },
	{"SysTrayiconPopup/---", NULL, "---", NULL, NULL, NULL },
	{"SysTrayiconPopup/Email", NULL, N_("Email"), NULL, NULL, G_CALLBACK(trayicon_compose_cb) },
	{"SysTrayiconPopup/EmailAcc", NULL, N_("Email from account"), NULL, NULL, NULL },
	{"SysTrayiconPopup/OpenAB", NULL, N_("Open Addressbook"), NULL, NULL, G_CALLBACK(trayicon_addressbook_cb) },
	{"SysTrayiconPopup/Exit", NULL, N_("Exit Claws Mail"), NULL, NULL, G_CALLBACK(trayicon_exit_cb) },
};

static GtkToggleActionEntry trayicon_popup_toggle_menu_entries[] =
{
	{"SysTrayiconPopup/ToggleOffline", NULL, N_("Work Offline"), NULL, NULL, G_CALLBACK(trayicon_toggle_offline_cb), FALSE },
#ifdef HAVE_LIBNOTIFY
	{"SysTrayiconPopup/ShowBubbles", NULL, N_("Show Trayicon Notifications"), NULL, NULL, G_CALLBACK(trayicon_toggle_notify_cb), FALSE },
#endif
};


void notification_trayicon_msg(MsgInfo *msginfo)
{
#ifndef HAVE_LIBNOTIFY
  return;

#else
  FolderType ftype;
  NotificationFolderType nftype;
  gchar *uistr;

  nftype = F_TYPE_MAIL;

  if(!msginfo || !notify_config.trayicon_enabled ||
     !notify_config.trayicon_popup_enabled ||
     !MSG_IS_NEW(msginfo->flags))
    return;

  if(notify_config.trayicon_folder_specific) {
    guint id;
    GSList *list;
    gchar *identifier;
    gboolean found = FALSE;

    if(!(msginfo->folder))
      return;

    identifier = folder_item_get_identifier(msginfo->folder);

    id =
      notification_register_folder_specific_list
      (TRAYICON_SPECIFIC_FOLDER_ID_STR);
    list = notification_foldercheck_get_list(id);
    for(; (list != NULL) && !found; list = g_slist_next(list)) {
      gchar *list_identifier;
      FolderItem *list_item = (FolderItem*) list->data;

      list_identifier = folder_item_get_identifier(list_item);
      if(!g_strcmp0(list_identifier, identifier))
	found = TRUE;

      g_free(list_identifier);
    }
    g_free(identifier);

    if(!found)
      return;
  } /* folder specific */

  ftype = msginfo->folder->folder->klass->type;

  G_LOCK(trayicon_popup);
  /* Check out which type to notify about */
  switch(ftype) {
  case F_MH:
  case F_MBOX:
  case F_MAILDIR:
  case F_IMAP:
    nftype = F_TYPE_MAIL;
    break;
  case F_NEWS:
    nftype = F_TYPE_NEWS;
    break;
  case F_UNKNOWN:
    if((uistr = msginfo->folder->folder->klass->uistr) == NULL) {
      G_UNLOCK(trayicon_popup);
      return;
    }
    else if(!strcmp(uistr, "vCalendar"))
      nftype = F_TYPE_CALENDAR;
    else if(!strcmp(uistr, "RSSyl"))
      nftype = F_TYPE_RSS;
    else {
      debug_print("Notification Plugin: Unknown folder type %d\n",ftype);
      G_UNLOCK(trayicon_popup);
      return;
    }
    break;
  default:
    debug_print("Notification Plugin: Unknown folder type %d\n",ftype);
    G_UNLOCK(trayicon_popup);
    return;
  }


  notification_trayicon_popup_add_msg(msginfo, nftype);

  G_UNLOCK(trayicon_popup);

#endif /* HAVE_LIBNOTIFY */
}

void notification_trayicon_destroy(void)
{
#ifdef G_OS_WIN32
  w32tray_destroy();
#else
  if(trayicon) {
    gtk_status_icon_set_visible(trayicon, FALSE);
    g_object_unref(trayicon);
    trayicon = NULL;
  }
#endif
}

void notification_update_trayicon()
{
  gchar *buf;
  static GdkPixbuf *old_icon = NULL;
  GdkPixbuf *new_icon;
  gint offset;
  NotificationMsgCount count;
  GSList *list;

  if(!notify_config.trayicon_enabled) {
    debug_print("Notification plugin: trayicon disabled\n");
    return;
  }

  if(notify_config.trayicon_folder_specific) {
    guint id;
    id =
      notification_register_folder_specific_list
      (TRAYICON_SPECIFIC_FOLDER_ID_STR);
    list = notification_foldercheck_get_list(id);
  }
  else
    list = NULL;

  notification_core_get_msg_count(list, &count);

#ifdef G_OS_WIN32
  if(!w32tray) {
#else
  if(!trayicon) {
#endif

#ifdef NOTIFICATION_HOTKEYS
    notification_hotkeys_update_bindings();
#endif

    old_icon = notification_trayicon_create();
#ifdef G_OS_WIN32
    if(!w32tray) {
#else
    if(!trayicon) {
#endif
      debug_print("Notification plugin: Could not create trayicon\n");
      return;
    }
  }

  /* Tooltip */
  buf = g_strdup_printf(_("New %d, Unread: %d, Total: %d"),
			count.new_msgs, count.unread_msgs,
			count.total_msgs);
#ifdef G_OS_WIN32
  g_free(w32tray_tip_base);
  w32tray_tip_base = buf;		/* keeps ownership */
  w32tray_update_tooltip();
  w32tray_update_state(count.new_msgs, count.unread_msgs);
  return;
#else
  gtk_status_icon_set_tooltip_text(trayicon, buf);
#endif

  g_free(buf);

  /* Pixmap */
  (prefs_common_get_prefs()->work_offline) ? (offset = 1) : (offset = 0);

  if((count.new_msgs > 0) && (count.unreadmarked_msgs > 0))
    new_icon =
      notification_pixbuf_get(NOTIFICATION_TRAYICON_NEWMARKEDMAIL+offset);
  else if(count.new_msgs > 0)
    new_icon =
      notification_pixbuf_get(NOTIFICATION_TRAYICON_NEWMAIL+offset);
  else if(count.unreadmarked_msgs > 0)
    new_icon =
      notification_pixbuf_get(NOTIFICATION_TRAYICON_UNREADMARKEDMAIL+offset);
  else if(count.unread_msgs > 0)
    new_icon =
      notification_pixbuf_get(NOTIFICATION_TRAYICON_UNREADMAIL+offset);
  else
    new_icon =
      notification_pixbuf_get(NOTIFICATION_TRAYICON_NOMAIL+offset);

  if(new_icon != old_icon) {
#ifdef G_OS_WIN32
    /* new mail: red letter */
    (void)new_icon;
#else
    gtk_status_icon_set_from_pixbuf(trayicon, new_icon);
#endif
    old_icon = new_icon;
  }
}

gboolean notification_trayicon_main_window_close(gpointer source, gpointer data)
{
  if(!notify_config.trayicon_enabled)
    return FALSE;

  if(source) {
    gboolean *close_allowed = (gboolean*)source;

    if(notify_config.trayicon_close_to_tray) {
      MainWindow *mainwin = mainwindow_get_mainwindow();

      *close_allowed = FALSE;
      if(mainwin && gtk_widget_get_visible(GTK_WIDGET(mainwin->window))) {
	focused_widget = gtk_window_get_focus(GTK_WINDOW(mainwin->window));
	main_window_hide(mainwin);
      }
    }
  }
  return FALSE;
}

gboolean notification_trayicon_main_window_got_iconified(gpointer source,
							 gpointer data)
{
  MainWindow *mainwin = mainwindow_get_mainwindow();

  if(!notify_config.trayicon_enabled)
    return FALSE;

  if(notify_config.trayicon_hide_when_iconified &&
     mainwin && gtk_widget_get_visible(GTK_WIDGET(mainwin->window))
     && !gtk_window_get_skip_taskbar_hint(GTK_WINDOW(mainwin->window))) {
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(mainwin->window), TRUE);
  }
  return FALSE;
}

static void notification_trayicon_account_list_reset(const gchar *menuname,
													gpointer callback,
													gboolean receive)
{
    GList *cur_ac;
	GtkWidget *menu, *submenu;
    GtkWidget *menuitem;
    PrefsAccount *ac_prefs;

    GList *account_list = account_get_list();

	menu = gtk_ui_manager_get_widget(gtkut_ui_manager(), menuname);
	gtk_widget_show(menu);

	gtk_menu_item_set_submenu(GTK_MENU_ITEM(menu), NULL);
	submenu = gtk_menu_new();

	for(cur_ac = account_list; cur_ac != NULL; cur_ac = cur_ac->next) {
		ac_prefs = (PrefsAccount *)cur_ac->data;

		/* accounts list for receiving: skip SMTP-only accounts */
		if (receive && ac_prefs->protocol == A_NONE)
			continue;

		menuitem = gtk_menu_item_new_with_label
						(ac_prefs->account_name ? ac_prefs->account_name
						: _("Untitled"));
		gtk_widget_show(menuitem);
		gtk_menu_shell_append(GTK_MENU_SHELL(submenu), menuitem);
		g_signal_connect(G_OBJECT(menuitem), "activate",
				G_CALLBACK(callback),
				ac_prefs);
	}
	gtk_widget_show(submenu);
	gtk_menu_item_set_submenu(GTK_MENU_ITEM(menu), submenu);
}

gboolean notification_trayicon_account_list_changed(gpointer source,
						    gpointer data)
{
	if (notify_config.trayicon_enabled) {
	  	notification_trayicon_account_list_reset("/Menus/SysTrayiconPopup/GetMailAcc",
												(gpointer)trayicon_get_from_account_cb, TRUE);
		notification_trayicon_account_list_reset("/Menus/SysTrayiconPopup/EmailAcc",
												(gpointer)trayicon_compose_acc_cb, FALSE);
	}
	return FALSE;
}

static GdkPixbuf* notification_trayicon_create(void)
{
  GdkPixbuf *trayicon_nomail;
	GtkActionGroup *action_group;

  trayicon_nomail = notification_pixbuf_get(NOTIFICATION_TRAYICON_NOMAIL);

  notification_trayicon_destroy();

#ifdef G_OS_WIN32
  if (!w32tray_create(trayicon_nomail))
    return NULL;
#else
  trayicon = gtk_status_icon_new_from_pixbuf(trayicon_nomail);

  g_signal_connect(G_OBJECT(trayicon), "activate",
		   G_CALLBACK(notification_trayicon_on_activate), NULL);
  g_signal_connect(G_OBJECT(trayicon), "popup-menu",
		   G_CALLBACK(notification_trayicon_on_popup_menu), NULL);
  g_signal_connect(G_OBJECT(trayicon), "size-changed",
		   G_CALLBACK(notification_trayicon_on_size_changed), NULL);
#endif

  /* Popup-Menu */
	action_group = cm_menu_create_action_group("SysTrayiconPopup", trayicon_popup_menu_entries,
																						 G_N_ELEMENTS(trayicon_popup_menu_entries), NULL);
	gtk_action_group_add_toggle_actions(action_group, trayicon_popup_toggle_menu_entries,
																			G_N_ELEMENTS(trayicon_popup_toggle_menu_entries), NULL);

	MENUITEM_ADDUI("/Menus", "SysTrayiconPopup", "SysTrayiconPopup", GTK_UI_MANAGER_MENU)
	MENUITEM_ADDUI("/Menus/SysTrayiconPopup", "GetMail", "SysTrayiconPopup/GetMail", GTK_UI_MANAGER_MENUITEM)
	MENUITEM_ADDUI("/Menus/SysTrayiconPopup", "GetMailAcc", "SysTrayiconPopup/GetMailAcc", GTK_UI_MANAGER_MENU)
	MENUITEM_ADDUI("/Menus/SysTrayiconPopup", "Separator1", "SysTrayiconPopup/---", GTK_UI_MANAGER_SEPARATOR)
	MENUITEM_ADDUI("/Menus/SysTrayiconPopup", "Email", "SysTrayiconPopup/Email", GTK_UI_MANAGER_MENUITEM)
	MENUITEM_ADDUI("/Menus/SysTrayiconPopup", "EmailAcc", "SysTrayiconPopup/EmailAcc", GTK_UI_MANAGER_MENU)
	MENUITEM_ADDUI("/Menus/SysTrayiconPopup", "Separator2", "SysTrayiconPopup/---", GTK_UI_MANAGER_SEPARATOR)
	MENUITEM_ADDUI("/Menus/SysTrayiconPopup", "OpenAB", "SysTrayiconPopup/OpenAB", GTK_UI_MANAGER_MENUITEM)
	MENUITEM_ADDUI("/Menus/SysTrayiconPopup", "Separator3", "SysTrayiconPopup/---", GTK_UI_MANAGER_SEPARATOR)
	MENUITEM_ADDUI("/Menus/SysTrayiconPopup", "ToggleOffline", "SysTrayiconPopup/ToggleOffline", GTK_UI_MANAGER_MENUITEM)
#ifdef HAVE_LIBNOTIFY
	MENUITEM_ADDUI("/Menus/SysTrayiconPopup", "ShowBubbles", "SysTrayiconPopup/ShowBubbles", GTK_UI_MANAGER_MENUITEM)
#endif
	MENUITEM_ADDUI("/Menus/SysTrayiconPopup", "Separator4", "SysTrayiconPopup/---", GTK_UI_MANAGER_SEPARATOR)
	MENUITEM_ADDUI("/Menus/SysTrayiconPopup", "Exit", "SysTrayiconPopup/Exit", GTK_UI_MANAGER_MENUITEM)

	traymenu_popup = gtk_menu_item_get_submenu(GTK_MENU_ITEM(
				gtk_ui_manager_get_widget(gtkut_ui_manager(), "/Menus/SysTrayiconPopup")));


  return trayicon_nomail;
}

void notification_trayicon_on_activate(GtkStatusIcon *status_icon, gpointer user_data)
{
  MainWindow *mainwin = mainwindow_get_mainwindow();

  if(mainwin && gtk_widget_get_visible(GTK_WIDGET(mainwin->window)) == TRUE)
    focused_widget = gtk_window_get_focus(GTK_WINDOW(mainwin->window));

  notification_toggle_hide_show_window();

  if(mainwin && gtk_widget_get_visible(GTK_WIDGET(mainwin->window)) == TRUE)
    gtk_window_set_focus(GTK_WINDOW(mainwin->window), focused_widget);
}

static void notification_trayicon_on_popup_menu(GtkStatusIcon *status_icon,
						guint button, guint activate_time,
						gpointer user_data)
{
  MainWindow *mainwin = mainwindow_get_mainwindow();

  if(!mainwin)
    return;

  /* tell callbacks to skip any event */
  updating_menu = TRUE;
  /* initialize checkitems according to current states */
	cm_toggle_menu_set_active("SysTrayiconPopup/ToggleOffline", prefs_common_get_prefs()->work_offline);
#ifdef HAVE_LIBNOTIFY
	cm_toggle_menu_set_active("SysTrayiconPopup/ShowBubbles", notify_config.trayicon_popup_enabled);
#endif
	cm_menu_set_sensitive("SysTrayiconPopup/GetMail", mainwin->lock_count == 0);
	cm_menu_set_sensitive("SysTrayiconPopup/GetMailAcc", mainwin->lock_count == 0);
	cm_menu_set_sensitive("SysTrayiconPopup/Exit", mainwin->lock_count == 0);

  updating_menu = FALSE;

#ifdef G_OS_WIN32
G_GNUC_BEGIN_IGNORE_DEPRECATIONS
  gtk_menu_popup(GTK_MENU(traymenu_popup), NULL, NULL, w32tray_menu_pos,
                 NULL, 3, gtk_get_current_event_time());
G_GNUC_END_IGNORE_DEPRECATIONS
#else
  gtk_menu_popup_at_pointer(GTK_MENU(traymenu_popup), NULL);
#endif
}

static gboolean notification_trayicon_on_size_changed(GtkStatusIcon *icon,
						      gint size,
						      gpointer user_data)
{
  notification_update_msg_counts(NULL);
  return FALSE;
}

/* popup menu callbacks */
static void trayicon_get_all_cb(GtkAction *action, gpointer data)
{
  MainWindow *mainwin = mainwindow_get_mainwindow();
  inc_all_account_mail_cb(mainwin, 0, NULL);
}

static void trayicon_get_from_account_cb(GtkAction *action, gpointer data)
{
  MainWindow *mainwin = mainwindow_get_mainwindow();
  PrefsAccount *account = (PrefsAccount *)data;
  inc_account_mail(mainwin, account);
}

static void trayicon_compose_cb(GtkAction *action, gpointer data)
{
  MainWindow *mainwin = mainwindow_get_mainwindow();
  compose_mail_cb(mainwin, 0, NULL);
}

static void trayicon_compose_acc_cb(GtkMenuItem *menuitem, gpointer data)
{
  compose_new((PrefsAccount *)data, NULL, NULL);
}

static void trayicon_addressbook_cb(GtkAction *action, gpointer data)
{
#ifndef USE_ALT_ADDRBOOK
    addressbook_open(NULL);
#else
    GError* error = NULL;

    addressbook_dbus_open(FALSE, &error);
    if (error) {
	g_warning("%s", error->message);
	g_error_free(error);
    }
#endif
}

static void trayicon_toggle_offline_cb(GtkAction *action, gpointer data)
{
  /* toggle offline mode if menu checkitem has been clicked */
  if(!updating_menu) {
    MainWindow *mainwin = mainwindow_get_mainwindow();
    main_window_toggle_work_offline(mainwin, !prefs_common_get_prefs()->work_offline, TRUE);
  }
}

#ifdef HAVE_LIBNOTIFY
static void trayicon_toggle_notify_cb(GtkAction *action, gpointer data)
{
  if(!updating_menu) {
    notify_config.trayicon_popup_enabled = !notify_config.trayicon_popup_enabled;
  }
}
#endif

static void app_exit_cb(MainWindow *mainwin, guint action, GtkWidget *widget)
{
  if(prefs_common_get_prefs()->confirm_on_exit) {
    if(alertpanel(_("Exit"), _("Exit Claws Mail?"),
		  NULL, _("_Cancel"), NULL, _("_OK"),
		  NULL, NULL, ALERTFOCUS_FIRST) != G_ALERTALTERNATE) {
      return;
    }
    manage_window_focus_in(mainwin->window, NULL, NULL);
  }

  if (prefs_common_get_prefs()->clean_on_exit) {
    if (!main_window_empty_trash(mainwin, prefs_common_get_prefs()->ask_on_clean, TRUE))
      return;
  }

  app_will_exit(NULL, mainwin);
}

static void trayicon_exit_cb(GtkAction *action, gpointer data)
{
  MainWindow *mainwin = mainwindow_get_mainwindow();

  if(mainwin->lock_count == 0) {
    app_exit_cb(mainwin, 0, NULL);
  }
}

#ifdef HAVE_LIBNOTIFY
static gboolean notification_trayicon_popup_add_msg(MsgInfo *msginfo,
						    NotificationFolderType nftype)
{
  gchar *summary;
  gchar *utf8_str;
  gboolean retval;
  GdkPixbuf *pixbuf;

  g_return_val_if_fail(msginfo, FALSE);

  if(!popup.notification)
    return notification_trayicon_popup_create(msginfo,nftype);

  /* Count messages */
  notification_trayicon_popup_count_msgs(nftype);

  if(popup.msg_path) {
    g_free(popup.msg_path);
    popup.msg_path = NULL;
  }

  summary  = notification_trayicon_popup_assemble_summary();
  utf8_str = notification_trayicon_popup_assemble_body(msginfo);

  /* make sure we show a logo on many msg arrival */
  pixbuf = notification_pixbuf_get(NOTIFICATION_CM_LOGO_64x64);
  if(pixbuf)
    notify_notification_set_icon_from_pixbuf(popup.notification, pixbuf);

  retval = notify_notification_update(popup.notification, summary,
				      utf8_str, NULL);
  g_free(summary);
  g_free(utf8_str);
  if(!retval) {
    debug_print("Notification Plugin: Failed to update notification.\n");
    return FALSE;
  }
  /* Show the popup */
  notify_notification_set_hint_string(popup.notification, "desktop-entry", "claws-mail");
  if(!notify_notification_show(popup.notification, &(popup.error))) {
    debug_print("Notification Plugin: Failed to send updated notification: "
		"%s\n",	popup.error->message);
    g_clear_error(&(popup.error));
    return FALSE;
  }

  debug_print("Notification Plugin: Popup successfully modified "
	      "with libnotify.\n");

  return TRUE;
}

static gboolean notification_trayicon_popup_create(MsgInfo *msginfo,
						   NotificationFolderType nftype)
{
  gchar *summary = NULL;
  gchar *utf8_str = NULL;
  GdkPixbuf *pixbuf;
  GList *caps = NULL;
  gboolean support_actions = FALSE;

  /* init libnotify if necessary */
  if(!notify_is_initted()) {
    if(!notify_init("claws-mail")) {
      debug_print("Notification Plugin: Failed to initialize libnotify. "
		  "No popups will be shown.\n");
      return FALSE;
    }
  }

  /* Count messages */
  notification_trayicon_popup_count_msgs(nftype);

  summary  = notification_trayicon_popup_assemble_summary();
  utf8_str = notification_trayicon_popup_assemble_body(msginfo);

#if NOTIFY_CHECK_VERSION(0, 7, 0)
  popup.notification = notify_notification_new(summary, utf8_str, NULL);
#else
  popup.notification = notify_notification_new(summary, utf8_str, NULL, NULL);
  notify_notification_attach_to_status_icon(popup.notification, trayicon);
#endif

  g_free(summary);
  g_free(utf8_str);

  caps = notify_get_server_caps();
    if(caps != NULL) {
      GList *c;
      for(c = caps; c != NULL; c = c->next) {
	if(strcmp((char*)c->data, "actions") == 0 ) {
	  support_actions = TRUE;
	  break;
        }
      }

    g_list_foreach(caps, (GFunc)g_free, NULL);
    g_list_free(caps);
  }

  /* Default action */
  if (support_actions)
    notify_notification_add_action(popup.notification,
				   "default", _("Present main window"),
				   (NotifyActionCallback)
				   notification_trayicon_popup_default_action_cb,
				   GINT_TO_POINTER(nftype),
				   notification_trayicon_popup_free_func);

  if(popup.notification == NULL) {
    debug_print("Notification Plugin: Failed to create a new notification.\n");
    return FALSE;
  }

  /* Icon */
  pixbuf = NULL;
#ifndef USE_ALT_ADDRBOOK
  if(msginfo && msginfo->from) {
    gchar *icon_path;
    icon_path = addrindex_get_picture_file(msginfo->from);
    if(is_file_exist(icon_path)) {
      GError *error = NULL;
      gint w, h;

      gdk_pixbuf_get_file_info(icon_path, &w, &h);
      if((w > 64) || (h > 64))
	pixbuf = gdk_pixbuf_new_from_file_at_scale(icon_path,
						   64, 64, TRUE, &error);
      else
	pixbuf = gdk_pixbuf_new_from_file(icon_path, &error);

      if(!pixbuf) {
	debug_print("Could not load picture file: %s\n",
		    error ? error->message : "no details");
	g_error_free(error);
      }
    }
    else
      debug_print("Picture path does not exist: %s\n",icon_path);
    g_free(icon_path);
  }
#endif
  if(!pixbuf)
    pixbuf = g_object_ref(notification_pixbuf_get(NOTIFICATION_CM_LOGO_64x64));

  if(pixbuf) {
    notify_notification_set_icon_from_pixbuf(popup.notification, pixbuf);
    g_object_unref(pixbuf);
  }
  else /* This is not fatal */
    debug_print("Notification plugin: Icon could not be loaded.\n");

  /* timeout */
  notify_notification_set_timeout(popup.notification, notify_config.trayicon_popup_timeout);

  /* Category */
  notify_notification_set_category(popup.notification, "email.arrived");

  /* get notified on bubble close */
  g_signal_connect(G_OBJECT(popup.notification), "closed", G_CALLBACK(popup_timeout_fun), NULL);

  /* Show the popup */
  notify_notification_set_hint_string(popup.notification, "desktop-entry", "claws-mail");
  if(!notify_notification_show(popup.notification, &(popup.error))) {
    debug_print("Notification Plugin: Failed to send notification: %s\n",
		popup.error->message);
    g_clear_error(&(popup.error));
    g_object_unref(G_OBJECT(popup.notification));
    popup.notification = NULL;
    return FALSE;
  }

  /* Store path to message */
  if(nftype == F_TYPE_MAIL) {
    if(msginfo && msginfo->folder) {
      gchar *ident;
      ident = folder_item_get_identifier(msginfo->folder);
      popup.msg_path = g_strdup_printf("%s%s%u", ident,G_DIR_SEPARATOR_S,
				       msginfo->msgnum);
      g_free(ident);
    }
    else
      popup.msg_path = NULL;
  }

  debug_print("Notification Plugin: Popup created with libnotify.\n");

  return TRUE;
}

static void popup_timeout_fun(NotifyNotification *nn, gpointer data)
{
  G_LOCK(trayicon_popup);

  g_object_unref(G_OBJECT(popup.notification));

  popup.notification = NULL;
  g_clear_error(&(popup.error));

  popup.count = 0;
  popup.num_mail = 0;
  popup.num_news = 0;
  popup.num_calendar = 0;
  popup.num_rss = 0;

  if(popup.msg_path) {
    g_free(popup.msg_path);
    popup.msg_path = NULL;
  }

  G_UNLOCK(trayicon_popup);
}

static void notification_trayicon_popup_free_func(gpointer data)
{
  if(popup.msg_path) {
    g_free(popup.msg_path);
    popup.msg_path = NULL;
  }

  debug_print("Freed notification data\n");
}

static void notification_trayicon_popup_default_action_cb(NotifyNotification
							  *notification,
							  const char *action,
							  void *user_data)
{
  if(strcmp("default", action))
    return;

  MainWindow *mainwin;
  mainwin = mainwindow_get_mainwindow();
  if(mainwin) {
    NotificationFolderType nftype;

    /* Let mainwindow pop up */
    notification_show_mainwindow(mainwin);
    /* If there is only one new mail message, jump to this message */
    nftype = (NotificationFolderType)GPOINTER_TO_INT(user_data);
    if((popup.count == 1) && (nftype == F_TYPE_MAIL)) {
      gchar *select_str;
      G_LOCK(trayicon_popup);
      select_str = g_strdup(popup.msg_path);
      G_UNLOCK(trayicon_popup);
      debug_print("Notification plugin: Select message %s\n", select_str);
      mainwindow_jump_to(select_str, FALSE);
      g_free(select_str);
    }
  }
}

static void notification_trayicon_popup_count_msgs(NotificationFolderType nftype)
{
  switch(nftype) {
  case F_TYPE_MAIL:
    popup.num_mail++;
    break;
  case F_TYPE_NEWS:
    popup.num_news++;
    break;
  case F_TYPE_CALENDAR:
    popup.num_calendar++;
    break;
  case F_TYPE_RSS:
    popup.num_rss++;
    break;
  default:
    debug_print("Notification plugin: Unknown folder type\n");
    return;
  }
  popup.count++;
}

/* The returned value has to be freed by the caller */
static gchar* notification_trayicon_popup_assemble_summary(void)
{
  gchar *summary = NULL;

  if(popup.count == 1) {
    if(popup.num_mail)
      summary = g_strdup(_("New mail message"));
    else if(popup.num_news)
      summary = g_strdup(_("New news post"));
    else if(popup.num_calendar)
      summary = g_strdup(_("New calendar message"));
    else
      summary = g_strdup(_("New article in RSS feed"));
  } /* One new message */
  else {
    summary = g_strdup(_("New messages arrived"));
  } /* Many new messages */

  return summary;
}

/* The returned value has to be freed by the caller */
static gchar* notification_trayicon_popup_assemble_body(MsgInfo *msginfo)
{
  gchar *utf8_str;

  if(popup.count == 1) {
    if(popup.num_mail || popup.num_news) {
      gchar *from;
      gchar *subj;
      gchar *text;
	  gchar *foldname = NULL;

      from = notification_libnotify_sanitize_str(msginfo->from ?
						 msginfo->from :
						 _("(No From)"));
      subj = notification_libnotify_sanitize_str(msginfo->subject ?
						 msginfo->subject :
						 _("(No Subject)"));
  	if (notify_config.trayicon_display_folder_name) {
        foldname = notification_libnotify_sanitize_str(msginfo->folder->path);
        text = g_strconcat(from,"\n\n", subj, "\n\n", foldname, NULL);
	}
    else
        text = g_strconcat(from, "\n\n",subj, NULL);


      /* Make sure text is valid UTF8 */
      utf8_str = notification_validate_utf8_str(text);

      g_free(text);
      g_free(from);
      g_free(subj);
	  if(foldname) g_free(foldname);
    }
    else if(popup.num_calendar) {
      utf8_str = g_strdup(_("A new calendar message arrived"));
    }
    else {
      utf8_str = g_strdup(_("A new article in a RSS feed arrived"));
    }
  } /* One message */

  else {
    gchar *msg;
    gchar *tmp;
    gboolean str_empty = TRUE;

    utf8_str = g_strdup("");

    if(popup.num_mail) {
      msg = g_strdup_printf(ngettext("%d new mail message arrived",
		      		     "%d new mail messages arrived",
		            popup.num_mail),
			    popup.num_mail);
      tmp = g_strdup_printf("%s%s%s",utf8_str,"",msg);
      g_free(msg);
      g_free(utf8_str);
      utf8_str = tmp;
      str_empty = FALSE;
    }
    if(popup.num_news) {
      msg = g_strdup_printf(ngettext("%d new news post arrived",
		      		     "%d new news posts arrived",
		            popup.num_news),
			    popup.num_news);
      tmp = g_strdup_printf("%s%s%s",utf8_str,str_empty?"":"\n",msg);
      g_free(msg);
      g_free(utf8_str);
      utf8_str = tmp;
      str_empty = FALSE;
    }
    if(popup.num_calendar) {
      msg = g_strdup_printf(ngettext("%d new calendar message arrived",
		      		     "%d new calendar messages arrived",
		            popup.num_calendar),
			    popup.num_calendar);
      tmp = g_strdup_printf("%s%s%s",utf8_str,str_empty?"":"\n",msg);
      g_free(msg);
      g_free(utf8_str);
      utf8_str = tmp;
      str_empty = FALSE;
    }
    if(popup.num_rss) {
      msg = g_strdup_printf(ngettext("%d new article in RSS feeds arrived",
		      		     "%d new articles in RSS feeds arrived",
		            popup.num_rss),
			    popup.num_rss);
      tmp = g_strdup_printf("%s%s%s",utf8_str,str_empty?"":"\n",msg);
      g_free(msg);
      g_free(utf8_str);
      utf8_str = tmp;
      str_empty = FALSE;
    }
  } /* Many messages */

  return utf8_str;
}

#endif /* HAVE_LIBNOTIFY */

gboolean notification_trayicon_is_available(void)
{
	gboolean is_available;
	is_available = FALSE;

#ifdef G_OS_WIN32
	if(w32tray && w32tray->added)
		is_available = TRUE;
#else
	if(trayicon) {
		if(gtk_status_icon_is_embedded(trayicon) &&
			 gtk_status_icon_get_visible(trayicon))
			is_available = TRUE;
	}
#endif

	return is_available;
}

#endif /* NOTIFICATION_TRAYICON */
