/* CornWM - a tiny Wayland compositor with tiling + scrolling layouts.
 * Built on wlroots 0.18. Single output-layout, xdg-shell only. */
#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/session.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include <xkbcommon/xkbcommon.h>

typedef union { int i; float f; const char *s; } Arg;
typedef struct { uint32_t mod; xkb_keysym_t sym; void (*fn)(const Arg *); Arg arg; } Key;
enum { LAYOUT_TILE, LAYOUT_SCROLL };

typedef struct Client {
	struct wl_list link;
	struct wlr_xdg_toplevel *tl;
	struct wlr_scene_tree *tree, *surf;
	struct wlr_scene_rect *bd[4];
	struct wl_listener map, unmap, commit, destroy, fs, max;
	int mapped;
} Client;

typedef struct { struct wlr_output *wlr; struct wl_listener frame, state, destroy; } Output;
typedef struct { struct wlr_keyboard *wlr; struct wl_listener mods, key, destroy; } Keyboard;

/* ---- actions (referenced by config.h) ---- */
static void spawn(const Arg *a);
static void killclient(const Arg *a);
static void focusstack(const Arg *a);
static void movestack(const Arg *a);
static void zoom(const Arg *a);
static void togglelayout(const Arg *a);
static void setlayout(const Arg *a);
static void setratio(const Arg *a);
static void quit(const Arg *a);

#include "config.h"

/* ---- globals ---- */
static struct wl_display *display;
static struct wlr_backend *backend;
static struct wlr_session *session;
static struct wlr_renderer *renderer;
static struct wlr_allocator *allocator;
static struct wlr_scene *scene;
static struct wlr_scene_output_layout *scene_layout;
static struct wlr_output_layout *output_layout;
static struct wlr_xdg_shell *xdg_shell;
static struct wlr_cursor *cursor;
static struct wlr_xcursor_manager *xcursor_mgr;
static struct wlr_seat *seat;
static struct wl_list clients;
static Client *focused;
static int layout = LAYOUT_TILE;
static float ratio[2] = { TILE_RATIO, SCROLL_RATIO };

static struct wl_listener l_output, l_toplevel, l_popup, l_input, l_cmotion, l_cabs,
	l_cbutton, l_caxis, l_cframe, l_setcursor, l_setsel;

#define LISTEN(sig, l, fn) do { (l).notify = (fn); wl_signal_add((sig), &(l)); } while (0)

/* ---- layout ---- */
static void resize(Client *c, int x, int y, int w, int h) {
	wlr_scene_node_set_position(&c->tree->node, x, y);
	wlr_xdg_toplevel_set_size(c->tl, w - 2 * BORDER, h - 2 * BORDER);
	wlr_scene_rect_set_size(c->bd[0], w, BORDER);
	wlr_scene_rect_set_size(c->bd[1], w, BORDER);
	wlr_scene_rect_set_size(c->bd[2], BORDER, h - 2 * BORDER);
	wlr_scene_rect_set_size(c->bd[3], BORDER, h - 2 * BORDER);
	wlr_scene_node_set_position(&c->bd[1]->node, 0, h - BORDER);
	wlr_scene_node_set_position(&c->bd[2]->node, 0, BORDER);
	wlr_scene_node_set_position(&c->bd[3]->node, w - BORDER, BORDER);
}

