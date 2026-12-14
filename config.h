/* CornWM config - edit and recompile (suckless style, zero runtime config cost) */

#define GAP           6      /* px between windows and screen edge */
#define BORDER        2      /* px border */
#define TILE_RATIO    0.55f  /* master width in tiling layout */
#define SCROLL_RATIO  0.60f  /* column width in scrolling layout (fraction of screen) */
#define REPEAT_RATE   25
#define REPEAT_DELAY  600

static const float COL_IDLE[4]  = { 0.20f, 0.20f, 0.22f, 1.0f };
static const float COL_FOCUS[4] = { 0.96f, 0.76f, 0.16f, 1.0f };  /* corn yellow */

static struct xkb_rule_names xkb_rules = {
	/* .layout = "us", .options = "ctrl:nocaps", */
	0
};

#define MOD    WLR_MODIFIER_LOGO
#define SHIFT  WLR_MODIFIER_SHIFT

static const Key keys[] = {
	/* mod            key                 action        arg */
	{ MOD,          XKB_KEY_Return,     spawn,        { .s = "foot" } },
	{ MOD,          XKB_KEY_d,          spawn,        { .s = "wmenu-run" } },
	{ MOD,          XKB_KEY_q,          killclient,   {0} },
	{ MOD | SHIFT,  XKB_KEY_q,          quit,         {0} },

	{ MOD,          XKB_KEY_space,      togglelayout, {0} },          /* tile <-> scroll */
	{ MOD,          XKB_KEY_t,          setlayout,    { .i = LAYOUT_TILE } },
	{ MOD,          XKB_KEY_s,          setlayout,    { .i = LAYOUT_SCROLL } },

	/* focus: j/k in tiling, h/l (or arrows) walk columns in scrolling - all share the same list */
	{ MOD,          XKB_KEY_j,          focusstack,   { .i = +1 } },
	{ MOD,          XKB_KEY_k,          focusstack,   { .i = -1 } },
	{ MOD,          XKB_KEY_Right,      focusstack,   { .i = +1 } },
	{ MOD,          XKB_KEY_Left,       focusstack,   { .i = -1 } },

	{ MOD | SHIFT,  XKB_KEY_j,          movestack,    { .i = +1 } },
	{ MOD | SHIFT,  XKB_KEY_k,          movestack,    { .i = -1 } },
	{ MOD | SHIFT,  XKB_KEY_Return,     zoom,         {0} },          /* promote to master/first */

	{ MOD,          XKB_KEY_h,          setratio,     { .f = -0.05f } },  /* narrower */
	{ MOD,          XKB_KEY_l,          setratio,     { .f = +0.05f } },  /* wider */
};
