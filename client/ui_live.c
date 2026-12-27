#include "ui_room_rpc.h"

/* GTK owns the subscription and its last rendered snapshot. Workers only touch
 * copied arguments and the session mutex, never the page or its controls. */
typedef struct {
    ClientSession *session;
    uint8_t request, response;
    UiLiveRender render;
    gpointer data;
    char **args, **last;
    guint timer, generation;
    gboolean busy, closed, failed;
} LivePage;

typedef struct {
    ClientSession *session;
    uint8_t request, response;
    char **args;
    guint generation;
} LiveRead;

static void free_read(gpointer data) {
    LiveRead *read = data;
    client_session_unref(read->session);
    g_strfreev(read->args);
    g_free(read);
}

static void fetch_page(GTask *task, gpointer source, gpointer data, GCancellable *cancel) {
    (void)source;
    (void)cancel;
    LiveRead *read = data;
    g_autoptr(GPtrArray) result = g_ptr_array_new_with_free_func(g_free);
    guint stride = read->request == REQ_LIST_ROOMS ? 12 :
                   read->request == REQ_VIEW_RESULTS ? 8 :
                   read->request == REQ_LIST_SUBJECTS ? 3 : 0;
    guint argc = g_strv_length(read->args);
    if (stride) {
        read->args = g_renew(char *, read->args, argc + 2);
        read->args[argc + 1] = NULL;
    }
    for (guint offset = 0;; offset += 50) {
        char payload[MAX_PAYLOAD_SIZE + 1], scratch[MAX_PAYLOAD_SIZE + 1];
        const char *fields[803]; /* 100 user rows plus header */
        size_t length, count = 0;
        uint8_t op;
        if (stride) read->args[argc] = g_strdup_printf("%u", offset);
        int rc = client_session_request(read->session, read->request,
            (const char *const *)read->args, argc + !!stride, &op, payload, sizeof(payload), &length);
        if (stride) g_clear_pointer(&read->args[argc], g_free);
        if (rc || op != read->response ||
            (length && protocol_unpack_fields((const uint8_t *)payload, length, scratch,
                sizeof(scratch), fields, G_N_ELEMENTS(fields), &count)) ||
            (stride && count % stride)) {
            g_task_return_pointer(task, NULL, NULL);
            return;
        }
        for (size_t i = 0; i < count; i++) g_ptr_array_add(result, g_strdup(fields[i]));
        if (!stride || count < 50 * stride) break;
    }
    g_ptr_array_add(result, NULL);
    g_task_return_pointer(task, g_ptr_array_free(g_steal_pointer(&result), FALSE), (GDestroyNotify)g_strfreev);
}

static gboolean can_refresh(GtkWidget *widget) {
    GtkWidget *grab = gtk_grab_get_current();
    return gtk_widget_get_mapped(widget) && gtk_widget_is_sensitive(widget) &&
           (!grab || grab == gtk_widget_get_toplevel(widget));
}

static void fetched(GObject *source, GAsyncResult *result, gpointer data) {
    LivePage *page = data;
    GTask *task = G_TASK(result);
    LiveRead *read = g_task_get_task_data(task);
    g_auto(GStrv) rows = g_task_propagate_pointer(task, NULL);
    page->busy = FALSE;
    if (page->closed || page->generation != read->generation || !can_refresh(GTK_WIDGET(source))) return;
    if (!rows) {
        if (!page->failed) {
            gtk_widget_set_tooltip_text(GTK_WIDGET(source), "Không cập nhật được dữ liệu. Đang thử lại…");
            if (!page->last) page->render(page->data, NULL);
        }
        page->failed = TRUE;
        return;
    }
    if (page->failed) gtk_widget_set_tooltip_text(GTK_WIDGET(source), NULL);
    page->failed = FALSE;
    if (page->last && g_strv_equal((const char *const *)rows, (const char *const *)page->last)) return;
    g_strfreev(page->last);
    page->last = g_steal_pointer(&rows);
    page->render(page->data, page->last);
}

static gboolean poll_page(gpointer data) {
    GtkWidget *widget = data;
    LivePage *page = g_object_get_data(G_OBJECT(widget), "live-page");
    if (page->busy || !page->args || !can_refresh(widget)) return G_SOURCE_CONTINUE;
    LiveRead *read = g_new0(LiveRead, 1);
    read->session = client_session_ref(page->session);
    read->request = page->request;
    read->response = page->response;
    read->generation = page->generation;
    read->args = g_strdupv(page->args);
    page->busy = TRUE;
    GTask *task = g_task_new(widget, NULL, fetched, page);
    g_task_set_task_data(task, read, free_read);
    g_task_run_in_thread(task, fetch_page);
    g_object_unref(task);
    return G_SOURCE_CONTINUE;
}

static void start_polling(GtkWidget *widget, gpointer data) {
    LivePage *page = data;
    page->timer = g_timeout_add_seconds(UI_REFRESH_SECONDS, poll_page, widget);
    poll_page(widget);
}

static void stop_polling(GtkWidget *widget, gpointer data) {
    (void)widget;
    LivePage *page = data;
    page->generation++;
    g_clear_handle_id(&page->timer, g_source_remove);
}

static void close_page(GtkWidget *widget, gpointer data) {
    LivePage *page = data;
    stop_polling(widget, page);
    page->closed = TRUE;
    g_clear_pointer(&page->last, g_strfreev);
    g_clear_pointer(&page->args, g_strfreev);
}

void ui_live_bind(GtkWidget *widget, ClientSession *session, uint8_t request, uint8_t response,
                  UiLiveRender render, gpointer data) {
    LivePage *page = g_new0(LivePage, 1);
    page->session = session;
    page->request = request;
    page->response = response;
    page->render = render;
    page->data = data;
    g_object_set_data_full(G_OBJECT(widget), "live-page", page, g_free);
    g_signal_connect(widget, "map", G_CALLBACK(start_polling), page);
    g_signal_connect(widget, "unmap", G_CALLBACK(stop_polling), page);
    g_signal_connect(widget, "destroy", G_CALLBACK(close_page), page);
}

/* Replacing a filter, submitting a change or manually paging invalidates
 * older replies, including those waiting in GTK's event queue. */
void ui_live_set(GtkWidget *widget, const char *const *args, size_t count, char **current) {
    LivePage *page = g_object_get_data(G_OBJECT(widget), "live-page");
    page->generation++;
    g_strfreev(page->last);
    page->last = g_strdupv(current);
    g_strfreev(page->args);
    page->args = g_new0(char *, count + 2);
    page->args[0] = g_strdup(page->session->token);
    for (size_t i = 0; i < count; i++) page->args[i + 1] = g_strdup(args[i]);
}
