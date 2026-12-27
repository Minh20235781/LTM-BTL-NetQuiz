#include "ui_manager.h"
#include "client_network.h"
#include "ui_forms.h"
#include "ui_room_rpc.h"
#include <arpa/inet.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

static const char login_css[] =
    "#notifications { background: #ffffff; color: #234365; border: 1px solid #d3deea;"
    " border-radius: 10px; padding: 1px 5px; box-shadow: none; }"
    "#notifications:hover, #notifications:active { background: #e8f1ff; border-color: #9dbce1; }"
    "#notification-count { background: #d52d48; color: white; font-weight: 800; font-size: 11px;"
    " min-width: 12px; min-height: 18px; padding: 0 3px; border-radius: 10px; }"
    "#inbox-panel { background: #fff; color: #17273b; }"
    "#inbox-panel .inbox-title { font-weight: 800; font-size: 17px; padding: 12px 16px; }"
    "#inbox-panel .inbox-row { border-top: 1px solid #e7edf5; padding: 11px 16px; }"
    "#inbox-panel .unread { background: #edf5ff; }"
    "#inbox-panel .unread .inbox-message { color: #143d75; font-weight: 600; }"
    "#inbox-panel .inbox-time { color: #586f8b; font-size: 12px; }"
    "#netquiz-login { background-color: #f3f6fa; color: #17273b; }"
    "#netquiz-login .connection-panel { background-color: #14263d; color: #f8fbff; padding: 28px; }"
    "#netquiz-login .connection-panel .muted { color: #b6c8dc; }"
    "#netquiz-login .brand { font-size: 34px; font-weight: 800; color: #f8fbff; }"
    "#netquiz-login .section-title { font-size: 17px; font-weight: 700; }"
    "#netquiz-login .field-label { font-weight: 600; }"
    "#netquiz-login .status { color: #b6c8dc; }"
    "#netquiz-login .status.connected { color: #87e3bc; }"
    "#netquiz-login .status.failed { color: #ffb7aa; }"
    "#netquiz-login .auth-card { background-color: #ffffff; border: 1px solid #dae3ed;"
    " border-radius: 16px; padding: 24px; }"
    "#netquiz-login .auth-card .muted { color: #52657b; }"
    "#netquiz-login .mode-switcher button { min-height: 34px; min-width: 95px;"
    " background: #f3f6fa; color: #425b75; border-color: #d5e0ed; }"
    "#netquiz-login .mode-switcher button:checked { background: #dcecff; color: #164985;"
    " border-color: #aac9ee; }"
    "#netquiz-login entry { min-height: 38px; padding: 0 10px; border-radius: 8px; }"
    "#netquiz-login .connection-panel entry { color: #f8fbff; background: #213750;"
    " border-color: #506982; }"
    "#netquiz-login .connection-panel entry:focus { border-color: #92c8ff; }"
    "#netquiz-login .auth-card entry { color: #17273b; background: #ffffff;"
    " border-color: #aabacf; }"
    "#netquiz-login .auth-card entry:focus { border-color: #2868ae; }"
    "#netquiz-login .auth-action { min-height: 40px; border-radius: 8px; }"
    "#netquiz-login .auth-action:disabled { background: #e7eef6; color: #52657b;"
    " border-color: #dce5ef; }"
    "#netquiz-login .connection-panel button { min-height: 38px; border-radius: 8px; }";

typedef struct {
    GtkWidget *host;
    GtkWidget *port;
    GtkWidget *status;
    GtkWidget *button;
    GtkStack *flow;
    GtkWidget *login_page;
    GtkWidget *session_page;
    ClientSession *client_sess;
    gint refs;
    gboolean closed;
} LoginUi;

typedef struct {
    LoginUi *ui;
    char *host;
    unsigned short port;
    gboolean connected;
} PingJob;

static void release_ui(LoginUi *ui) {
    if (g_atomic_int_dec_and_test(&ui->refs)) {
        client_session_unref(ui->client_sess);
        g_free(ui);
    }
}

static void on_destroy(GtkWidget *widget, gpointer data) {
    (void)widget;
    LoginUi *ui = data;
    ui->closed = TRUE;
    release_ui(ui);
}

static void set_status(LoginUi *ui, const char *message, const char *style_class) {
    GtkStyleContext *style = gtk_widget_get_style_context(ui->status);
    gtk_style_context_remove_class(style, "connected");
    gtk_style_context_remove_class(style, "failed");
    if (style_class) gtk_style_context_add_class(style, style_class);
    gtk_label_set_text(GTK_LABEL(ui->status), message);
}

static void set_connection_busy(LoginUi *ui, gboolean busy) {
    gtk_widget_set_sensitive(ui->host, !busy);
    gtk_widget_set_sensitive(ui->port, !busy);
    gtk_widget_set_sensitive(ui->button, !busy);
}

static void free_ping(gpointer data) {
    PingJob *job = data;
    release_ui(job->ui);
    g_free(job->host);
    g_free(job);
}

static gboolean finish_ping(gpointer data) {
    PingJob *job = data;
    LoginUi *ui = job->ui;
    if (!ui->closed) {
        set_connection_busy(ui, FALSE);
        if (job->connected)
            set_status(ui, "Máy chủ đã phản hồi qua TCP.", "connected");
        else
            set_status(ui, "Kết nối thất bại. Kiểm tra IP, cổng và máy chủ.", "failed");
    }
    return G_SOURCE_REMOVE;
}

static void *ping_worker(void *data) {
    PingJob *job = data;
    char message[160];
    job->connected = client_ping(job->host, job->port, message, sizeof(message)) == 0;
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, finish_ping, job, free_ping);
    return NULL;
}

static void on_endpoint_changed(GtkEditable *editable, gpointer data) {
    (void)editable;
    set_status(data, "Chưa kiểm tra kết nối.", NULL);
}

static void on_ping(GtkWidget *widget, gpointer data) {
    (void)widget;
    LoginUi *ui = data;
    unsigned short port;
    if (protocol_parse_port(gtk_entry_get_text(GTK_ENTRY(ui->port)), &port)) {
        set_status(ui, "Cổng phải nằm trong khoảng 1–65535.", "failed");
        gtk_widget_grab_focus(ui->port);
        return;
    }
    const char *host = gtk_entry_get_text(GTK_ENTRY(ui->host));
    struct in_addr address;
    if (inet_pton(AF_INET, host, &address) != 1) {
        set_status(ui, "Nhập địa chỉ IPv4 hợp lệ.", "failed");
        gtk_widget_grab_focus(ui->host);
        return;
    }
    PingJob *job = g_new0(PingJob, 1);
    job->ui = ui;
    job->port = port;
    job->host = g_strdup(host);
    g_atomic_int_inc(&ui->refs);
    set_connection_busy(ui, TRUE);
    set_status(ui, "Đang kiểm tra kết nối…", NULL);
    pthread_t worker;
    if (pthread_create(&worker, NULL, ping_worker, job)) {
        set_connection_busy(ui, FALSE);
        set_status(ui, "Không thể bắt đầu kiểm tra kết nối.", "failed");
        free_ping(job);
    } else {
        pthread_detach(worker);
    }
}

