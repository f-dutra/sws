#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <math.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xrandr.h>
#include <X11/Xft/Xft.h>
#include <X11/Xresource.h>

#include "drw.h"
#include "util.h"

enum { SchemeNorm, SchemeSel, SchemeLast };
enum { NetActiveWindow, NetClientList, NetClientListStacking,
	  NetCurrentDesktop, NetWMDesktop, NetWMName, NetWMIcon,
	  NetWMState, NetLast };

typedef struct {
	int mon;
	int x;
	char name[256];
	Window win;
	Icon *icon;
} Client;

static void activate(void);
static void buttonpress(XEvent *e);
static void drawbackground(void);
static void drawforeground(void);
static unsigned long *getprop(Window w, Atom prop, Atom type, unsigned long *nitems);
static long getdesktop(Window w);
static int  gettextprop(Window w, Atom atom, char *text, unsigned int size);
static int  keymatches(KeySym ks, KeySym *list, size_t n);
static void keypress(XEvent *e);
static void run(void);
static void setclientname(Client *c);
static void setclienticon(Client *c);
static void setup(void);
static void setupmonitor(void);
static void setupclients(void);
static void setupwindow(void);
static int  xytoindex(int x, int y);

static Display *dpy;
static int screen, sw, sh;
static Window root;
static Window swswin;
static Surf *bgsrf, *fgsrf;
static Fnt *fnt;

static Client *clients;
static int nclients;
static int sel;
static long currentdesktop;

static int winx, winy, winw, winh;
static int itemw, itemh;
static int mx = 0, my = 0, mw, mh;

static int showall;
static int running = 1;
static Colormap cmap;
static int depth;
static Visual *visual;

static double scheme[SchemeLast][3][4];

Atom netatom[NetLast];
Atom wmstate, utf8string;

#include "config.h"

void
activate(void)
{
	XEvent ev;
	long targetdesktop = getdesktop(clients[sel].win);

	if (targetdesktop != -1 && targetdesktop != currentdesktop) {
		ev.xclient.type = ClientMessage;
		ev.xclient.window = root;
		ev.xclient.message_type = netatom[NetCurrentDesktop];
		ev.xclient.format = 32;
		ev.xclient.data.l[0] = targetdesktop;
		ev.xclient.data.l[1] = CurrentTime;
		XSendEvent(dpy, root, False,
				SubstructureNotifyMask | SubstructureRedirectMask, &ev);
	}

	ev.xclient.type = ClientMessage;
	ev.xclient.window = clients[sel].win;
	ev.xclient.message_type = netatom[NetActiveWindow];
	ev.xclient.format = 32;
	ev.xclient.data.l[0] = 2;
	ev.xclient.data.l[1] = CurrentTime;
	XSendEvent(dpy, root, False,
			SubstructureNotifyMask | SubstructureRedirectMask, &ev);

	XFlush(dpy);
}

void
buttonpress(XEvent *e)
{
	int idx;
	XButtonPressedEvent *ev = &e->xbutton;

	if (ev->window != swswin) {
		running = 0;
		return;
	}

	if (ev->button == Button1){
		if((idx = xytoindex(ev->x, ev->y)) < 0)
			return;
		sel = idx;
		activate();
		running = 0;
	}
}

void
cleanup(void)
{
	XUngrabKey(dpy, AnyKey, AnyModifier, root);
	drw_surf_destroy(bgsrf);
	drw_surf_destroy(fgsrf);
	free(clients);
	clients = NULL;
	XDestroyWindow(dpy, swswin);
}

void
drawbackground(void)
{
	int x = gappx + (itemw + gappx) * sel;
	Drw *drw = drw_create(bgsrf);

	drw_set_scheme(drw, scheme[SchemeNorm]);
	drw_rect(drw, 0, 0, winw, winh, radius, 1, 0);
	drw_rect(drw, 0, 0, winw, winh, radius, 0, 1);

	drw_set_scheme(drw, scheme[SchemeSel]);
	drw_rect(drw, x, gappx, itemw, itemh, itemradius, 1, 0);

	cairo_set_source_surface(drw->cr, fgsrf, 0, 0);
	cairo_paint(drw->cr);

	drw_destroy(drw);
}