static void arrange(void) {
	struct wlr_box a;
	Client *c;
	int n = 0, i = 0;
	wlr_output_layout_get_box(output_layout, NULL, &a);
	if (a.width <= 0 || a.height <= 0) return;
	wl_list_for_each(c, &clients, link) n++;
	if (!n) return;

	if (layout == LAYOUT_TILE) {
		a.x += GAP; a.y += GAP; a.width -= 2 * GAP; a.height -= 2 * GAP;
		int mw = n == 1 ? a.width : (int)(a.width * ratio[LAYOUT_TILE]);
		int sh = n > 1 ? (a.height - (n - 2) * GAP) / (n - 1) : 0;
		wl_list_for_each(c, &clients, link) {
			wlr_scene_node_set_enabled(&c->tree->node, 1);
			if (i == 0)
				resize(c, a.x, a.y, n == 1 ? mw : mw - GAP / 2, a.height);
			else
				resize(c, a.x + mw + GAP / 2, a.y + (i - 1) * (sh + GAP),
				       a.width - mw - GAP / 2, sh);
			i++;
		}
	} else {
		int cw = (int)(a.width * ratio[LAYOUT_SCROLL]);
		int ch = a.height - 2 * GAP;
		int total = n * cw + (n + 1) * GAP, idx = 0, off;
		wl_list_for_each(c, &clients, link) { if (c == focused) break; idx++; }
		if (idx >= n) idx = 0;
		off = GAP + idx * (cw + GAP) - (a.width - cw) / 2; /* center focused */
		if (off > total - a.width) off = total - a.width;
		if (off < 0) off = 0;
		if (total <= a.width) off = -(a.width - total) / 2;
		wl_list_for_each(c, &clients, link) {
			int x = a.x + GAP + i * (cw + GAP) - off;
			wlr_scene_node_set_enabled(&c->tree->node, x + cw > a.x && x < a.x + a.width);
			resize(c, x, a.y + GAP, cw, ch);
			i++;
		}
	}
}

/* ---- focus ---- */
static void setborder(Client *c, const float *col) {
	for (int i = 0; i < 4; i++) wlr_scene_rect_set_color(c->bd[i], col);
}

static void focus(Client *c) {
	if (c == focused) return;
	if (focused) {
		wlr_xdg_toplevel_set_activated(focused->tl, 0);
		setborder(focused, COL_IDLE);
	}
	focused = c;
	if (c) {
		struct wlr_keyboard *kb = wlr_seat_get_keyboard(seat);
		wlr_scene_node_raise_to_top(&c->tree->node);
		setborder(c, COL_FOCUS);
		wlr_xdg_toplevel_set_activated(c->tl, 1);
		wlr_seat_keyboard_notify_enter(seat, c->tl->base->surface,
			kb ? kb->keycodes : NULL, kb ? kb->num_keycodes : 0, kb ? &kb->modifiers : NULL);
	} else {
		wlr_seat_keyboard_notify_clear_focus(seat);
	}
	arrange();
}

static Client *neighbor(Client *c, int dir, int wrap) {
	struct wl_list *l = dir > 0 ? c->link.next : c->link.prev;
	if (l == &clients) {
		if (!wrap) return NULL;
		l = dir > 0 ? clients.next : clients.prev;
	}
	return wl_container_of(l, c, link);
}

/* ---- actions ---- */
static void spawn(const Arg *a) {
	if (fork() == 0) {
		setsid();
		execl("/bin/sh", "sh", "-c", a->s, (char *)NULL);
		_exit(1);
	}
}
static void killclient(const Arg *a) { (void)a; if (focused) wlr_xdg_toplevel_send_close(focused->tl); }
static void focusstack(const Arg *a) {
	if (!focused) return;
	Client *n = neighbor(focused, a->i, 1);
	if (n && n != focused) focus(n);
}
static void movestack(const Arg *a) {
	if (!focused) return;
	Client *n = neighbor(focused, a->i, 0);
	if (!n) return;
	wl_list_remove(&focused->link);
	wl_list_insert(a->i > 0 ? &n->link : n->link.prev, &focused->link);
	arrange();
}
static void zoom(const Arg *a) {
	(void)a;
	if (!focused) return;
	wl_list_remove(&focused->link);
	wl_list_insert(&clients, &focused->link);
	arrange();
}
static void setlayout(const Arg *a) { layout = a->i; arrange(); }
static void togglelayout(const Arg *a) { (void)a; layout = !layout; arrange(); }
static void setratio(const Arg *a) {
	float r = ratio[layout] + a->f;
	if (r < 0.15f) r = 0.15f;
	if (r > 0.95f) r = 0.95f;
	ratio[layout] = r;
	arrange();
}
static void quit(const Arg *a) { (void)a; wl_display_terminate(display); }