static GtkWidget *styled_label(const char *text, const char *style_class) {
    GtkWidget *label = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(label), style_class);
    return label;
}

static GtkWidget *add_field(GtkBox *form, const char *name, const char *label_text) {
    GtkWidget *field = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    GtkWidget *label = styled_label(label_text, "field-label");
    GtkWidget *entry = gtk_entry_new();
    gtk_widget_set_name(entry, name);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), entry);
    gtk_box_pack_start(GTK_BOX(field), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(field), entry, FALSE, FALSE, 0);
    gtk_box_pack_start(form, field, FALSE, FALSE, 0);
    return entry;
}

static void save_endpoint(GtkButton *button, gpointer data) {
    (void)button;
    LoginUi *ui = data;
    const char *host = gtk_entry_get_text(GTK_ENTRY(ui->host));
    unsigned short port;
    struct in_addr address;
    if (inet_pton(AF_INET, host, &address) != 1 ||
        protocol_parse_port(gtk_entry_get_text(GTK_ENTRY(ui->port)), &port)) {
        set_status(ui, "Kiểm tra lại IPv4 và cổng.", "failed");
        return;
    }
    g_autofree char *folder = g_build_filename(g_get_user_config_dir(), "netquiz", NULL);
    g_autofree char *file = g_build_filename(folder, "server.ini", NULL);
    g_autoptr(GKeyFile) config = g_key_file_new();
    g_key_file_set_string(config, "server", "ip", host);
    g_key_file_set_integer(config, "server", "port", port);
    if (g_mkdir_with_parents(folder, 0700) || !g_key_file_save_to_file(config, file, NULL))
        set_status(ui, "Không lưu được cấu hình.", "failed");
    else set_status(ui, "Đã lưu địa chỉ và cổng.", "connected");
}

static GtkWidget *create_connection_panel(LoginUi *ui, const char *host, unsigned short port) {
    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 24);
    gtk_widget_set_size_request(panel, 294, -1);
    gtk_style_context_add_class(gtk_widget_get_style_context(panel), "connection-panel");

    GtkWidget *heading = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_pack_start(GTK_BOX(heading), styled_label("NetQuiz", "brand"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(heading), styled_label("Thi trắc nghiệm qua mạng LAN", "muted"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(panel), heading, FALSE, FALSE, 0);

    GtkWidget *connection = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(connection), styled_label("Máy chủ", "section-title"), FALSE, FALSE, 0);
    ui->host = add_field(GTK_BOX(connection), "server-host", "Địa chỉ IPv4");
    gtk_entry_set_text(GTK_ENTRY(ui->host), host);
    ui->port = add_field(GTK_BOX(connection), "server-port", "Cổng TCP");
    char port_text[8];
    g_snprintf(port_text, sizeof(port_text), "%u", port);
    gtk_entry_set_text(GTK_ENTRY(ui->port), port_text);
    gtk_entry_set_input_purpose(GTK_ENTRY(ui->port), GTK_INPUT_PURPOSE_DIGITS);
    ui->button = gtk_button_new_with_label("Kiểm tra kết nối");
    gtk_widget_set_name(ui->button, "check-connection");
    gtk_style_context_add_class(gtk_widget_get_style_context(ui->button), GTK_STYLE_CLASS_SUGGESTED_ACTION);
    ui->status = styled_label("Chưa kiểm tra kết nối.", "status");
    gtk_widget_set_name(ui->status, "connection-status");
    gtk_label_set_line_wrap(GTK_LABEL(ui->status), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(ui->status), 25);
    gtk_box_pack_start(GTK_BOX(connection), ui->button, FALSE, FALSE, 0);
    ui_button(connection, "Lưu địa chỉ và cổng", G_CALLBACK(save_endpoint), ui);
    gtk_box_pack_start(GTK_BOX(connection), ui->status, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(panel), connection, FALSE, FALSE, 0);

    g_signal_connect(ui->button, "clicked", G_CALLBACK(on_ping), ui);
    g_signal_connect(ui->host, "activate", G_CALLBACK(on_ping), ui);
    g_signal_connect(ui->port, "activate", G_CALLBACK(on_ping), ui);
    g_signal_connect(ui->host, "changed", G_CALLBACK(on_endpoint_changed), ui);
    g_signal_connect(ui->port, "changed", G_CALLBACK(on_endpoint_changed), ui);
    return panel;
}

static void on_show_password(GtkToggleButton *button, gpointer data) {
    gtk_entry_set_visibility(GTK_ENTRY(data), gtk_toggle_button_get_active(button));
}

static void on_first_field_map(GtkWidget *entry, gpointer data) {
    (void)data;
    gtk_entry_grab_focus_without_selecting(GTK_ENTRY(entry));
}

typedef struct {
    char *display_name;
    char *password_hash;
    UserRole role;
    gboolean temporary;
} PreviewAccount;

typedef struct {
    GtkStack *flow;
    GtkWidget *login, *session;
    GHashTable *accounts;
} AuthPreview;

typedef struct {
    GtkWidget *form, *password, *confirm, *username, *full_name, *status, *submit;
    gboolean registration;
    AuthPreview *preview;
    LoginUi *login_ui;
} AuthForm;

static void free_account(gpointer data) {
    PreviewAccount *account = data;
    g_free(account->display_name);
    g_free(account->password_hash);
    g_free(account);
}

static void add_preview_account(AuthPreview *preview, const char *username, const char *name,
                                const char *password, UserRole role, gboolean temporary) {
    PreviewAccount *account = g_new0(PreviewAccount, 1);
    account->display_name = g_strdup(name);
    account->password_hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, password, -1);
    account->role = role;
    account->temporary = temporary;
    g_hash_table_insert(preview->accounts, g_strdup(username), account);
}

static void mark_password_field(GtkEntry *entry) {
    gtk_entry_set_visibility(entry, FALSE);
    gtk_entry_set_input_purpose(entry, GTK_INPUT_PURPOSE_PASSWORD);
}

