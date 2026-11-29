/* zprogressive_ipc_v1 */
#ifndef PROGRESSIVE_IPC_WL_H
#define PROGRESSIVE_IPC_WL_H

#include "progressive-ipc-unstable-v1-protocol.h"

static struct wl_global *ipc_wl_global;
static struct wl_list ipc_wl_resources;

static int
ipc_wl_layout_index(void)
{
	struct wlr_keyboard *k;

	if (!kb_group)
		return -1;
	k = &kb_group->wlr_group->keyboard;
	if (!k->keymap || !k->xkb_state)
		return -1;
	return (int)xkb_state_serialize_layout(k->xkb_state, XKB_STATE_LAYOUT_EFFECTIVE);
}

static void
ipc_wl_send_layouts(struct wl_resource *r)
{
	int idx = ipc_wl_layout_index();

	zprogressive_ipc_v1_send_keyboard_layouts(r,
		xkb_rules.layout && *xkb_rules.layout ? xkb_rules.layout : "us");
	if (idx >= 0)
		zprogressive_ipc_v1_send_keyboard_layout(r, (uint32_t)idx);
}

static void
ipc_wl_send_focus(struct wl_resource *r, Client *c)
{
	zprogressive_ipc_v1_send_focus(r, c ? client_get_appid(c) : NULL, c ? client_get_title(c) : NULL);
}

static void
ipc_wl_send_rootimage(struct wl_resource *r)
{
	zprogressive_ipc_v1_send_rootimage(r, wp_path && *wp_path ? wp_path : NULL,
		wp_source == WpConfig ? "config" : wp_source == WpIpc ? "ipc" : "none");
}

static void
ipc_wl_mode(Monitor *m)
{
	struct wl_resource *r;

	if (!ipc_wl_global || !m)
		return;
	wl_resource_for_each(r, &ipc_wl_resources)
		zprogressive_ipc_v1_send_mode(r, m->wlr_output->name, mode_name(m));
}

static void
ipc_wl_focus(Client *c)
{
	struct wl_resource *r;

	if (!ipc_wl_global)
		return;
	wl_resource_for_each(r, &ipc_wl_resources)
		ipc_wl_send_focus(r, c);
}

static void
ipc_wl_window(const char *kind, Client *c)
{
	struct wl_resource *r;

	if (!ipc_wl_global || !c)
		return;
	wl_resource_for_each(r, &ipc_wl_resources)
		zprogressive_ipc_v1_send_window(r, kind, (uint32_t)c->id, client_get_appid(c),
			client_get_title(c));
}

static void
ipc_wl_impact(int a, int b, double speed, int freed)
{
	struct wl_resource *r;

	if (!ipc_wl_global)
		return;
	wl_resource_for_each(r, &ipc_wl_resources)
		zprogressive_ipc_v1_send_impact(r, (uint32_t)MAX(a, 0), (uint32_t)MAX(b, 0),
			(uint32_t)MAX(speed, 0.0), (uint32_t)MAX(freed, 0));
}

static void
ipc_wl_kblayout(void)
{
	struct wl_resource *r;
	int idx = ipc_wl_layout_index();

	if (!ipc_wl_global || idx < 0)
		return;
	wl_resource_for_each(r, &ipc_wl_resources)
		zprogressive_ipc_v1_send_keyboard_layout(r, (uint32_t)idx);
}

static void
ipc_wl_rootimage(void)
{
	struct wl_resource *r;

	if (!ipc_wl_global)
		return;
	wl_resource_for_each(r, &ipc_wl_resources)
		ipc_wl_send_rootimage(r);
}

static void
ipc_wl_req_destroy(struct wl_client *client, struct wl_resource *resource)
{
	(void)client;
	wl_resource_destroy(resource);
}

static void
ipc_wl_req_set_keyboard_layout(struct wl_client *client, struct wl_resource *resource, uint32_t index)
{
	(void)client;
	(void)resource;
	if (kb_group)
		kblayout_set(index);
}

static void
ipc_wl_req_action(struct wl_client *client, struct wl_resource *resource, const char *name,
		const char *argument, struct wl_resource *output)
{
	Monitor *prev = selmon, *m, *target = NULL;
	struct wlr_output *wo = output ? wlr_output_from_resource(output) : NULL;
	double darg = 0.0;

	(void)client;
	(void)resource;
	if (!name || !*name || !strcmp(name, "spawn") || !strcmp(name, "quit") ||
			!strcmp(name, "moveresize") || !strcmp(name, "move2") ||
			!strcmp(name, "camerapan") || !strcmp(name, "canvasdrag"))
		return;
	if (argument) {
		char *end = NULL;
		double v = strtod(argument, &end);

		if (end != argument)
			darg = v;
	}
	if (wo) {
		wl_list_for_each(m, &mons, link)
			if (m->wlr_output == wo)
				target = m;
		if (target)
			selmon = target;
	}
	run_action(name, argument, darg);
	if (target) {
		wl_list_for_each(m, &mons, link)
			if (m == prev) {
				selmon = prev;
				break;
			}
	}
}

static const struct zprogressive_ipc_v1_interface ipc_wl_impl = {
	.destroy = ipc_wl_req_destroy,
	.set_keyboard_layout = ipc_wl_req_set_keyboard_layout,
	.action = ipc_wl_req_action,
};

static void
ipc_wl_unbind(struct wl_resource *resource)
{
	wl_list_remove(wl_resource_get_link(resource));
}

static void
ipc_wl_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *r = wl_resource_create(client, &zprogressive_ipc_v1_interface, (int)version, id);
	Monitor *m;

	(void)data;
	if (!r) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(r, &ipc_wl_impl, NULL, ipc_wl_unbind);
	wl_list_insert(&ipc_wl_resources, wl_resource_get_link(r));
	ipc_wl_send_layouts(r);
	wl_list_for_each(m, &mons, link)
		zprogressive_ipc_v1_send_mode(r, m->wlr_output->name, mode_name(m));
	ipc_wl_send_focus(r, selmon ? focustop(selmon) : NULL);
	ipc_wl_send_rootimage(r);
}

static void
ipc_wl_init(void)
{
	wl_list_init(&ipc_wl_resources);
	ipc_wl_global = wl_global_create(dpy, &zprogressive_ipc_v1_interface, 1, NULL, ipc_wl_bind);
	if (!ipc_wl_global)
		fprintf(stderr, "progressive: cannot create zprogressive_ipc_v1\n");
}

static void
ipc_wl_finish(void)
{
	if (ipc_wl_global)
		wl_global_destroy(ipc_wl_global);
	ipc_wl_global = NULL;
}

#endif