void
drawforeground(void)
{
	int i, x = gappx;
	Drw *drw;
	char name[256];
	int tx;

	/* foreground is drawn only once, then its contents are copied onto bgsrf */
	drw = drw_create(fgsrf);
	drw_set_font(drw, fnt);
	drw_set_scheme(drw, scheme[SchemeNorm]);

	for (i = 0; i < nclients; i++) {
		strcpy(name, clients[i].name);
		drw_text_clamp(drw, name, iconsize, sizeof(name));

		if (clients[i].icon)
			drw_icon(drw, clients[i].icon, x + padding, gappx + padding, iconsize, iconsize);

		tx = (int)round(x + (itemw - drw_text_getwidth(drw->fnt, name)) / 2);
		drw_text(drw, name, tx, itemh + gappx - padding);

		clients[i].x = x;
		x += itemw + gappx;
	}
	drw_destroy(drw);
}

unsigned long *
getprop(Window w, Atom prop, Atom type, unsigned long *nitems)
{
	int format;
	unsigned long dl;
	unsigned char *p = NULL;
	Atom da = None;

	if (XGetWindowProperty(dpy, w, prop, 0L, 0x7fffffff, False, type,
		&da, &format, nitems, &dl, &p) == Success && p) {
		if (!p || nitems == 0 || format != 32) {
			XFree(p);
			return NULL;
		}
	}
	return (unsigned long *)p;
}

long
getdesktop(Window w)
{
	long d = w == root ? 0 : -1; /* -1 = unknow/sticky */
	unsigned long n = 0;
	unsigned long *desktop;

	if((desktop = getprop(w, netatom[w == root ? NetCurrentDesktop : NetWMDesktop], XA_CARDINAL, &n)) && n > 0)
		d = (long)desktop[0];
	XFree(desktop);
	return d;
}

int
gettextprop(Window w, Atom atom, char *text, unsigned int size)
{
	char **list = NULL;
	int n;
	XTextProperty name;

	if (!text || size == 0)
		return 0;
	text[0] = '\0';
	if (!XGetTextProperty(dpy, w, &name, atom) || !name.nitems)
		return 0;
	if (name.encoding == XA_STRING || name.encoding == utf8string) {
		strncpy(text, (char *)name.value, size - 1);
	} else if (XmbTextPropertyToTextList(dpy, &name, &list, &n) >= Success && n > 0 && *list) {
		strncpy(text, *list, size - 1);
		XFreeStringList(list);
	}
	text[size - 1] = '\0';
	utf8truncate(text); /* guard against cut character bytes */
	XFree(name.value);
	return 1;
}

void
grabkeyboard(void)
{
	struct timespec ts = { .tv_sec = 0, .tv_nsec = 1000000  };
	int i;

	/* try to grab keyboard, we may have to wait for another process to ungrab */
	for (i = 0; i < 1000; i++) {
		if (XGrabKeyboard(dpy, DefaultRootWindow(dpy), True, GrabModeAsync,
		                  GrabModeAsync, CurrentTime) == GrabSuccess)
			return;
		nanosleep(&ts, NULL);
	}
	die("sws: cannot grab keyboard");
}

void
grabpointer(void)
{
	struct timespec ts = { .tv_sec = 0, .tv_nsec = 1000000 };
	int i;

	for (i = 0; i < 1000; i++) {
		if (XGrabPointer(dpy, root, True, ButtonPressMask, GrabModeAsync,
					GrabModeAsync, None, None, CurrentTime) == GrabSuccess)
			return;
		nanosleep(&ts, NULL);
	}
	die("sws: cannot grab pointer");
}

void
hover(int x, int y)
{
	int idx;

	if((idx = xytoindex(x, y)) < 0 || idx == sel)
		return;
	sel = idx;
	drawbackground();
}