static gboolean change_temporary_password(GtkWidget *parent, PreviewAccount *account) {
    UiForm form = ui_form_create(parent, "Đổi mật khẩu tạm", "Đổi mật khẩu");
    GtkEntry *password = ui_form_entry(&form, "Mật khẩu mới", NULL, 128);
    GtkEntry *confirm = ui_form_entry(&form, "Nhập lại mật khẩu", NULL, 128);
    gtk_widget_set_name(GTK_WIDGET(password), "auth-new-password");
    gtk_widget_set_name(GTK_WIDGET(confirm), "auth-confirm-password");
    mark_password_field(password);
    mark_password_field(confirm);
    gtk_label_set_text(form.status, "Tài khoản mẫu cần đổi mật khẩu trước khi vào dashboard.");
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
    gboolean changed = FALSE;
    while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
        const char *value = gtk_entry_get_text(password);
        if (g_utf8_strlen(value, -1) < 8 || g_utf8_strlen(value, -1) > 128) {
            gtk_label_set_text(form.status, "Mật khẩu phải dài 8–128 ký tự.");
            continue;
        }
        if (strcmp(value, gtk_entry_get_text(confirm))) {
            gtk_label_set_text(form.status, "Hai mật khẩu chưa khớp.");
            continue;
        }
        char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, value, -1);
        if (!strcmp(hash, account->password_hash)) {
            gtk_label_set_text(form.status, "Hãy chọn mật khẩu khác mật khẩu tạm.");
            g_free(hash);
            continue;
        }
        g_free(account->password_hash);
        account->password_hash = hash;
        account->temporary = FALSE;
        changed = TRUE;
        break;
    }
    gtk_widget_destroy(form.dialog);
    return changed;
}

static void on_preview_logout(GtkButton *button, gpointer data) {
    (void)button;
    AuthPreview *preview = data;
    gtk_stack_set_visible_child(preview->flow, preview->login);
    gtk_widget_destroy(preview->session);
    preview->session = NULL;
}

static void show_preview_session(AuthPreview *preview, const PreviewAccount *account) {
    GtkWidget *dashboard;
    switch (account->role) {
    case ROLE_STUDENT: dashboard = ui_student_preview_for(account->display_name); break;
    case ROLE_TEACHER: dashboard = ui_teacher_preview_create(); break;
    case ROLE_ADMIN: dashboard = ui_admin_preview_create(); break;
    default: return;
    }
    preview->session = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(bar), 8);
    gtk_box_pack_start(GTK_BOX(bar), gtk_label_new(account->display_name), FALSE, FALSE, 4);
    GtkWidget *logout = gtk_button_new_with_label("Đăng xuất");
    gtk_widget_set_name(logout, "preview-logout");
    gtk_box_pack_end(GTK_BOX(bar), logout, FALSE, FALSE, 0);
    g_signal_connect(logout, "clicked", G_CALLBACK(on_preview_logout), preview);
    gtk_box_pack_start(GTK_BOX(preview->session), bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(preview->session), dashboard, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(preview->flow), preview->session);
    gtk_widget_show_all(preview->session);
    gtk_stack_set_visible_child(preview->flow, preview->session);
}

static void auth_status(AuthForm *form, const char *status) {
    gtk_label_set_text(GTK_LABEL(form->status), status);
}

static void on_live_logout_clicked(GtkButton *button, gpointer data) {
    (void)button;
    LoginUi *ui = data;
    if (!ui || ui->closed) return;
    /* Ngắt kết nối phiên hiện tại trên worker riêng để không chặn GTK Main Loop. */
    client_session_disconnect(ui->client_sess);
    gtk_stack_set_visible_child(ui->flow, ui->login_page);
    if (ui->session_page) {
        gtk_widget_destroy(ui->session_page);
        ui->session_page = NULL;
    }
}

typedef struct {
    LoginUi *ui;
    GtkWidget *button, *badge, *popover, *list;
    guint timer;
    gboolean busy, closed, loaded, paused;
    char token[33], newest[24];
} Inbox;

typedef struct {
    Inbox *inbox;
    char through[24];
    char response[MAX_PAYLOAD_SIZE + 1];
    size_t length;
    uint8_t opcode;
} InboxRequest;

static void fetch_inbox(GTask *task, gpointer source, gpointer data, GCancellable *cancel) {
    (void)source;
    (void)cancel;
    InboxRequest *request = data;
    Inbox *inbox = request->inbox;
    const char *fields[] = {inbox->token, request->through};
    int rc = client_session_request(inbox->ui->client_sess, REQ_NOTIFICATIONS, fields,
        request->through[0] ? 2 : 1, &request->opcode, request->response,
        sizeof(request->response), &request->length);
    g_task_return_boolean(task, rc == 0 && request->opcode == RES_NOTIFICATIONS);
}

static gboolean poll_inbox(gpointer data);

static gboolean draw_bell(GtkWidget *area, cairo_t *cr, gpointer data) {
    (void)data;
    GdkRGBA color;
    GtkStyleContext *style = gtk_widget_get_style_context(area);
    gtk_style_context_get_color(style, gtk_style_context_get_state(style), &color);
    gdk_cairo_set_source_rgba(cr, &color);
    cairo_translate(cr, (gtk_widget_get_allocated_width(area) - 24) / 2.0,
                        (gtk_widget_get_allocated_height(area) - 24) / 2.0);
    cairo_set_line_width(cr, 1.8);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_move_to(cr, 12, 2);
    cairo_line_to(cr, 12, 4);
    cairo_move_to(cr, 3.5, 17);
    cairo_curve_to(cr, 6, 14, 6, 13, 6, 10);
    cairo_arc(cr, 12, 10, 6, G_PI, 2 * G_PI);
    cairo_curve_to(cr, 18, 13, 18, 14, 20.5, 17);
    cairo_close_path(cr);
    cairo_move_to(cr, 10, 20);
    cairo_curve_to(cr, 11, 22, 13, 22, 14, 20);
    cairo_stroke(cr);
    return FALSE;
}

static GtkWidget *inbox_label(const char *text, const char *style) {
    GtkWidget *label = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_line_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_style_context_add_class(gtk_widget_get_style_context(label), style);
    return label;
}

static void render_inbox(Inbox *inbox, const char **fields, size_t count) {
    guint64 unread = count ? g_ascii_strtoull(fields[3], NULL, 10) : 0;
    g_autofree char *hint = unread ? g_strdup_printf("%s thông báo chưa đọc", fields[3]) : g_strdup("Thông báo");
    gtk_widget_set_tooltip_text(inbox->button, hint);
    atk_object_set_name(gtk_widget_get_accessible(inbox->button), hint);
    gtk_label_set_text(GTK_LABEL(inbox->badge), unread > 99 ? "99+" : unread ? fields[3] : "");
    gtk_widget_set_visible(inbox->badge, unread > 0);

    const char *newest = count ? fields[0] : "";
    if (inbox->loaded && !strcmp(newest, inbox->newest)) return;
    inbox->loaded = TRUE;
    g_strlcpy(inbox->newest, newest, sizeof(inbox->newest));
    ui_clear_box(inbox->list);
    if (!count) gtk_container_add(GTK_CONTAINER(inbox->list), inbox_label("Chưa có thông báo.", "inbox-row"));
    for (size_t i = 0; i < count; i += 4) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
        GtkStyleContext *style = gtk_widget_get_style_context(row);
        gtk_style_context_add_class(style, "inbox-row");
        if (i / 4 < unread) gtk_style_context_add_class(style, "unread");
        gtk_container_add(GTK_CONTAINER(row), inbox_label(fields[i+2], "inbox-message"));
        gtk_container_add(GTK_CONTAINER(row), inbox_label(fields[i+1], "inbox-time"));
        gtk_container_add(GTK_CONTAINER(inbox->list), row);
    }
    gtk_widget_show_all(inbox->list);
}