/* ---- clients ---- */
static void c_commit(struct wl_listener *l, void *d) {
	Client *c = wl_container_of(l, c, commit);
	(void)d;
	if (c->tl->base->initial_commit) wlr_xdg_toplevel_set_size(c->tl, 0, 0);
}
static void c_map(struct wl_listener *l, void *d) {
	Client *c = wl_container_of(l, c, map);
	(void)d;
	c->mapped = 1;
	wl_list_insert(focused ? &focused->link : clients.prev, &c->link);
	setborder(c, COL_IDLE);
	focus(c);
	arrange();
}
static void c_unmap(struct wl_listener *l, void *d) {
	Client *c = wl_container_of(l, c, unmap);
	(void)d;
	if (!c->mapped) return;
	c->mapped = 0;
	Client *next = NULL;
	if (c == focused) {
		next = neighbor(c, 1, 0);
		if (!next) next = neighbor(c, -1, 0);
	}
	wl_list_remove(&c->link);
	wlr_scene_node_set_enabled(&c->tree->node, 0);
	if (c == focused) { focused = NULL; focus(next); }
	arrange();
}
static void c_destroy(struct wl_listener *l, void *d) {
	Client *c = wl_container_of(l, c, destroy);
	(void)d;
	wl_list_remove(&c->map.link);
	wl_list_remove(&c->unmap.link);
	wl_list_remove(&c->commit.link);
	wl_list_remove(&c->destroy.link);
	wl_list_remove(&c->fs.link);
	wl_list_remove(&c->max.link);
	wlr_scene_node_destroy(&c->tree->node);
	free(c);
}
static void c_reqstate(struct wl_listener *l, void *d) { /* ack fullscreen/maximize, ignore them */
	(void)d;
	Client *c = wl_container_of(l, c, fs);
	if (c->tl->base->initialized) wlr_xdg_surface_schedule_configure(c->tl->base);
}

static void newtoplevel(struct wl_listener *l, void *d) {
	struct wlr_xdg_toplevel *tl = d;
	Client *c = calloc(1, sizeof *c);
	(void)l;
	c->tl = tl;
	c->tree = wlr_scene_tree_create(&scene->tree);
	for (int i = 0; i < 4; i++) c->bd[i] = wlr_scene_rect_create(c->tree, 0, 0, COL_IDLE);
	c->surf = wlr_scene_xdg_surface_create(c->tree, tl->base);
	wlr_scene_node_set_position(&c->surf->node, BORDER, BORDER);
	wlr_scene_node_set_enabled(&c->tree->node, 0);
	c->tree->node.data = c;
	tl->base->data = c->surf;
	LISTEN(&tl->base->surface->events.map, c->map, c_map);
	LISTEN(&tl->base->surface->events.unmap, c->unmap, c_unmap);
	LISTEN(&tl->base->surface->events.commit, c->commit, c_commit);
	LISTEN(&tl->events.destroy, c->destroy, c_destroy);
	LISTEN(&tl->events.request_fullscreen, c->fs, c_reqstate);
	LISTEN(&tl->events.request_maximize, c->max, c_reqstate);
}

static void newpopup(struct wl_listener *l, void *d) {
	struct wlr_xdg_popup *p = d;
	struct wlr_xdg_surface *parent = wlr_xdg_surface_try_from_wlr_surface(p->parent);
	(void)l;
	if (!parent) return;
	p->base->data = wlr_scene_xdg_surface_create(parent->data, p->base);
}