int
keymatches(KeySym ks, KeySym *list, size_t n)
{
	size_t i;
	for (i = 0; i < n; i++)
		if (list[i] == ks)
			return 1;
	return 0;
}

void
keypress(XEvent *e)
{
	KeySym ks = XLookupKeysym(&e->xkey, 0);

	if (keymatches(ks, keysnext, LENGTH(keysnext))) {
		sel = sel < nclients - 1 ? sel + 1 : 0;
		drawbackground();
	} else if (keymatches(ks, keysprev, LENGTH(keysprev))) {
		sel = sel > 0 ? sel - 1 : nclients - 1;
		drawbackground();
	} else if (keymatches(ks, keysselect, LENGTH(keysselect))) {
		activate();
		running = 0;
	} else if (keymatches(ks, keyscancel, LENGTH(keyscancel))) {
		running = 0;
	}
}

void
run(void)
{
	XEvent ev;

	grabkeyboard();
	grabpointer();
	drawforeground();
	drawbackground();
	while (running && !XNextEvent(dpy, &ev)) {
		switch (ev.type) {
		case ButtonPress:
			buttonpress(&ev);
			break;
		case EnterNotify:
			if (ev.xcrossing.window == swswin)
				hover(ev.xcrossing.x, ev.xcrossing.y);
			break;
		case Expose:
			if (ev.xexpose.count == 0)
				drawbackground();
			break;
		case KeyPress:
			keypress(&ev);
			break;
		case MotionNotify:
			if (ev.xmotion.window == swswin)
				hover(ev.xmotion.x, ev.xmotion.y);
			break;
		}
	}
	XUngrabPointer(dpy, CurrentTime);
	XUngrabKeyboard(dpy, CurrentTime);
}

void
setclientname(Client *c)
{
	if (!gettextprop(c->win, netatom[NetWMName], c->name, sizeof c->name))
		gettextprop(c->win, XA_WM_NAME, c->name, sizeof c->name);
	if (c->name[0] == '\0') /* hack to mark broken clients */
		strcpy(c->name, "broken");
}

void setclienticon(Client *c)
{
	unsigned long n = 0;
	unsigned long *icon = getprop(c->win, netatom[NetWMIcon], XA_CARDINAL, &n);

	if(icon)
		c->icon = drw_icon_create(icon, n, iconsize);
	XFree(icon);
}

void
setup(void)
{
	XVisualInfo vinfo;
	int i, j;

	screen = DefaultScreen(dpy);
	sw = DisplayWidth(dpy, screen);
	sh = DisplayHeight(dpy, screen);
	root = RootWindow(dpy, screen);

	utf8string = XInternAtom(dpy, "UTF8_STRING", False);
	wmstate = XInternAtom(dpy, "WM_STATE", False);

	netatom[NetActiveWindow] = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", False);
	netatom[NetClientList] = XInternAtom(dpy, "_NET_CLIENT_LIST", False);
	netatom[NetClientListStacking] = XInternAtom(dpy, "_NET_CLIENT_LIST_STACKING", False);
	netatom[NetWMDesktop] = XInternAtom(dpy, "_NET_WM_DESKTOP", False);
	netatom[NetCurrentDesktop] = XInternAtom(dpy, "_NET_CURRENT_DESKTOP", False);
	netatom[NetWMIcon] = XInternAtom(dpy, "_NET_WM_ICON", False);
	netatom[NetWMName] = XInternAtom(dpy, "_NET_WM_NAME", False);
	netatom[NetWMState] = XInternAtom(dpy, "_NET_WM_STATE", False);

	currentdesktop = getdesktop(root);

	if (XMatchVisualInfo(dpy, screen, 32, TrueColor, &vinfo)) {
		visual = vinfo.visual;
		depth  = vinfo.depth;
		cmap   = XCreateColormap(dpy, root, visual, AllocNone);
	} else {
		die("couldn't allocate visual");
	}

	for (i = 0; i < LENGTH(colors); i++)
		for (j = 0; j < LENGTH(colors[i]); j++)
			drw_color_create(colors[i][j], scheme[i][j]);

	fnt = drw_font_create(fontname, fontsize);

	setupclients();
	setupmonitor();
	setupwindow();
}