static void inbox_done(GObject *source, GAsyncResult *result, gpointer data) {
    (void)source;
    Inbox *inbox = data;
    InboxRequest *request = g_task_get_task_data(G_TASK(result));
    inbox->busy = FALSE;
    if (inbox->closed) {
        release_ui(inbox->ui);
        g_free(inbox);
        return;
    }
    char scratch[MAX_PAYLOAD_SIZE + 1];
    const char *fields[80];
    size_t count = 0;
    if (!g_task_propagate_boolean(G_TASK(result), NULL) ||
        (request->length && protocol_unpack_fields((const uint8_t *)request->response, request->length, scratch,
                               sizeof(scratch), fields, G_N_ELEMENTS(fields), &count)) || count % 4) {
        gtk_widget_set_tooltip_text(inbox->button, "Không tải được thông báo");
        if (!inbox->loaded) {
            ui_clear_box(inbox->list);
            gtk_container_add(GTK_CONTAINER(inbox->list), inbox_label("Chưa tải được thông báo. Đang thử lại…", "inbox-row"));
            gtk_widget_show_all(inbox->list);
        }
        return;
    }
    render_inbox(inbox, fields, count);
    if (count && strcmp(fields[3], "0") && gtk_widget_get_visible(inbox->popover))
        poll_inbox(inbox);
}

static gboolean poll_inbox(gpointer data) {
    Inbox *inbox = data;
    if (inbox->busy || inbox->paused) return G_SOURCE_CONTINUE;
    InboxRequest *request = g_new0(InboxRequest, 1);
    request->inbox = inbox;
    if (gtk_widget_get_visible(inbox->popover) && *gtk_label_get_text(GTK_LABEL(inbox->badge)))
        g_strlcpy(request->through, inbox->newest, sizeof(request->through));
    inbox->busy = TRUE;
    GTask *task = g_task_new(NULL, NULL, inbox_done, inbox);
    g_task_set_task_data(task, request, g_free);
    g_task_run_in_thread(task, fetch_inbox);
    g_object_unref(task);
    return G_SOURCE_CONTINUE;
}

static void refresh_inbox_on_return(GtkWidget *button, GParamSpec *prop, gpointer data) {
    (void)prop;
    Inbox *inbox = g_object_get_data(G_OBJECT(data), "inbox");
    if (!inbox) return;
    inbox->paused = !gtk_widget_get_sensitive(button);
    if (!inbox->paused) poll_inbox(inbox);
}

static void open_inbox(GtkButton *button, gpointer data) {
    (void)button;
    Inbox *inbox = data;
    gtk_popover_popup(GTK_POPOVER(inbox->popover));
    poll_inbox(inbox);
}

static void dismiss_inbox(GtkPopover *popover, gpointer data) {
    (void)popover;
    Inbox *inbox = data;
    if (!*gtk_label_get_text(GTK_LABEL(inbox->badge))) {
        GList *rows = gtk_container_get_children(GTK_CONTAINER(inbox->list));
        for (GList *row = rows; row; row = row->next)
            gtk_style_context_remove_class(gtk_widget_get_style_context(row->data), "unread");
        g_list_free(rows);
    }
}

static void close_inbox(GtkWidget *widget, gpointer data) {
    Inbox *inbox = data;
    g_object_set_data(G_OBJECT(widget), "inbox", NULL);
    g_signal_handlers_disconnect_by_data(inbox->popover, inbox);
    inbox->closed = TRUE;
    g_source_remove(inbox->timer);
    if (!inbox->busy) {
        release_ui(inbox->ui);
        g_free(inbox);
    }
}

static GtkWidget *notification_button(LoginUi *ui, GtkWidget *logout) {
    Inbox *inbox = g_new0(Inbox, 1);
    inbox->ui = ui;
    inbox->paused = !gtk_widget_get_sensitive(logout);
    g_atomic_int_inc(&ui->refs);
    g_strlcpy(inbox->token, ui->client_sess->token, sizeof(inbox->token));
    inbox->button = gtk_button_new();
    g_object_set_data(G_OBJECT(inbox->button), "inbox", inbox);
    gtk_widget_set_name(inbox->button, "notifications");
    gtk_widget_set_tooltip_text(inbox->button, "Thông báo");
    GtkWidget *overlay = gtk_overlay_new();
    gtk_container_add(GTK_CONTAINER(inbox->button), overlay);
    GtkWidget *bell = gtk_drawing_area_new();
    gtk_widget_set_size_request(bell, 42, 34);
    g_signal_connect(bell, "draw", G_CALLBACK(draw_bell), NULL);
    gtk_container_add(GTK_CONTAINER(overlay), bell);
    inbox->badge = gtk_label_new("");
    gtk_widget_set_name(inbox->badge, "notification-count");
    gtk_widget_set_no_show_all(inbox->badge, TRUE);
    gtk_widget_set_halign(inbox->badge, GTK_ALIGN_END);
    gtk_widget_set_valign(inbox->badge, GTK_ALIGN_START);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), inbox->badge);
    gtk_overlay_set_overlay_pass_through(GTK_OVERLAY(overlay), inbox->badge, TRUE);
    inbox->popover = gtk_popover_new(inbox->button);
    g_object_set_data(G_OBJECT(inbox->button), "inbox-popover", inbox->popover);
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 320);
    gtk_widget_set_size_request(scroll, 360, -1);
    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(panel, "inbox-panel");
    gtk_container_add(GTK_CONTAINER(panel), inbox_label("Thông báo", "inbox-title"));
    inbox->list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(inbox->list), inbox_label("Đang tải…", "inbox-row"));
    gtk_container_add(GTK_CONTAINER(scroll), inbox->list);
    gtk_box_pack_start(GTK_BOX(panel), scroll, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(inbox->popover), panel);
    gtk_widget_show_all(panel);
    g_signal_connect(inbox->popover, "closed", G_CALLBACK(dismiss_inbox), inbox);
    g_signal_connect(inbox->button, "clicked", G_CALLBACK(open_inbox), inbox);
    g_signal_connect(inbox->button, "destroy", G_CALLBACK(close_inbox), inbox);
    g_signal_connect_object(logout, "notify::sensitive", G_CALLBACK(refresh_inbox_on_return),
                            inbox->button, 0);
    inbox->timer = g_timeout_add_seconds(UI_REFRESH_SECONDS, poll_inbox, inbox);
    poll_inbox(inbox);
    return inbox->button;
}