/* ---- outputs ---- */
static void o_frame(struct wl_listener *l, void *d) {
	Output *o = wl_container_of(l, o, frame);
	struct wlr_scene_output *so = wlr_scene_get_scene_output(scene, o->wlr);
	struct timespec now;
	(void)d;
	wlr_scene_output_commit(so, NULL);
	clock_gettime(CLOCK_MONOTONIC, &now);
	wlr_scene_output_send_frame_done(so, &now);
}
static void o_state(struct wl_listener *l, void *d) {
	Output *o = wl_container_of(l, o, state);
	const struct wlr_output_event_request_state *ev = d;
	wlr_output_commit_state(o->wlr, ev->state);
	arrange();
}
static void o_destroy(struct wl_listener *l, void *d) {
	Output *o = wl_container_of(l, o, destroy);
	(void)d;
	wl_list_remove(&o->frame.link);
	wl_list_remove(&o->state.link);
	wl_list_remove(&o->destroy.link);
	free(o);
	arrange();
}
static void newoutput(struct wl_listener *l, void *d) {
	struct wlr_output *wo = d;
	struct wlr_output_state st;
	struct wlr_output_mode *m;
	(void)l;
	wlr_output_init_render(wo, allocator, renderer);
	wlr_output_state_init(&st);
	wlr_output_state_set_enabled(&st, 1);
	if ((m = wlr_output_preferred_mode(wo))) wlr_output_state_set_mode(&st, m);
	wlr_output_commit_state(wo, &st);
	wlr_output_state_finish(&st);

	Output *o = calloc(1, sizeof *o);
	o->wlr = wo;
	LISTEN(&wo->events.frame, o->frame, o_frame);
	LISTEN(&wo->events.request_state, o->state, o_state);
	LISTEN(&wo->events.destroy, o->destroy, o_destroy);
	struct wlr_output_layout_output *lo = wlr_output_layout_add_auto(output_layout, wo);
	wlr_scene_output_layout_add_output(scene_layout, lo, wlr_scene_output_create(scene, wo));
	arrange();
}

/* ---- input ---- */
static void k_mods(struct wl_listener *l, void *d) {
	Keyboard *k = wl_container_of(l, k, mods);
	(void)d;
	wlr_seat_set_keyboard(seat, k->wlr);
	wlr_seat_keyboard_notify_modifiers(seat, &k->wlr->modifiers);
}
static void k_key(struct wl_listener *l, void *d) {
	Keyboard *k = wl_container_of(l, k, key);
	struct wlr_keyboard_key_event *ev = d;
	const xkb_keysym_t *syms;
	int n = xkb_state_key_get_syms(k->wlr->xkb_state, ev->keycode + 8, &syms), handled = 0;

	if (ev->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		uint32_t m = wlr_keyboard_get_modifiers(k->wlr) & ~(WLR_MODIFIER_CAPS | WLR_MODIFIER_MOD2);
		for (int i = 0; i < n; i++) {
			xkb_keysym_t s = xkb_keysym_to_lower(syms[i]);
			if (s >= XKB_KEY_XF86Switch_VT_1 && s <= XKB_KEY_XF86Switch_VT_12) {
				if (session) wlr_session_change_vt(session, s - XKB_KEY_XF86Switch_VT_1 + 1);
				handled = 1;
				continue;
			}
			for (size_t j = 0; j < sizeof keys / sizeof *keys; j++)
				if (keys[j].mod == m && keys[j].sym == s) { keys[j].fn(&keys[j].arg); handled = 1; }
		}
	}
	if (handled) return;
	wlr_seat_set_keyboard(seat, k->wlr);
	wlr_seat_keyboard_notify_key(seat, ev->time_msec, ev->keycode, ev->state);
}
static void k_destroy(struct wl_listener *l, void *d) {
	Keyboard *k = wl_container_of(l, k, destroy);
	(void)d;
	wl_list_remove(&k->mods.link);
	wl_list_remove(&k->key.link);
	wl_list_remove(&k->destroy.link);
	free(k);
}