void
setupclients()
{
	unsigned long i, n = 0, count = 0;
	unsigned long *prop;
	long d;
	Window w, *windows;

	prop = getprop(root, netatom[NetClientListStacking], XA_WINDOW, &n);
	if(!prop)
		prop = getprop(root, netatom[NetClientList], XA_WINDOW, &n);
	if(!prop) {
		XFree(prop);
		die("sws: no clients found");
	}

	windows = ecalloc(1, sizeof(Window) * n);
	for (i = 0; i < n; i++) {
		w = (Window)prop[i];
		d = getdesktop(w);
		if(!showall && d != -1 && d != currentdesktop)
			continue;
		windows[count++] = w;
	}
	XFree(prop);
	if (count <= 0)
		die("sws: no valid clients found");

	clients = ecalloc(1, sizeof(Client) * count);
	nclients = count;

	for (i = 0; i < count; i++) {
		w = windows[i];
		clients[i].win = w;
		setclientname(&clients[i]);
		setclienticon(&clients[i]);
	}
	free(windows);
}

void
setupmonitor(){
	int x, y, di, i, n;
	unsigned int dui;
	XRRMonitorInfo *info;
	Window dummy;

	mw = DisplayWidth(dpy, screen);
	mh = DisplayHeight(dpy, screen);

	XQueryPointer(dpy, root, &dummy, &dummy, &x, &y, &di, &di, &dui);
	info = XRRGetMonitors(dpy, root, True, &n);

	if (!info) return;

	for (i = 0; i < n; i++) {
		if (x >= info[i].x && x < info[i].x + info[i].width &&
		    y >= info[i].y && y < info[i].y + info[i].height) {
			mx = info[i].x;
			my = info[i].y;
			mw = info[i].width;
			mh = info[i].height;
			break;
		}
	}
	XRRFreeMonitors(info);
}

void
setupwindow(void)
{
	int maxw = (int)mw * 0.9;
	XSetWindowAttributes wa;
	XClassHint ch = { "sws", "sws" };

	for (;;) {
		itemw = iconsize + padding * 2;
		winw = gappx + (itemw + gappx) * nclients;
		if (winw <= maxw)
			break;
		iconsize -= 4;
	}

	itemh = iconsize + padding * 2 + fnt->h + 2;
	winh = itemh + gappx * 2;
	winx = mx + (mw - winw) / 2;
	winy = my + (mh - winh) / 2;

	wa.override_redirect = True;
	wa.background_pixel = 0x00000000;
	wa.border_pixel = 0;
	wa.colormap = cmap;
	wa.backing_store = WhenMapped; /* cache the titlebar pixels */
	wa.event_mask = ExposureMask|ButtonPressMask|PointerMotionMask|EnterWindowMask;

	swswin = XCreateWindow(dpy, root, winx, winy,
				        (unsigned)winw, (unsigned)winh, 0, depth,
					   InputOutput, visual, CWOverrideRedirect|
					   CWBackPixel|CWBorderPixel|CWEventMask|CWColormap|CWBackingStore, &wa);
	XSetClassHint(dpy, swswin, &ch);
	bgsrf = drw_surf_create(dpy, swswin, visual, winw, winh);
	fgsrf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, winw, winh);

	XMapRaised(dpy, swswin);
}

int
xytoindex(int x, int y)
{
	int i;

	for (i = 0; i < nclients; i++)
		if (x > clients[i].x && x < clients[i].x + itemw && y > gappx && y < itemh + gappx)
			return i;
	return -1;
}

int main(int argc, char **argv)
{

	if (!(dpy = XOpenDisplay(NULL)))
     	die("sws: cannot open display");
	if (argc == 2 && !strcmp("-a", argv[1]))
		showall = 1;
	setup();
	run();
	cleanup();
	XCloseDisplay(dpy);
}