static void show_live_session_with_logout(LoginUi *ui) {
    if (!ui || !ui->client_sess || !ui->flow) return;
    if (ui->session_page) {
        gtk_widget_destroy(ui->session_page);
        ui->session_page = NULL;
    }
    const char *error = NULL;
    gboolean resume = ui->client_sess->resume_room[0] != '\0';
    GPtrArray *rooms = resume ? NULL : ui_room_list(GTK_WIDGET(ui->flow), ui->client_sess, &error);
    if (!rooms) rooms = g_ptr_array_new();
    if (ui->closed) {
        g_ptr_array_unref(rooms);
        return;
    }
    GtkWidget *dashboard = NULL;
    switch (ui->client_sess->role) {
    case ROLE_ADMIN:
        dashboard = ui_admin_live_create(ui->client_sess, rooms);
        break;
    case ROLE_TEACHER:
        dashboard = ui_teacher_live_create(ui->client_sess, rooms);
        break;
    case ROLE_STUDENT: {
        g_auto(GStrv) history = NULL;
        const char *history_error = resume ? NULL : ui_query(GTK_WIDGET(ui->flow), ui->client_sess,
            REQ_VIEW_HISTORY, RES_VIEW_HISTORY, NULL, 0, &history);
        if (ui->closed) {
            g_ptr_array_unref(rooms);
            return;
        }
        dashboard = ui_student_live_create(ui->client_sess, rooms, history, history_error);
        break;
    }
    default:
        g_ptr_array_unref(rooms);
        return;
    }
    g_ptr_array_unref(rooms);

    ui->session_page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(bar), 8);
    char *banner = g_strdup_printf("%s · %s", ui->client_sess->full_name, ui->client_sess->username);
    gtk_box_pack_start(GTK_BOX(bar), gtk_label_new(banner), FALSE, FALSE, 4);
    g_free(banner);
    if (error) gtk_box_pack_start(GTK_BOX(bar), gtk_label_new(error), TRUE, TRUE, 4);
    GtkWidget *logout = gtk_button_new_with_label("Đăng xuất");
    gtk_widget_set_name(logout, "live-logout");
    g_object_set_data(G_OBJECT(dashboard), "live-logout", logout);
    if (resume) gtk_widget_set_sensitive(logout, FALSE);
    g_signal_connect(logout, "clicked", G_CALLBACK(on_live_logout_clicked), ui);
    gtk_box_pack_end(GTK_BOX(bar), logout, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bar), notification_button(ui, logout), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ui->session_page), bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ui->session_page), dashboard, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(ui->flow), ui->session_page);
    gtk_widget_show_all(ui->session_page);
    gtk_stack_set_visible_child(ui->flow, ui->session_page);
}

typedef struct {
    LoginUi *ui;
    GtkWidget *dialog;
    GtkLabel *status;
    GtkWidget *accept_btn;
    gboolean *in_flight;
    gboolean *dialog_closed;
    char *old_pwd;
    char *new_pwd;
    uint8_t res_opcode;
    char res_payload[512];
    size_t res_len;
    int net_rc;
} LiveChangePwdJob;

static void free_live_change_pwd_job(gpointer data) {
    LiveChangePwdJob *job = data;
    release_ui(job->ui);
    if (job->old_pwd) {
        memset(job->old_pwd, 0, strlen(job->old_pwd));
        g_free(job->old_pwd);
    }
    if (job->new_pwd) {
        memset(job->new_pwd, 0, strlen(job->new_pwd));
        g_free(job->new_pwd);
    }
    g_free(job);
}

static gboolean finish_live_change_pwd(gpointer data) {
    LiveChangePwdJob *job = data;
    if (job->ui->closed || *job->dialog_closed) return G_SOURCE_REMOVE;
    *job->in_flight = FALSE;
    gtk_widget_set_sensitive(job->accept_btn, TRUE);
    if (job->net_rc != 0) {
        gtk_label_set_text(job->status, "Mất kết nối máy chủ khi đổi mật khẩu.");
        return G_SOURCE_REMOVE;
    }
    char scratch[256];
    const char *f[2];
    size_t n = 0;
    if (job->res_opcode == RES_CHANGE_PWD &&
        protocol_unpack_fields((const uint8_t *)job->res_payload, job->res_len,
                               scratch, sizeof(scratch), f, 2, &n) == 0 &&
        n >= 2 && !g_strcmp0(f[0], "0")) {
        job->ui->client_sess->must_change_pwd = 0;
        gtk_dialog_response(GTK_DIALOG(job->dialog), GTK_RESPONSE_ACCEPT);
    } else if (job->res_opcode == RES_CHANGE_PWD && n >= 2 && !g_strcmp0(f[1], "PASSWORD_UNCHANGED")) {
        gtk_label_set_text(job->status, "Hãy chọn mật khẩu mới khác mật khẩu tạm.");
    } else {
        gtk_label_set_text(job->status, "Không đổi được mật khẩu tạm. Kiểm tra lại dữ liệu.");
    }
    return G_SOURCE_REMOVE;
}

static void *live_change_pwd_worker(void *data) {
    LiveChangePwdJob *job = data;
    const char *fields[] = {job->ui->client_sess->token, job->old_pwd, job->new_pwd};
    job->net_rc = client_session_request(job->ui->client_sess, REQ_CHANGE_PWD, fields, 3,
                                         &job->res_opcode, job->res_payload,
                                         sizeof(job->res_payload), &job->res_len);
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, finish_live_change_pwd, job, free_live_change_pwd_job);
    return NULL;
}

static gboolean prompt_live_change_password(GtkWidget *parent, LoginUi *ui, const char *old_password) {
    UiForm form = ui_form_create(parent, "Đổi mật khẩu tạm", "Đổi mật khẩu");
    GtkEntry *password = ui_form_entry(&form, "Mật khẩu mới", NULL, 128);
    GtkEntry *confirm = ui_form_entry(&form, "Nhập lại mật khẩu", NULL, 128);
    mark_password_field(password);
    mark_password_field(confirm);
    gtk_label_set_text(form.status, "Tài khoản sử dụng mật khẩu tạm cần đổi mật khẩu mới để tiếp tục.");
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));

    GtkWidget *accept_btn = gtk_dialog_get_widget_for_response(GTK_DIALOG(form.dialog), GTK_RESPONSE_ACCEPT);
    gboolean changed = FALSE;
    gboolean in_flight = FALSE;
    gboolean dialog_closed = FALSE;
    while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
        if (ui->client_sess->must_change_pwd == 0) {
            changed = TRUE;
            break;
        }
        if (in_flight) continue;
        const char *val = gtk_entry_get_text(password);
        if (g_utf8_strlen(val, -1) < 8 || g_utf8_strlen(val, -1) > 128) {
            gtk_label_set_text(form.status, "Mật khẩu mới phải dài 8–128 ký tự.");
            continue;
        }
        if (strcmp(val, gtk_entry_get_text(confirm)) != 0) {
            gtk_label_set_text(form.status, "Hai mật khẩu chưa khớp.");
            continue;
        }
        if (strcmp(val, old_password) == 0) {
            gtk_label_set_text(form.status, "Hãy chọn mật khẩu khác mật khẩu tạm.");
            continue;
        }
        LiveChangePwdJob *job = g_new0(LiveChangePwdJob, 1);
        job->ui = ui;
        job->dialog = form.dialog;
        job->status = form.status;
        job->accept_btn = accept_btn;
        job->in_flight = &in_flight;
        job->dialog_closed = &dialog_closed;
        job->old_pwd = g_strdup(old_password);
        job->new_pwd = g_strdup(val);
        g_atomic_int_inc(&ui->refs);
        in_flight = TRUE;
        gtk_widget_set_sensitive(accept_btn, FALSE);
        gtk_label_set_text(form.status, "Đang cập nhật mật khẩu mới...");
        pthread_t worker;
        if (pthread_create(&worker, NULL, live_change_pwd_worker, job) != 0) {
            in_flight = FALSE;
            gtk_widget_set_sensitive(accept_btn, TRUE);
            gtk_label_set_text(form.status, "Không tạo được luồng mạng.");
            free_live_change_pwd_job(job);
            continue;
        }
        pthread_detach(worker);
    }
    dialog_closed = TRUE;
    gtk_widget_destroy(form.dialog);
    return changed;
}

