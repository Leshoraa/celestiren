/* ext-workspace-v1 */
#ifndef PROGRESSIVE_EXT_WORKSPACE_EXT_WORKSPACE_H
#define PROGRESSIVE_EXT_WORKSPACE_EXT_WORKSPACE_H

#define EXT_WORKSPACE_CAPS EXT_WORKSPACE_HANDLE_V1_WORKSPACE_CAPABILITIES_ACTIVATE

struct ext_workspace {
	struct wl_list link;
	int tag;                       /* 0-based */
	Monitor *m;
	struct wlr_ext_workspace_handle_v1 *handle;
};

static struct wlr_ext_workspace_manager_v1 *ext_workspace_manager;
static struct wl_list ext_workspaces;
static struct wl_listener ext_commit_listener;
static struct wl_listener ext_destroy_listener;

static void
ext_workspace_destroy(struct ext_workspace *ws)
{
	wlr_ext_workspace_handle_v1_destroy(ws->handle);
	wl_list_remove(&ws->link);
	free(ws);
}

static void
ext_workspace_create(int tag, Monitor *m)
{
	char id[160], name[16];
	struct ext_workspace *ws = ecalloc(1, sizeof(*ws));

	snprintf(name, sizeof(name), "%d", tag + 1);
	snprintf(id, sizeof(id), "%s-%d", m->wlr_output->name, tag + 1);
	ws->tag = tag;
	ws->m = m;
	ws->handle = wlr_ext_workspace_handle_v1_create(ext_workspace_manager, id, EXT_WORKSPACE_CAPS);
	if (!ws->handle) {
		free(ws);
		return;
	}
	ws->handle->data = ws;
	wlr_ext_workspace_handle_v1_set_group(ws->handle, m->ext_group);
	wlr_ext_workspace_handle_v1_set_name(ws->handle, name);
	wl_list_insert(ext_workspaces.prev, &ws->link);
}

static void
ext_workspace_update(Monitor *m)
{
	struct ext_workspace *ws, *tmp;
	bool have[CFG_MAX_TAGS] = { false };
	int t;

	if (!ext_workspace_manager || !m->ext_group)
		return;
	wl_list_for_each_safe(ws, tmp, &ext_workspaces, link) {
		if (ws->m != m)
			continue;
		if (ws->tag >= cfg.tags) {
			ext_workspace_destroy(ws);
			continue;
		}
		have[ws->tag] = true;
	}
	for (t = 0; t < cfg.tags; t++)
		if (!have[t])
			ext_workspace_create(t, m);
	wl_list_for_each(ws, &ext_workspaces, link) {
		if (ws->m != m)
			continue;
		wlr_ext_workspace_handle_v1_set_urgent(ws->handle, tag_urgent(m, ws->tag));
		wlr_ext_workspace_handle_v1_set_hidden(ws->handle, 0);
		wlr_ext_workspace_handle_v1_set_active(ws->handle, ws->tag == m->tag);
	}
}

static void
ext_workspace_createmon(Monitor *m)
{
	if (!ext_workspace_manager)
		return;
	m->ext_group = wlr_ext_workspace_group_handle_v1_create(ext_workspace_manager, 0);
	if (!m->ext_group)
		return;
	wlr_ext_workspace_group_handle_v1_output_enter(m->ext_group, m->wlr_output);
	ext_workspace_update(m);
}

static void
ext_workspace_cleanupmon(Monitor *m)
{
	struct ext_workspace *ws, *tmp;

	if (!ext_workspace_manager || !m->ext_group)
		return;
	wl_list_for_each_safe(ws, tmp, &ext_workspaces, link)
		if (ws->m == m)
			ext_workspace_destroy(ws);
	wlr_ext_workspace_group_handle_v1_output_leave(m->ext_group, m->wlr_output);
	wlr_ext_workspace_group_handle_v1_destroy(m->ext_group);
	m->ext_group = NULL;
}

static void
handle_ext_commit(struct wl_listener *listener, void *data)
{
	struct wlr_ext_workspace_v1_commit_event *event = data;
	struct wlr_ext_workspace_v1_request *req;

	(void)listener;
	wl_list_for_each(req, event->requests, link) {
		struct ext_workspace *w;

		if (req->type != WLR_EXT_WORKSPACE_V1_REQUEST_ACTIVATE || !req->activate.workspace)
			continue;
		wl_list_for_each(w, &ext_workspaces, link) {
			if (w->handle == req->activate.workspace) {
				selmon = w->m;
				tag_view(w->m, w->tag, mono_ms());
				break;
			}
		}
	}
}

static void
handle_ext_destroy(struct wl_listener *listener, void *data)
{
	(void)listener;
	(void)data;
	wl_list_remove(&ext_commit_listener.link);
	wl_list_remove(&ext_destroy_listener.link);
	ext_workspace_manager = NULL;
}

static void
workspaces_init(void)
{
	wl_list_init(&ext_workspaces);
	ext_workspace_manager = wlr_ext_workspace_manager_v1_create(dpy, 1);
	if (!ext_workspace_manager)
		return;
	ext_commit_listener.notify = handle_ext_commit;
	wl_signal_add(&ext_workspace_manager->events.commit, &ext_commit_listener);
	ext_destroy_listener.notify = handle_ext_destroy;
	wl_signal_add(&ext_workspace_manager->events.destroy, &ext_destroy_listener);
}

#endif
