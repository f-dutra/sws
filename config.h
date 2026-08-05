static int iconsize = 72;
static int padding = 12;
static int gappx = 12;
static char fontname[] = "monospace";
static double fontsize = 12.00;
static int radius = 27;
static int itemradius = 15;

#define GRAY		"#999999"
#define WHITE		"#e0e0e0"

static char bgnorm[]		    = "#222222"; /* norm means unfocused window */
static char bgvis[]	     	    = "#2a2a2a"; /* sel means focused window */
static char bgsel[]	     	    = "#3a3a3a"; /* sel means focused window */

static char fgnorm[]    		    = GRAY;
static char fgsel[]     		    = WHITE;

static char bordernorm[]		    = "#555555";
static char bordersel[]		    = "#6a6a6a";

static char *colors[SchemeLast][3] = {
	[SchemeNorm]	   = { fgnorm, bgnorm, bordernorm },
	[SchemeVis]	   = { fgsel, bgvis, bordersel  },
	[SchemeSel]	   = { fgsel, bgsel, bordersel  },
};

static KeySym keysnext[]   = { XK_Tab, XK_Right, XK_l, XK_j, XK_w, XK_d };
static KeySym keysprev[]   = { XK_Left, XK_h, XK_k, XK_s, XK_a };
static KeySym keysselect[] = { XK_Return, XK_space };
static KeySym keyscancel[] = { XK_Escape, XK_q };