typedef struct {
    AuthForm *form;
    LoginUi *ui;
    gboolean registration;
    char *host;
    unsigned short port;
    char *username;
    char *password;
    char *full_name;
    uint8_t res_opcode;
    char res_payload[2048];
    size_t res_len;
    int net_rc;
} LiveAuthJob;

static void free_live_auth_job(gpointer data) {
    LiveAuthJob *job = data;
    release_ui(job->ui);
    g_free(job->host);
    g_free(job->username);
    if (job->password) {
        memset(job->password, 0, strlen(job->password));
        g_free(job->password);
    }
    g_free(job->full_name);
    g_free(job);
}

static gboolean finish_live_auth_job(gpointer data) {
    LiveAuthJob *job = data;
    LoginUi *ui = job->ui;
    AuthForm *form = job->form;
    if (ui->closed) return G_SOURCE_REMOVE;
    gtk_widget_set_sensitive(form->submit, TRUE);

    if (job->net_rc != 0) {
        auth_status(form, "Không kết nối được máy chủ. Kiểm tra IPv4, cổng TCP và server.");
        return G_SOURCE_REMOVE;
    }
    if (job->res_opcode == RES_ERROR) {
        if (!g_strcmp0(job->res_payload, "ROOM_BUSY_OR_EMPTY"))
            auth_status(form, "Phòng đang bắt đầu. Vui lòng đăng nhập lại sau ít giây.");
        else if (!g_strcmp0(job->res_payload, "DB_DISABLED"))
            auth_status(form, "Máy chủ đang chạy chế độ --no-db (chưa bật Supabase).");
        else if (!g_strcmp0(job->res_payload, "INVALID_PAYLOAD"))
            auth_status(form, "Dữ liệu gửi lên không hợp lệ.");
        else
            auth_status(form, job->res_payload[0] ? job->res_payload : "Lỗi máy chủ.");
        return G_SOURCE_REMOVE;
    }

    char scratch[1024];
    const char *f[6];
    size_t n = 0;
    if (protocol_unpack_fields((const uint8_t *)job->res_payload, job->res_len,
                               scratch, sizeof(scratch), f, 6, &n) != 0 || n < 2) {
        auth_status(form, "Phản hồi máy chủ không đúng định dạng.");
        return G_SOURCE_REMOVE;
    }

    if (job->registration) {
        if (job->res_opcode == RES_REGISTER && !g_strcmp0(f[0], "0")) {
            GtkStack *pages = GTK_STACK(gtk_widget_get_ancestor(form->form, GTK_TYPE_STACK));
            AuthForm *login = g_object_get_data(G_OBJECT(gtk_stack_get_child_by_name(pages, "login")), "auth-form");
            gtk_entry_set_text(GTK_ENTRY(login->username), job->username);
            gtk_entry_set_text(GTK_ENTRY(form->password), "");
            gtk_entry_set_text(GTK_ENTRY(form->confirm), "");
            auth_status(login, "Đăng ký tài khoản sinh viên thành công! Nhập mật khẩu để đăng nhập.");
            gtk_stack_set_visible_child_name(pages, "login");
        } else if (!g_strcmp0(f[0], "1")) {
            auth_status(form, "Tên đăng nhập đã tồn tại. Vui lòng chọn tên khác.");
        } else {
            auth_status(form, "Đăng ký thất bại. Kiểm tra lại dữ liệu đầu vào.");
        }
        return G_SOURCE_REMOVE;
    }

    /* Kết quả đăng nhập (RES_LOGIN): 0 | token | role | must_change_pwd | full_name */
    if (job->res_opcode == RES_LOGIN && !g_strcmp0(f[0], "0") && (n == 5 || n == 6)) {
        g_strlcpy(ui->client_sess->resume_room, n == 6 ? f[5] : "", sizeof(ui->client_sess->resume_room));
        snprintf(ui->client_sess->token, sizeof(ui->client_sess->token), "%s", f[1]);
        snprintf(ui->client_sess->username, sizeof(ui->client_sess->username), "%s", job->username);
        snprintf(ui->client_sess->full_name, sizeof(ui->client_sess->full_name), "%s", f[4]);
        ui->client_sess->role = (UserRole)atoi(f[2]);
        ui->client_sess->must_change_pwd = atoi(f[3]) ? 1 : 0;
        gtk_entry_set_text(GTK_ENTRY(form->password), "");

        if (ui->client_sess->must_change_pwd &&
            !prompt_live_change_password(form->form, ui, job->password)) {
            client_session_logout(ui->client_sess);
            auth_status(form, "Cần đổi mật khẩu tạm để tiếp tục.");
            return G_SOURCE_REMOVE;
        }
        auth_status(form, "");
        char nav_detail[96];
        snprintf(nav_detail, sizeof(nav_detail), "user=%s role=%d", ui->client_sess->username, (int)ui->client_sess->role);
        client_log("OPEN_DASHBOARD", "OK", nav_detail);
        show_live_session_with_logout(ui);
    } else if (!g_strcmp0(f[0], "2")) {
        gtk_entry_set_text(GTK_ENTRY(form->password), "");
        auth_status(form, "Tài khoản đang bị khóa hoặc chờ duyệt. Liên hệ quản trị viên.");
    } else {
        gtk_entry_set_text(GTK_ENTRY(form->password), "");
        auth_status(form, "Tên đăng nhập hoặc mật khẩu không đúng.");
    }
    return G_SOURCE_REMOVE;
}

