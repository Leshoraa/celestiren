/* wlr-foreign-toplevel-management glue */
#ifndef PROGRESSIVE_SHELL_FOREIGN_TOPLEVEL_H
#define PROGRESSIVE_SHELL_FOREIGN_TOPLEVEL_H

static void
createforeigntoplevel(Client *c)
{
	c->foreign_toplevel = wlr_foreign_toplevel_handle_v1_create(foreign_toplevel_mgr);

	LISTEN(&c->foreign_toplevel->events.request_activate, &c->factivate, factivatenotify);
	LISTEN(&c->foreign_toplevel->events.request_close, &c->fclose, fclosenotify);
	LISTEN(&c->foreign_toplevel->events.request_fullscreen, &c->ffullscreen, ffullscreennotify);
	LISTEN(&c->foreign_toplevel->events.destroy, &c->fdestroy, fdestroynotify);
}

static void
factivatenotify(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, factivate);

	(void)data;
	if (!c || !c->mon || locked)
		return;
	/* like a taskbar click in any tag-based compositor */
	focus_and_fly(c);
}

static void
fclosenotify(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, fclose);
	client_send_close(c);
}

static void
ffullscreennotify(struct wl_listener *listener, void *data) {
	Client *c = wl_container_of(listener, c, ffullscreen);
	struct wlr_foreign_toplevel_handle_v1_fullscreen_event *event = data;

	if (!c->mon || c->tag != c->mon->tag)
		return;
	setfullscreen(c, event->fullscreen);
}

static void
fdestroynotify(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, fdestroy);
	c->foreign_toplevel = NULL;
	wl_list_remove(&c->factivate.link);
	wl_list_remove(&c->fclose.link);
	wl_list_remove(&c->ffullscreen.link);
	wl_list_remove(&c->fdestroy.link);
}

#endif