static void newinput(struct wl_listener *l, void *d) {
	struct wlr_input_device *dev = d;
	(void)l;
	if (dev->type == WLR_INPUT_DEVICE_KEYBOARD) {
		Keyboard *k = calloc(1, sizeof *k);
		struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
		struct xkb_keymap *km = xkb_keymap_new_from_names(ctx, &xkb_rules, XKB_KEYMAP_COMPILE_NO_FLAGS);
		k->wlr = wlr_keyboard_from_input_device(dev);
		wlr_keyboard_set_keymap(k->wlr, km);
		wlr_keyboard_set_repeat_info(k->wlr, REPEAT_RATE, REPEAT_DELAY);
		xkb_keymap_unref(km);
		xkb_context_unref(ctx);
		LISTEN(&k->wlr->events.modifiers, k->mods, k_mods);
		LISTEN(&k->wlr->events.key, k->key, k_key);
		LISTEN(&dev->events.destroy, k->destroy, k_destroy);
		wlr_seat_set_keyboard(seat, k->wlr);
	} else if (dev->type == WLR_INPUT_DEVICE_POINTER) {
		wlr_cursor_attach_input_device(cursor, dev);
	}
	uint32_t caps = WL_SEAT_CAPABILITY_POINTER;
	if (wlr_seat_get_keyboard(seat)) caps |= WL_SEAT_CAPABILITY_KEYBOARD;
	wlr_seat_set_capabilities(seat, caps);
}

static Client *clientat(double x, double y, struct wlr_surface **s, double *sx, double *sy) {
	struct wlr_scene_node *node = wlr_scene_node_at(&scene->tree.node, x, y, sx, sy);
	*s = NULL;
	if (!node || node->type != WLR_SCENE_NODE_BUFFER) return NULL;
	struct wlr_scene_surface *ss = wlr_scene_surface_try_from_buffer(wlr_scene_buffer_from_node(node));
	if (!ss) return NULL;
	*s = ss->surface;
	struct wlr_scene_tree *t = node->parent;
	while (t && !t->node.data) t = t->node.parent;
	return t ? t->node.data : NULL;
}

static void motion(uint32_t time) {
	double sx, sy;
	struct wlr_surface *s;
	clientat(cursor->x, cursor->y, &s, &sx, &sy);
	if (!s) {
		wlr_cursor_set_xcursor(cursor, xcursor_mgr, "default");
		wlr_seat_pointer_clear_focus(seat);
		return;
	}
	wlr_seat_pointer_notify_enter(seat, s, sx, sy);
	wlr_seat_pointer_notify_motion(seat, time, sx, sy);
}
static void c_motion(struct wl_listener *l, void *d) {
	struct wlr_pointer_motion_event *e = d;
	(void)l;
	wlr_cursor_move(cursor, &e->pointer->base, e->delta_x, e->delta_y);
	motion(e->time_msec);
}
static void c_abs(struct wl_listener *l, void *d) {
	struct wlr_pointer_motion_absolute_event *e = d;
	(void)l;
	wlr_cursor_warp_absolute(cursor, &e->pointer->base, e->x, e->y);
	motion(e->time_msec);
}
static void c_button(struct wl_listener *l, void *d) {
	struct wlr_pointer_button_event *e = d;
	double sx, sy;
	struct wlr_surface *s;
	(void)l;
	if (e->state == WL_POINTER_BUTTON_STATE_PRESSED) {
		Client *c = clientat(cursor->x, cursor->y, &s, &sx, &sy);
		if (c) focus(c);
	}
	wlr_seat_pointer_notify_button(seat, e->time_msec, e->button, e->state);
}
static void c_axis(struct wl_listener *l, void *d) {
	struct wlr_pointer_axis_event *e = d;
	(void)l;
	wlr_seat_pointer_notify_axis(seat, e->time_msec, e->orientation, e->delta,
		e->delta_discrete, e->source, e->relative_direction);
}
static void c_frame(struct wl_listener *l, void *d) { (void)l; (void)d; wlr_seat_pointer_notify_frame(seat); }
static void setcursor(struct wl_listener *l, void *d) {
	struct wlr_seat_pointer_request_set_cursor_event *e = d;
	(void)l;
	if (seat->pointer_state.focused_client == e->seat_client)
		wlr_cursor_set_surface(cursor, e->surface, e->hotspot_x, e->hotspot_y);
}
static void setsel(struct wl_listener *l, void *d) {
	struct wlr_seat_request_set_selection_event *e = d;
	(void)l;
	wlr_seat_set_selection(seat, e->source, e->serial);
}