static void *live_auth_worker(void *data) {
    LiveAuthJob *job = data;
    LoginUi *ui = job->ui;
    client_session_disconnect(ui->client_sess);
    snprintf(ui->client_sess->host, sizeof(ui->client_sess->host), "%s", job->host);
    ui->client_sess->port = job->port;

    if (job->registration) {
        const char *fields[] = {job->username, job->password, job->full_name};
        job->net_rc = client_session_request(ui->client_sess, REQ_REGISTER, fields, 3,
                                             &job->res_opcode, job->res_payload,
                                             sizeof(job->res_payload), &job->res_len);
        /* Sau đăng ký chỉ giữ kết nối sạch để người dùng đăng nhập. */
        client_session_disconnect(ui->client_sess);
    } else {
        const char *fields[] = {job->username, job->password};
        job->net_rc = client_session_request(ui->client_sess, REQ_LOGIN, fields, 2,
                                             &job->res_opcode, job->res_payload,
                                             sizeof(job->res_payload), &job->res_len);
    }
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, finish_live_auth_job, job, free_live_auth_job);
    return NULL;
}

static void on_auth_submit(GtkWidget *widget, gpointer data) {
    (void)widget;
    AuthForm *form = data;
    const char *username = gtk_entry_get_text(GTK_ENTRY(form->username));
    const char *password = gtk_entry_get_text(GTK_ENTRY(form->password));
    if (!ui_username_valid(username)) {
        auth_status(form, "Tên đăng nhập phải có 3–32 ký tự A–Z, a–z, chữ số, dấu chấm, gạch dưới hoặc gạch ngang.");
        return;
    }
    if (g_utf8_strlen(password, -1) < 8 || g_utf8_strlen(password, -1) > 128) {
        auth_status(form, "Mật khẩu phải dài 8–128 ký tự.");
        return;
    }
    if (form->registration) {
        const char *name = gtk_entry_get_text(GTK_ENTRY(form->full_name));
        if (!name[strspn(name, " \t\r\n")]) {
            auth_status(form, "Nhập họ và tên.");
            return;
        }
        if (strcmp(password, gtk_entry_get_text(GTK_ENTRY(form->confirm)))) {
            auth_status(form, "Hai mật khẩu chưa khớp.");
            return;
        }
        if (form->preview) {
            if (g_hash_table_contains(form->preview->accounts, username)) {
                auth_status(form, "Tên đăng nhập đã được dùng trong bản xem trước.");
                return;
            }
            add_preview_account(form->preview, username, name, password, ROLE_STUDENT, FALSE);
            GtkStack *pages = GTK_STACK(gtk_widget_get_ancestor(form->form, GTK_TYPE_STACK));
            AuthForm *login = g_object_get_data(G_OBJECT(gtk_stack_get_child_by_name(pages, "login")), "auth-form");
            gtk_entry_set_text(GTK_ENTRY(login->username), username);
            gtk_entry_set_text(GTK_ENTRY(form->password), "");
            gtk_entry_set_text(GTK_ENTRY(form->confirm), "");
            auth_status(login, "Đã tạo tài khoản sinh viên mẫu. Nhập mật khẩu để đăng nhập.");
            gtk_stack_set_visible_child_name(pages, "login");
            return;
        }
    }
    if (!form->preview) {
        LoginUi *ui = form->login_ui;
        unsigned short port = 0;
        if (protocol_parse_port(gtk_entry_get_text(GTK_ENTRY(ui->port)), &port)) {
            auth_status(form, "Cổng TCP máy chủ phải nằm trong khoảng 1–65535.");
            return;
        }
        const char *host = gtk_entry_get_text(GTK_ENTRY(ui->host));
        struct in_addr address;
        if (inet_pton(AF_INET, host, &address) != 1) {
            auth_status(form, "Nhập địa chỉ IPv4 máy chủ hợp lệ.");
            return;
        }
        LiveAuthJob *job = g_new0(LiveAuthJob, 1);
        job->form = form;
        job->ui = ui;
        job->registration = form->registration;
        job->host = g_strdup(host);
        job->port = port;
        job->username = g_strdup(username);
        job->password = g_strdup(password);
        if (form->registration) {
            job->full_name = g_strdup(gtk_entry_get_text(GTK_ENTRY(form->full_name)));
            g_strstrip(job->full_name);
        }
        g_atomic_int_inc(&ui->refs);
        gtk_widget_set_sensitive(form->submit, FALSE);
        auth_status(form, form->registration ? "Đang gửi đăng ký tới máy chủ..." : "Đang xác thực...");
        pthread_t worker;
        if (pthread_create(&worker, NULL, live_auth_worker, job) != 0) {
            gtk_widget_set_sensitive(form->submit, TRUE);
            auth_status(form, "Không thể khởi tạo luồng mạng.");
            free_live_auth_job(job);
        } else {
            pthread_detach(worker);
        }
        return;
    }
    PreviewAccount *account = g_hash_table_lookup(form->preview->accounts, username);
    char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, password, -1);
    gboolean authenticated = account && !strcmp(hash, account->password_hash);
    g_free(hash);
    gtk_entry_set_text(GTK_ENTRY(form->password), "");
    if (!authenticated) {
        auth_status(form, "Tên đăng nhập hoặc mật khẩu không đúng.");
        return;
    }
    if (account->temporary && !change_temporary_password(form->form, account)) {
        auth_status(form, "Cần đổi mật khẩu tạm để tiếp tục.");
        return;
    }
    auth_status(form, "");
    show_preview_session(form->preview, account);
}

static GtkWidget *create_auth_form(gboolean registration, AuthPreview *preview, LoginUi *login_ui) {
    GtkWidget *form = gtk_box_new(GTK_ORIENTATION_VERTICAL, 13);
    AuthForm *auth = g_new0(AuthForm, 1);
    auth->form = form;
    auth->registration = registration;
    auth->preview = preview;
    auth->login_ui = login_ui;
    GtkWidget *first_field = NULL;
    if (registration) {
        first_field = add_field(GTK_BOX(form), "register-full-name", "Họ và tên");
        auth->full_name = first_field;
        gtk_entry_set_max_length(GTK_ENTRY(first_field), 100);
    }
    GtkWidget *username = add_field(GTK_BOX(form),
                                    registration ? "register-username" : "login-username", "Tên đăng nhập");
    g_signal_connect(first_field ? first_field : username, "map", G_CALLBACK(on_first_field_map), NULL);
    gtk_entry_set_max_length(GTK_ENTRY(username), 32);
    GtkWidget *password = add_field(GTK_BOX(form),
                                    registration ? "register-password" : "login-password", "Mật khẩu");
    mark_password_field(GTK_ENTRY(password));
    gtk_entry_set_placeholder_text(GTK_ENTRY(password), "8–128 ký tự");
    gtk_entry_set_max_length(GTK_ENTRY(password), 128);
    auth->username = username;
    auth->password = password;
    if (registration) {
        auth->confirm = add_field(GTK_BOX(form), "register-confirm", "Nhập lại mật khẩu");
        mark_password_field(GTK_ENTRY(auth->confirm));
        gtk_entry_set_max_length(GTK_ENTRY(auth->confirm), 128);
        g_signal_connect(auth->confirm, "activate", G_CALLBACK(on_auth_submit), auth);
    } else {
        g_signal_connect(password, "activate", G_CALLBACK(on_auth_submit), auth);
    }

    GtkWidget *show_password = gtk_check_button_new_with_label("Hiện mật khẩu");
    g_signal_connect_object(show_password, "toggled", G_CALLBACK(on_show_password), password, 0);
    if (auth->confirm)
        g_signal_connect_object(show_password, "toggled", G_CALLBACK(on_show_password), auth->confirm, 0);
    gtk_box_pack_start(GTK_BOX(form), show_password, FALSE, FALSE, 0);

    GtkWidget *submit = gtk_button_new_with_label(registration ? "Tạo tài khoản sinh viên" : "Đăng nhập");
    auth->submit = submit;
    gtk_style_context_add_class(gtk_widget_get_style_context(submit), "auth-action");
    gtk_style_context_add_class(gtk_widget_get_style_context(submit), GTK_STYLE_CLASS_SUGGESTED_ACTION);
    gtk_widget_set_name(submit, registration ? "auth-register-submit" : "auth-login-submit");
    g_signal_connect(submit, "clicked", G_CALLBACK(on_auth_submit), auth);
    gtk_box_pack_start(GTK_BOX(form), submit, FALSE, FALSE, 0);
    GtkWidget *status = styled_label("", "muted");
    gtk_widget_set_name(status, registration ? "register-status" : "login-status");
    gtk_label_set_line_wrap(GTK_LABEL(status), TRUE);
    auth->status = status;
    gtk_box_pack_start(GTK_BOX(form), status, FALSE, FALSE, 0);
    g_object_set_data_full(G_OBJECT(form), "auth-form", auth, g_free);
    return form;
}

