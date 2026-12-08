#include "ui_manager.h"
#include "client_network.h"
#include "ui_forms.h"
#include <arpa/inet.h>
#include <pthread.h>
#include <string.h>

static const char login_css[] =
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
    if (g_atomic_int_dec_and_test(&ui->refs)) g_free(ui);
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
    GtkWidget *form, *password, *confirm, *username, *full_name, *status;
    gboolean registration;
    AuthPreview *preview;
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
        if (strlen(value) < 8 || strlen(value) > 128) {
            gtk_label_set_text(form.status, "Mật khẩu phải dài 8–128 byte.");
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

static void on_auth_submit(GtkWidget *widget, gpointer data) {
    (void)widget;
    AuthForm *form = data;
    const char *username = gtk_entry_get_text(GTK_ENTRY(form->username));
    const char *password = gtk_entry_get_text(GTK_ENTRY(form->password));
    if (!ui_username_valid(username)) {
        auth_status(form, "Tên đăng nhập phải có 3–32 ký tự A–Z, a–z, chữ số, dấu chấm, gạch dưới hoặc gạch ngang.");
        return;
    }
    if (strlen(password) < 8 || strlen(password) > 128) {
        auth_status(form, "Mật khẩu phải dài 8–128 byte.");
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
        auth_status(form, "Máy chủ chưa hỗ trợ xác thực. Bạn có thể thử các biểu mẫu trong chế độ xem trước.");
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

static GtkWidget *create_auth_form(gboolean registration, AuthPreview *preview) {
    GtkWidget *form = gtk_box_new(GTK_ORIENTATION_VERTICAL, 13);
    AuthForm *auth = g_new0(AuthForm, 1);
    auth->form = form;
    auth->registration = registration;
    auth->preview = preview;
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
    gtk_style_context_add_class(gtk_widget_get_style_context(submit), "auth-action");
    gtk_style_context_add_class(gtk_widget_get_style_context(submit), GTK_STYLE_CLASS_SUGGESTED_ACTION);
    gtk_widget_set_name(submit, registration ? "auth-register-submit" : "auth-login-submit");
    g_signal_connect(submit, "clicked", G_CALLBACK(on_auth_submit), auth);
    gtk_box_pack_start(GTK_BOX(form), submit, FALSE, FALSE, 0);
    GtkWidget *status = styled_label(preview ? "" : "Xác thực máy chủ đang được tích hợp.", "muted");
    gtk_widget_set_name(status, registration ? "register-status" : "login-status");
    gtk_label_set_line_wrap(GTK_LABEL(status), TRUE);
    auth->status = status;
    gtk_box_pack_start(GTK_BOX(form), status, FALSE, FALSE, 0);
    g_object_set_data_full(G_OBJECT(form), "auth-form", auth, g_free);
    return form;
}

static GtkWidget *create_auth_panel(AuthPreview *preview) {
    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 20);
    gtk_widget_set_size_request(panel, 310, -1);
    gtk_style_context_add_class(gtk_widget_get_style_context(panel), "auth-card");

    GtkWidget *stack = gtk_stack_new();
    gtk_widget_set_name(stack, "auth-pages");
    gtk_stack_add_titled(GTK_STACK(stack), create_auth_form(FALSE, preview), "login", "Đăng nhập");
    gtk_stack_add_titled(GTK_STACK(stack), create_auth_form(TRUE, preview), "register", "Đăng ký");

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
    GtkWidget *auth_panel = create_auth_panel(preview);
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
    return scroll;
}

GtkWidget *ui_login_create(const char *host, unsigned short port) {
    return create_login(host, port, NULL);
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