/* ---- main ---- */
int main(int argc, char **argv) {
	const char *startup = NULL;
	if (argc == 3 && !strcmp(argv[1], "-s")) startup = argv[2];
	else if (argc != 1) { fprintf(stderr, "usage: cornwm [-s startup_cmd]\n"); return 1; }

	signal(SIGCHLD, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);
	wlr_log_init(WLR_ERROR, NULL);
	wl_list_init(&clients);

	display = wl_display_create();
	backend = wlr_backend_autocreate(wl_display_get_event_loop(display), &session);
	if (!backend) { fprintf(stderr, "cornwm: no backend\n"); return 1; }
	renderer = wlr_renderer_autocreate(backend);
	wlr_renderer_init_wl_display(renderer, display);
	allocator = wlr_allocator_autocreate(backend, renderer);

	wlr_compositor_create(display, 5, renderer);
	wlr_subcompositor_create(display);
	wlr_data_device_manager_create(display);

	output_layout = wlr_output_layout_create(display);
	scene = wlr_scene_create();
	scene_layout = wlr_scene_attach_output_layout(scene, output_layout);

	xdg_shell = wlr_xdg_shell_create(display, 3);
	LISTEN(&backend->events.new_output, l_output, newoutput);
	LISTEN(&xdg_shell->events.new_toplevel, l_toplevel, newtoplevel);
	LISTEN(&xdg_shell->events.new_popup, l_popup, newpopup);

	cursor = wlr_cursor_create();
	wlr_cursor_attach_output_layout(cursor, output_layout);
	xcursor_mgr = wlr_xcursor_manager_create(NULL, 24);
	LISTEN(&cursor->events.motion, l_cmotion, c_motion);
	LISTEN(&cursor->events.motion_absolute, l_cabs, c_abs);
	LISTEN(&cursor->events.button, l_cbutton, c_button);
	LISTEN(&cursor->events.axis, l_caxis, c_axis);
	LISTEN(&cursor->events.frame, l_cframe, c_frame);

	seat = wlr_seat_create(display, "seat0");
	LISTEN(&backend->events.new_input, l_input, newinput);
	LISTEN(&seat->events.request_set_cursor, l_setcursor, setcursor);
	LISTEN(&seat->events.request_set_selection, l_setsel, setsel);

	const char *sock = wl_display_add_socket_auto(display);
	if (!sock || !wlr_backend_start(backend)) {
		fprintf(stderr, "cornwm: failed to start\n");
		wlr_backend_destroy(backend);
		return 1;
	}
	setenv("WAYLAND_DISPLAY", sock, 1);
	if (startup) { Arg a = { .s = startup }; spawn(&a); }

	wl_display_run(display);

	wl_display_destroy_clients(display);
	wlr_xcursor_manager_destroy(xcursor_mgr);
	wlr_cursor_destroy(cursor);
	wlr_scene_node_destroy(&scene->tree.node);
	wlr_allocator_destroy(allocator);
	wlr_renderer_destroy(renderer);
	wlr_backend_destroy(backend);
	wl_display_destroy(display);
	return 0;
}