static GtkWidget *create_auth_panel(AuthPreview *preview, LoginUi *login_ui) {
    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 20);
    gtk_widget_set_size_request(panel, 310, -1);
    gtk_style_context_add_class(gtk_widget_get_style_context(panel), "auth-card");

    GtkWidget *stack = gtk_stack_new();
    gtk_widget_set_name(stack, "auth-pages");
    gtk_stack_add_titled(GTK_STACK(stack), create_auth_form(FALSE, preview, login_ui), "login", "Đăng nhập");
    gtk_stack_add_titled(GTK_STACK(stack), create_auth_form(TRUE, preview, login_ui), "register", "Đăng ký");

    GtkWidget *switcher = gtk_stack_switcher_new();
    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(switcher), GTK_STACK(stack));
    gtk_widget_set_halign(switcher, GTK_ALIGN_START);
    gtk_style_context_add_class(gtk_widget_get_style_context(switcher), "mode-switcher");
    gtk_box_pack_start(GTK_BOX(panel), switcher, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(panel), stack, FALSE, FALSE, 0);
    return panel;
}

static GtkWidget *create_login(const char *host, unsigned short port, AuthPreview *preview) {
    LoginUi *ui = g_new0(LoginUi, 1);
    ui->refs = 1;
    if (!preview) {
        ui->client_sess = client_session_new(host, port);
        if (!ui->client_sess) g_error("Không đủ bộ nhớ để tạo phiên.");
    }

    GtkWidget *layout = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_name(layout, "netquiz-login");
    GtkWidget *side;
    if (preview) {
        side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
        gtk_widget_set_size_request(side, 294, -1);
        gtk_style_context_add_class(gtk_widget_get_style_context(side), "connection-panel");
        gtk_box_pack_start(GTK_BOX(side), styled_label("NetQuiz", "brand"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(side), styled_label("Bản xem trước · Tài khoản mẫu", "section-title"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(side), styled_label("student01 · Sinh viên\nteacher01 · Giảng viên\nadmin01 · Quản trị viên", "muted"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(side), styled_label("Mật khẩu mẫu  NetQuiz123!", "muted"), FALSE, FALSE, 0);
        GtkWidget *note = styled_label("admin01 yêu cầu đổi mật khẩu ở lần đăng nhập đầu.", "muted");
        gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
        gtk_box_pack_start(GTK_BOX(side), note, FALSE, FALSE, 0);
    } else {
        side = create_connection_panel(ui, host, port);
    }
    gtk_box_pack_start(GTK_BOX(layout), side, FALSE, FALSE, 0);
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_set_border_width(GTK_CONTAINER(content), 32);
    GtkWidget *auth_panel = create_auth_panel(preview, ui);
    gtk_widget_set_valign(auth_panel, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(content), auth_panel, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(layout), content, TRUE, TRUE, 0);
    g_signal_connect(layout, "destroy", G_CALLBACK(on_destroy), ui);

    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider, login_css, -1, NULL);
    gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(layout),
                                              GTK_STYLE_PROVIDER(provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);

    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(scroll), layout);
    if (preview) return scroll;

    ui->flow = GTK_STACK(gtk_stack_new());
    ui->login_page = scroll;
    gtk_stack_add_named(ui->flow, scroll, "login");
    return GTK_WIDGET(ui->flow);
}

GtkWidget *ui_login_create(const char *host, unsigned short port) {
    if (host) return create_login(host, port, NULL);
    g_autofree char *file = g_build_filename(g_get_user_config_dir(), "netquiz", "server.ini", NULL);
    g_autoptr(GKeyFile) config = g_key_file_new();
    if (g_key_file_load_from_file(config, file, G_KEY_FILE_NONE, NULL)) {
        g_autofree char *ip = g_key_file_get_string(config, "server", "ip", NULL);
        int saved_port = g_key_file_get_integer(config, "server", "port", NULL);
        struct in_addr address;
        if (ip && inet_pton(AF_INET, ip, &address) == 1 && saved_port > 0 && saved_port <= 65535)
            return create_login(ip, (unsigned short)saved_port, NULL);
    }
    return create_login("127.0.0.1", 8888, NULL);
}

static void free_auth_preview(gpointer data) {
    AuthPreview *preview = data;
    g_hash_table_unref(preview->accounts);
    g_free(preview);
}

GtkWidget *ui_auth_preview_create(void) {
    AuthPreview *preview = g_new0(AuthPreview, 1);
    preview->accounts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, free_account);
    add_preview_account(preview, "student01", "Sinh viên mẫu", "NetQuiz123!", ROLE_STUDENT, FALSE);
    add_preview_account(preview, "teacher01", "Giảng viên mẫu", "NetQuiz123!", ROLE_TEACHER, FALSE);
    add_preview_account(preview, "admin01", "Quản trị viên mẫu", "NetQuiz123!", ROLE_ADMIN, TRUE);
    preview->flow = GTK_STACK(gtk_stack_new());
    preview->login = create_login(NULL, 0, preview);
    gtk_stack_add_named(preview->flow, preview->login, "login");
    g_object_set_data_full(G_OBJECT(preview->flow), "auth-preview", preview, free_auth_preview);
    return GTK_WIDGET(preview->flow);
}
