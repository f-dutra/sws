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

/* macros */
#define INTERSECT(x,y,w,h,r)  (MAX(0, MIN((x)+(w),(r).x_org+(r).width)  - MAX((x),(r).x_org)) \
                             && MAX(0, MIN((y)+(h),(r).y_org+(r).height) - MAX((y),(r).y_org)))

enum { SchemeNorm, SchemeSel, SchemeVis, SchemeLast };
enum { NetActiveWindow, NetClientList, NetClientListStacking,
	  NetCurrentDesktop, NetWMDesktop, NetWMName, NetWMIcon,
	  NetWMState, NetLast };

typedef struct {
	int mon;
	int ws;
	char name[256];
	Window win;
	Icon *icon;
} Client;

static unsigned long *getprop(Window w, Atom prop, Atom type, unsigned long *nitems);
static long getdesktop(Window w);
static int gettextprop(Window w, Atom atom, char *text, unsigned int size);
static void run(void);
static void setclientname(Client *c);
static void setclienticon(Client *c);
static void setup(void);
static void setupclients(void);
static void setupwindow(void);

static Display *dpy;
static int screen, sw, sh;
static Window root;
static Window swswin;
static Surf *srf;
static Fnt *fnt;

static Client *clients;
static int nclients;
static int sel;

static long currentdesktop;

static int winx, winy, winw, winh;
static int itemw, itemh;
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

	/*XMapRaised(dpy, c->win);
	XSetInputFocus(dpy, c->win, RevertToPointerRoot, CurrentTime);*/
	XFlush(dpy);
}

void
cleanup(void)
{
	XUngrabKey(dpy, AnyKey, AnyModifier, root);
	drw_surf_destroy(srf);
	free(clients);
	clients = NULL;
	XDestroyWindow(dpy, swswin);
}

void
draw(void)
{
	int i, tx, x = gappx;
	Drw *drw = drw_create(srf);
	char name[256];

	drw_set_scheme(drw, scheme[SchemeNorm]);
	drw_set_font(drw, fnt);
	drw_rect(drw, 0, 0, winw, winh, radius, 1, 0);
	drw_rect(drw, 0, 0, winw, winh, radius, 0, 1);
	for (i = 0; i < nclients; i++) {
		if (i == sel) {
			drw_set_scheme(drw, scheme[SchemeSel]);
			drw_rect(drw, x, gappx, itemw, itemh, itemradius, 1, 0);
		}
		strcpy(name, clients[i].name);
		drw_text_clamp(drw, name, iconsize, sizeof(name));

		if(clients[i].icon)
			drw_icon(drw, clients[i].icon, x + padding, gappx + padding, iconsize, iconsize);
		tx = (int)round(x + (itemw - drw_text_getwidth(drw->fnt, name)) / 2);
		drw_text(drw, name, tx, itemh + gappx - padding);
		x += itemw + gappx;
		if (i == sel)
			drw_set_scheme(drw, scheme[SchemeNorm]);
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
run(void)
{
	XEvent ev;
	KeySym ks;

	grabkeyboard();
	draw();
	while (running && !XNextEvent(dpy, &ev)) {
		switch (ev.type) {
		case Expose:
			if (ev.xexpose.count == 0)
				draw();
			break;
		case KeyPress:
			ks = XLookupKeysym(&ev.xkey, 0);

			if (keymatches(ks, keysnext, LENGTH(keysnext))) {
				sel = sel < nclients - 1 ? sel + 1 : 0;
				draw();
			} else if (keymatches(ks, keysprev, LENGTH(keysprev))) {
				sel = sel > 0 ? sel - 1 : nclients - 1;
				draw();
			} else if (keymatches(ks, keysselect, LENGTH(keysselect))) {
				//activateclient(&clients[selected]);
				activate();
				running = 0;
			} else if (keymatches(ks, keyscancel, LENGTH(keyscancel))) {
				running = 0;
			}
			break;
		}
	}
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
	itemw = iconsize + padding * 2;
	itemh = iconsize + padding * 2 + fnt->h + 2;

	setupclients();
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
setupwindow(void)
{
	XSetWindowAttributes wa;
	XClassHint ch = { "sws", "sws" };

	winw = gappx + (itemw + gappx) * nclients ;
	winh = itemh + gappx * 2;
	winx = (DisplayWidth(dpy, screen) - winw) / 2;
	winy = (DisplayHeight(dpy, screen) - winh) / 2;

	wa.override_redirect = True;
	wa.background_pixel = 0x00000000;
	wa.border_pixel = 0;
	wa.colormap = cmap;
	wa.backing_store = WhenMapped; /* cache the titlebar pixels */
	wa.event_mask = ExposureMask | ButtonPressMask;

	swswin = XCreateWindow(dpy, root, winx, winy,
				        (unsigned)winw, (unsigned)winh, 0, depth,
					   InputOutput, visual, CWOverrideRedirect|
					   CWBackPixel|CWBorderPixel|CWEventMask|CWColormap|CWBackingStore, &wa);
	XSetClassHint(dpy, swswin, &ch);
	srf = drw_surf_create(dpy, swswin, visual, winw, winh);

	XMapRaised(dpy, swswin);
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

