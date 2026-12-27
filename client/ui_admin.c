#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_forms.h"
#include "ui_room_rpc.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

enum { ADMIN_COLUMNS = 6, ADMIN_GROUP = ADMIN_COLUMNS, ADMIN_SEARCH, ADMIN_MODEL_COLUMNS };
static const char *const roles[] = {"Quản trị viên", "Giảng viên", "Sinh viên"};

typedef struct {
    int group;
    const char *cells[ADMIN_COLUMNS];
} AdminRow;

typedef struct {
    int group;
    char *query;
    GtkLabel *count;
} TableFilter;

typedef struct {
    const char *id;
    const char *text;
    const char *metadata;
    const char *answers;
    const char *explanation;
} ReviewQuestion;

typedef struct {
    GtkWidget *feedback;
    GtkWidget *empty_queue;
    GtkWidget *pending_stat;
    GtkWidget *users_stat;
    GtkWidget *running_stat;
    GtkListStore *logs;
    size_t pending;
} ReviewBoard;

static GtkListStore *create_admin_store(void) {
    GType types[ADMIN_MODEL_COLUMNS];
    for (int i = 0; i < ADMIN_MODEL_COLUMNS; ++i) types[i] = i == ADMIN_GROUP ? G_TYPE_INT : G_TYPE_STRING;
    return gtk_list_store_newv(ADMIN_MODEL_COLUMNS, types);
}

static void write_admin_row(GtkListStore *store, GtkTreeIter *iter, const AdminRow *row, int position) {
    GString *combined = g_string_new(NULL);
    for (size_t i = 0; i < ADMIN_COLUMNS; ++i) {
        if (row->cells[i]) {
            g_string_append_c(combined, ' ');
            g_string_append(combined, row->cells[i]);
        }
    }
    char *search = g_utf8_casefold(combined->str, -1);
    int columns[ADMIN_MODEL_COLUMNS];
    GValue values[ADMIN_MODEL_COLUMNS] = {G_VALUE_INIT};
    for (int i = 0; i < ADMIN_MODEL_COLUMNS; ++i) {
        columns[i] = i;
        g_value_init(&values[i], i == ADMIN_GROUP ? G_TYPE_INT : G_TYPE_STRING);
        if (i == ADMIN_GROUP) g_value_set_int(&values[i], row->group);
        else g_value_set_string(&values[i], i == ADMIN_SEARCH ? search : row->cells[i]);
    }
    if (iter) gtk_list_store_set_valuesv(store, iter, columns, values, ADMIN_MODEL_COLUMNS);
    else gtk_list_store_insert_with_valuesv(store, NULL, position, columns, values, ADMIN_MODEL_COLUMNS);
    for (int i = 0; i < ADMIN_MODEL_COLUMNS; ++i) g_value_unset(&values[i]);
    g_free(search);
    g_string_free(combined, TRUE);
}

static void insert_admin_row(GtkListStore *store, const AdminRow *row, int position) {
    write_admin_row(store, NULL, row, position);
}

static gboolean table_visible(GtkTreeModel *model, GtkTreeIter *iter, gpointer data) {
    const TableFilter *filter = data;
    int group;
    gtk_tree_model_get(model, iter, ADMIN_GROUP, &group, -1);
    if (filter->group > 0 && filter->group != group) return FALSE;
    if (!filter->query || !*filter->query) return TRUE;
    char *text;
    gtk_tree_model_get(model, iter, ADMIN_SEARCH, &text, -1);
    gboolean matches = text && strstr(text, filter->query);
    g_free(text);
    return matches;
}

static void free_table_filter(gpointer data) {
    TableFilter *filter = data;
    g_free(filter->query);
    g_free(filter);
}

static void update_table_count(GtkTreeModel *model, TableFilter *filter) {
    int count = gtk_tree_model_iter_n_children(model, NULL);
    char *text = count > 0 ? g_strdup_printf("%d bản ghi", count) : g_strdup("Không có bản ghi phù hợp.");
    gtk_label_set_text(filter->count, text);
    g_free(text);
}

static void on_group_changed(GtkComboBox *combo, gpointer data) {
    GtkTreeModelFilter *model = GTK_TREE_MODEL_FILTER(data);
    TableFilter *filter = g_object_get_data(G_OBJECT(model), "admin-filter");
    filter->group = gtk_combo_box_get_active(combo);
    gtk_tree_model_filter_refilter(model);
    update_table_count(GTK_TREE_MODEL(model), filter);
}

static void on_query_changed(GtkEditable *entry, gpointer data) {
    GtkTreeModelFilter *model = GTK_TREE_MODEL_FILTER(data);
    TableFilter *filter = g_object_get_data(G_OBJECT(model), "admin-filter");
    g_free(filter->query);
    filter->query = g_utf8_casefold(gtk_entry_get_text(GTK_ENTRY(entry)), -1);
    g_strstrip(filter->query);
    gtk_tree_model_filter_refilter(model);
    update_table_count(GTK_TREE_MODEL(model), filter);
}

static void on_table_row_change(GtkTreeModel *model, GtkTreePath *path, GtkTreeIter *iter, gpointer data) {
    (void)path;
    (void)iter;
    update_table_count(model, data);
}

static void on_table_row_removed(GtkTreeModel *model, GtkTreePath *path, gpointer data) {
    (void)path;
    update_table_count(model, data);
}

static GtkWidget *admin_table_page(const char *name, const char *title, const char *placeholder,
                                   const char *const *groups, const char *const *columns,
                                   GtkListStore *store) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_name(page, name);
    gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label(title, "page-title"), FALSE, FALSE, 0);

    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *search = gtk_search_entry_new();
    gtk_widget_set_name(search, "admin-table-search");
    gtk_entry_set_placeholder_text(GTK_ENTRY(search), placeholder);
    gtk_box_pack_start(GTK_BOX(toolbar), search, TRUE, TRUE, 0);
    GtkWidget *combo = gtk_combo_box_text_new();
    gtk_widget_set_name(combo, "admin-table-group");
    for (size_t i = 0; groups[i]; ++i)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), groups[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 0);
    gtk_box_pack_start(GTK_BOX(toolbar), combo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), toolbar, FALSE, FALSE, 0);
    g_object_set_data(G_OBJECT(page), "search", search);
    g_object_set_data(G_OBJECT(page), "role", combo);
    g_object_set_data(G_OBJECT(page), "filters", toolbar);

    GtkWidget *card = ui_dashboard_card();
    GtkWidget *count = ui_dashboard_label("", "muted");
    gtk_widget_set_name(count, "admin-table-count");
    TableFilter *filter = g_new0(TableFilter, 1);
    filter->count = GTK_LABEL(count);
    GtkTreeModel *model = gtk_tree_model_filter_new(GTK_TREE_MODEL(store), NULL);
    gtk_tree_model_filter_set_visible_func(GTK_TREE_MODEL_FILTER(model), table_visible, filter, free_table_filter);
    g_object_set_data(G_OBJECT(model), "admin-filter", filter);
    g_signal_connect_object(search, "changed", G_CALLBACK(on_query_changed), model, 0);
    g_signal_connect_object(combo, "changed", G_CALLBACK(on_group_changed), model, 0);
    g_signal_connect(model, "row-inserted", G_CALLBACK(on_table_row_change), filter);
    g_signal_connect(model, "row-deleted", G_CALLBACK(on_table_row_removed), filter);

    GtkWidget *table = gtk_tree_view_new_with_model(model);
    gtk_widget_set_name(table, "admin-table");
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(table), FALSE);
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(table)), GTK_SELECTION_NONE);
    g_object_set_data(G_OBJECT(page), "admin-table-widget", table);
    for (int i = 0; columns[i]; ++i) {
        GtkCellRenderer *text = gtk_cell_renderer_text_new();
        g_object_set(text, "xpad", 10, "ypad", 8, NULL);
        GtkTreeViewColumn *column = gtk_tree_view_column_new_with_attributes(columns[i], text, "text", i, NULL);
        gtk_tree_view_column_set_resizable(column, TRUE);
        gtk_tree_view_column_set_expand(column, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(table), column);
    }
    update_table_count(model, filter);
    g_object_unref(model);

    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 410);
    gtk_container_add(GTK_CONTAINER(scroll), table);
    gtk_box_pack_start(GTK_BOX(card), scroll, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), count, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), card, FALSE, FALSE, 0);
    return page;
}

static void free_review_board(gpointer data) {
    ReviewBoard *board = data;
    g_object_unref(board->logs);
    g_free(board);
}

static void update_pending_stat(ReviewBoard *board) {
    char *text = g_strdup_printf("%zu", board->pending);
    gtk_label_set_text(GTK_LABEL(board->pending_stat), text);
    g_free(text);
}

static void record_preview_action(ReviewBoard *board, int group, const char *action,
                                   const char *target, const char *note) {
    GDateTime *now = g_date_time_new_now_local();
    char *timestamp = g_date_time_format(now, "%Y-%m-%d %H:%M:%S");
    g_date_time_unref(now);
    AdminRow log = {.group = group, .cells = {timestamp, "admin01", action, target, note}};
    insert_admin_row(board->logs, &log, 0);
    g_free(timestamp);
}

static void on_review_question(GtkButton *button, gpointer data) {
    GtkWidget *card = data;
    ReviewBoard *board = g_object_get_data(G_OBJECT(card), "review-board");
    const ReviewQuestion *question = g_object_get_data(G_OBJECT(card), "review-question");
    gboolean approve = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "review-approve"));
    GtkWindow *window = GTK_WINDOW(gtk_widget_get_toplevel(card));
    GtkWidget *dialog = gtk_dialog_new_with_buttons(approve ? "Xác nhận phê duyệt" : "Yêu cầu sửa câu hỏi",
        window, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "Hủy", GTK_RESPONSE_CANCEL, approve ? "Phê duyệt" : "Trả về bản nháp", GTK_RESPONSE_ACCEPT, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 485, -1);
    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_container_set_border_width(GTK_CONTAINER(content), 18);
    gtk_box_pack_start(GTK_BOX(content), ui_dashboard_label(question->text, "card-title"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), ui_dashboard_label("Thao tác áp dụng cho câu hỏi mẫu.", "muted"), FALSE, FALSE, 8);
    GtkWidget *entry = NULL;
    GtkWidget *error = NULL;
    if (!approve) {
        entry = gtk_entry_new();
        gtk_widget_set_name(entry, "admin-review-note");
        gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Ghi chú cần sửa");
        gtk_entry_set_max_length(GTK_ENTRY(entry), 300);
        gtk_box_pack_start(GTK_BOX(content), entry, FALSE, FALSE, 0);
        error = ui_dashboard_label("", "muted");
        gtk_box_pack_start(GTK_BOX(content), error, FALSE, FALSE, 6);
    }
    gtk_widget_show_all(content);
    while (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        char *note = entry ? g_strdup(gtk_entry_get_text(GTK_ENTRY(entry))) : g_strdup("");
        g_strstrip(note);
        if (!approve && !*note) {
            gtk_label_set_text(GTK_LABEL(error), "Nhập lý do để giảng viên biết cần sửa gì.");
            g_free(note);
            continue;
        }
        const char *action = approve ? "Phê duyệt câu hỏi" : "Trả câu về bản nháp";
        const char *decision = approve ? "Đã phê duyệt" : "Đã trả về bản nháp";
        record_preview_action(board, 3, action, question->id, note);
        char *feedback = g_strdup_printf("%s · %s", decision, question->id);
        gtk_label_set_text(GTK_LABEL(board->feedback), feedback);
        gtk_widget_show(board->feedback);
        g_free(feedback);
        g_free(note);
        --board->pending;
        update_pending_stat(board);
        gtk_widget_set_visible(board->empty_queue, board->pending == 0);
        gtk_widget_destroy(card);
        break;
    }
    gtk_widget_destroy(dialog);
}

static GtkWidget *review_card(ReviewBoard *board, const ReviewQuestion *question) {
    GtkWidget *card = ui_dashboard_card();
    g_object_set_data(G_OBJECT(card), "review-board", board);
    g_object_set_data(G_OBJECT(card), "review-question", (gpointer)question);
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(question->text, "card-title"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(question->metadata, "muted"), FALSE, FALSE, 0);
    GtkWidget *details = gtk_expander_new("Xem đáp án và giải thích");
    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_box_pack_start(GTK_BOX(body), ui_dashboard_label(question->answers, "muted"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(body), ui_dashboard_label(question->explanation, "muted"), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(details), body);
    gtk_box_pack_start(GTK_BOX(card), details, FALSE, FALSE, 0);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *approve = gtk_button_new_with_label("Phê duyệt");
    GtkWidget *return_draft = gtk_button_new_with_label("Yêu cầu sửa");
    gtk_widget_set_name(approve, "admin-review-approve");
    gtk_widget_set_name(return_draft, "admin-review-return");
    gtk_style_context_add_class(gtk_widget_get_style_context(approve), GTK_STYLE_CLASS_SUGGESTED_ACTION);
    g_object_set_data(G_OBJECT(approve), "review-approve", GINT_TO_POINTER(TRUE));
    g_signal_connect(approve, "clicked", G_CALLBACK(on_review_question), card);
    g_signal_connect(return_draft, "clicked", G_CALLBACK(on_review_question), card);
    gtk_box_pack_start(GTK_BOX(actions), approve, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(actions), return_draft, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), actions, FALSE, FALSE, 0);
    return card;
}

static GtkWidget *create_review_page(ReviewBoard *board, const ReviewQuestion *questions, size_t count) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label("Câu hỏi chờ duyệt", "page-title"), FALSE, FALSE, 0);
    board->feedback = ui_dashboard_label("", "muted");
    gtk_widget_set_name(board->feedback, "admin-review-feedback");
    gtk_widget_set_no_show_all(board->feedback, TRUE);
    gtk_box_pack_start(GTK_BOX(page), board->feedback, FALSE, FALSE, 0);
    board->empty_queue = ui_dashboard_label("Hàng đợi hiện không có câu hỏi.", "muted");
    gtk_widget_set_no_show_all(board->empty_queue, TRUE);
    gtk_widget_set_visible(board->empty_queue, count == 0);
    gtk_box_pack_start(GTK_BOX(page), board->empty_queue, FALSE, FALSE, 0);
    for (size_t i = 0; i < count; ++i)
        gtk_box_pack_start(GTK_BOX(page), review_card(board, &questions[i]), FALSE, FALSE, 0);
    return page;
}

typedef enum { ADD_USER, TOGGLE_LOCK, CHANGE_ROLE, RESET_PASSWORD, KICK_SESSION, CLOSE_ROOM, CANCEL_ROOM, VIEW_RESULTS } AdminAction;

typedef struct {
    GtkTreeView *table;
    GtkListStore *store;
    GtkLabel *notice;
    ReviewBoard *board;
    ClientSession *session;
    GtkWidget *toolbar, *prev, *next;
    GtkEntry *search;
    GtkComboBox *role, *status;
    unsigned offset;
    gint refs;
    gboolean closed;
    gboolean busy;
} AdminActions;

static void release_admin_actions(AdminActions *ui) {
    if (g_atomic_int_dec_and_test(&ui->refs)) {
        client_session_unref(ui->session);
        g_free(ui);
    }
}

static void on_admin_actions_destroy(GtkWidget *widget, gpointer data) {
    (void)widget;
    AdminActions *ui = data;
    ui->closed = TRUE;
    release_admin_actions(ui);
}

typedef struct {
    AdminActions *ui;
    uint8_t opcode;
    char *fields[6];
    size_t field_count;
    char *success_notice;
    uint8_t res_opcode;
    char *res_payload;
    size_t res_len;
    int net_rc;
} AdminNetJob;

static void free_admin_net_job(gpointer data) {
    AdminNetJob *job = data;
    release_admin_actions(job->ui);
    for (size_t i = 0; i < 6; ++i) g_free(job->fields[i]);
    g_free(job->success_notice);
    g_free(job->res_payload);
    g_free(job);
}

static const char *role_label_from_code(const char *role_code, int *out_group) {
    if (!g_strcmp0(role_code, "ADMIN")) {
        if (out_group) *out_group = 1;
        return "Quản trị viên";
    }
    if (!g_strcmp0(role_code, "TEACHER")) {
        if (out_group) *out_group = 2;
        return "Giảng viên";
    }
    if (out_group) *out_group = 3;
    return "Sinh viên";
}

static const char *status_label_from_code(const char *status_code) {
    if (!g_strcmp0(status_code, "LOCKED")) return "Đã khóa";
    return "Hoạt động";
}

static const char *role_code_from_group(int group) {
    switch (group) {
    case 1: return "ADMIN";
    case 2: return "TEACHER";
    default: return "STUDENT";
    }
}

static void set_admin_toolbar_busy(AdminActions *ui, gboolean busy) {
    ui->busy = busy;
    if (ui->toolbar) gtk_widget_set_sensitive(ui->toolbar, !busy);
}

static void start_live_reload_users(AdminActions *ui);

static char *selected_key(GtkTreeView *table, int column) {
    GtkTreeModel *model;
    GtkTreeIter iter;
    char *key = NULL;
    if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(table), &model, &iter))
        gtk_tree_model_get(model, &iter, column, &key, -1);
    return key;
}

static void restore_key(GtkTreeView *table, int column, const char *key) {
    if (!key) return;
    GtkTreeModel *model = gtk_tree_view_get_model(table);
    GtkTreeIter iter;
    for (gboolean ok = gtk_tree_model_get_iter_first(model, &iter); ok; ok = gtk_tree_model_iter_next(model, &iter)) {
        g_autofree char *value = NULL;
        gtk_tree_model_get(model, &iter, column, &value, -1);
        if (!g_strcmp0(value, key)) {
            gtk_tree_selection_select_iter(gtk_tree_view_get_selection(table), &iter);
            break;
        }
    }
}

static void sync_users(gpointer data, char **fields) {
    AdminActions *ui = data;
    enum { HEADER_F = 3, ROW_F = 8 };
    if (!fields) return;
    size_t count = g_strv_length(fields);
    if (ui->busy || count < HEADER_F || strcmp(fields[0], "0")) return;
    g_autofree char *selected = selected_key(ui->table, 0);
    gtk_list_store_clear(ui->store);
    int nrows = atoi(fields[2]);
    if (nrows < 0) nrows = 0;
    if ((size_t)(HEADER_F + nrows * ROW_F) > count)
        nrows = (int)((count - HEADER_F) / ROW_F);
    for (int i = 0; i < nrows; ++i) {
        char **r = &fields[HEADER_F + i * ROW_F];
        int group = 3;
        const char *role_label = role_label_from_code(r[2], &group);
        const char *status_label = status_label_from_code(r[3]);
        const char *online_label = !g_strcmp0(r[4], "1") ? "Đang kết nối" : "Ngoại tuyến";
        const char *temp_label = !g_strcmp0(r[5], "1") ? "Cần đổi" : "";
        AdminRow row = {group, {r[0], r[1], role_label, status_label, online_label, temp_label}};
        insert_admin_row(ui->store, &row, -1);
    }
    restore_key(ui->table, 0, selected);
    gtk_widget_set_sensitive(ui->prev, ui->offset > 0);
    gtk_widget_set_sensitive(ui->next, ui->offset + nrows < g_ascii_strtoull(fields[1], NULL, 10));
    char *msg = g_strdup_printf("Trang %u · %d / %s tài khoản", ui->offset / 50 + 1, nrows, fields[1]);
    gtk_label_set_text(ui->notice, msg);
    g_free(msg);
}

static gboolean finish_admin_net_job(gpointer data) {
    AdminNetJob *job = data;
    AdminActions *ui = job->ui;
    if (ui->closed) return G_SOURCE_REMOVE;
    set_admin_toolbar_busy(ui, FALSE);

    if (job->net_rc != 0) {
        gtk_label_set_text(ui->notice, "Không thể kết nối máy chủ hoặc phiên đã bị ngắt.");
        return G_SOURCE_REMOVE;
    }
    if (job->res_opcode == RES_ERROR) {
        if (!g_strcmp0(job->res_payload, "PERMISSION_DENIED"))
            gtk_label_set_text(ui->notice, "Không có quyền thực hiện thao tác quản trị.");
        else if (!g_strcmp0(job->res_payload, "MUST_CHANGE_PWD"))
            gtk_label_set_text(ui->notice, "Cần đổi mật khẩu tạm trước khi thao tác.");
        else if (!g_strcmp0(job->res_payload, "DB_DISABLED"))
            gtk_label_set_text(ui->notice, "Máy chủ đang chạy chế độ --no-db (chưa kết nối Supabase).");
        else
            gtk_label_set_text(ui->notice, job->res_payload && *job->res_payload ? job->res_payload : "Lỗi máy chủ.");
        return G_SOURCE_REMOVE;
    }

    if (job->opcode == REQ_ADM_LIST_USERS && job->res_opcode == RES_ADM_LIST_USERS) {
        enum { HEADER_F = 3, ROW_F = 8, MAX_ROWS = 100 };
        char *scratch = g_malloc0(MAX_PAYLOAD_SIZE + 1);
        const char **fields = g_new0(const char *, HEADER_F + MAX_ROWS * ROW_F + 1);
        size_t count = 0;
        if (protocol_unpack_fields((const uint8_t *)job->res_payload, job->res_len,
                                   scratch, MAX_PAYLOAD_SIZE + 1, fields,
                                   HEADER_F + MAX_ROWS * ROW_F, &count) == 0 &&
            count >= HEADER_F && !g_strcmp0(fields[0], "0")) {
            fields[count] = NULL;
            ui_live_set(GTK_WIDGET(ui->table), (const char *const *)job->fields + 1, 5, (char **)fields);
            sync_users(ui, (char **)fields);
        } else {
            gtk_label_set_text(ui->notice, "Không đọc được danh sách tài khoản từ máy chủ.");
        }
        g_free(fields);
        g_free(scratch);
        return G_SOURCE_REMOVE;
    }

    char scratch[512];
    const char *f[3];
    size_t n = 0;
    if (protocol_unpack_fields((const uint8_t *)job->res_payload, job->res_len,
                               scratch, sizeof(scratch), f, 3, &n) != 0 || n < 2) {
        gtk_label_set_text(ui->notice, "Phản hồi máy chủ không hợp lệ.");
        return G_SOURCE_REMOVE;
    }
    if (!g_strcmp0(f[0], "0")) {
        gtk_label_set_text(ui->notice, job->success_notice ? job->success_notice : "Thao tác thành công.");
        start_live_reload_users(ui);
    } else if (!g_strcmp0(f[1], "OFFLINE")) {
        gtk_label_set_text(ui->notice, "Tài khoản không có phiên cần ngắt.");
    } else if (!g_strcmp0(f[1], "USERNAME_EXISTS")) {
        gtk_label_set_text(ui->notice, "Tên đăng nhập đã tồn tại trong hệ thống.");
    } else if (!g_strcmp0(f[1], "ADMIN_GUARD_REJECTED")) {
        gtk_label_set_text(ui->notice, "Bị từ chối: không thể tự khóa, tự hạ quyền hoặc vô hiệu hóa ADMIN cuối cùng.");
    } else if (!g_strcmp0(f[1], "USER_NOT_FOUND")) {
        gtk_label_set_text(ui->notice, "Không tìm thấy tài khoản trên hệ thống.");
    } else {
        gtk_label_set_text(ui->notice, f[1] && *f[1] ? f[1] : "Thao tác thất bại.");
    }
    return G_SOURCE_REMOVE;
}

static void *admin_net_worker(void *data) {
    AdminNetJob *job = data;
    const char *req_fields[6];
    for (size_t i = 0; i < job->field_count; ++i) req_fields[i] = job->fields[i];
    job->res_payload = g_malloc0(MAX_PAYLOAD_SIZE + 1);
    job->net_rc = client_session_request(job->ui->session, job->opcode,
                                         req_fields, job->field_count,
                                         &job->res_opcode, job->res_payload,
                                         MAX_PAYLOAD_SIZE + 1, &job->res_len);
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, finish_admin_net_job, job, free_admin_net_job);
    return NULL;
}

static void submit_admin_net_job(AdminActions *ui, uint8_t opcode, const char *const *fields,
                                 size_t count, const char *loading_msg, const char *success_msg) {
    if (!ui || !ui->session || ui->busy || count > 6) return;
    AdminNetJob *job = g_new0(AdminNetJob, 1);
    job->ui = ui;
    job->opcode = opcode;
    job->field_count = count;
    for (size_t i = 0; i < count; ++i) job->fields[i] = g_strdup(fields[i] ? fields[i] : "");
    job->success_notice = g_strdup(success_msg);
    g_atomic_int_inc(&ui->refs);
    set_admin_toolbar_busy(ui, TRUE);
    gtk_label_set_text(ui->notice, loading_msg);
    pthread_t worker;
    if (pthread_create(&worker, NULL, admin_net_worker, job) != 0) {
        set_admin_toolbar_busy(ui, FALSE);
        gtk_label_set_text(ui->notice, "Không thể khởi tạo luồng mạng.");
        free_admin_net_job(job);
    } else {
        pthread_detach(worker);
    }
}

static void start_live_reload_users(AdminActions *ui) {
    char offset[16];
    g_snprintf(offset, sizeof(offset), "%u", ui->offset);
    int role = gtk_combo_box_get_active(ui->role);
    const char *fields[] = {ui->session->token, role > 0 ? role_code_from_group(role) : "ALL",
        gtk_combo_box_get_active_id(ui->status), gtk_entry_get_text(ui->search), "50", offset};
    submit_admin_net_job(ui, REQ_ADM_LIST_USERS, fields, 6,
                         "Đang tải danh sách tài khoản...", NULL);
}

static void on_live_refresh_users(GtkButton *button, gpointer data) {
    AdminActions *ui = data;
    if (GTK_WIDGET(button) == ui->next) ui->offset += 50;
    else if (GTK_WIDGET(button) == ui->prev && ui->offset) ui->offset -= 50;
    else ui->offset = 0;
    start_live_reload_users(ui);
}

static gboolean has_account(GtkListStore *store, const char *username) {
    GtkTreeModel *model = GTK_TREE_MODEL(store);
    GtkTreeIter row;
    for (gboolean current = gtk_tree_model_get_iter_first(model, &row); current;
         current = gtk_tree_model_iter_next(model, &row)) {
        char *name;
        gtk_tree_model_get(model, &row, 0, &name, -1);
        gboolean same = g_strcmp0(name, username) == 0;
        g_free(name);
        if (same) return TRUE;
    }
    return FALSE;
}

static GtkEntry *admin_temporary_password(UiForm *form) {
    GtkEntry *entry = ui_form_entry(form, "Mật khẩu tạm", NULL, 128);
    gtk_widget_set_name(GTK_WIDGET(entry), "admin-temp-password");
    gtk_entry_set_visibility(entry, FALSE);
    gtk_entry_set_input_purpose(entry, GTK_INPUT_PURPOSE_PASSWORD);
    return entry;
}

static gboolean admin_password_valid(GtkEntry *password) {
    glong size = g_utf8_strlen(gtk_entry_get_text(password), -1);
    return size >= 8 && size <= 128;
}

static void add_preview_user(GtkWidget *parent, AdminActions *ui) {
    UiForm form = ui_form_create(parent, "Tạo tài khoản mẫu", "Tạo tài khoản");
    GtkEntry *username = ui_form_entry(&form, "Tên đăng nhập", NULL, 32);
    GtkEntry *name = ui_form_entry(&form, "Họ và tên", NULL, 100);
    GtkComboBoxText *role = ui_form_combo(&form, "Vai trò", roles + 1, G_N_ELEMENTS(roles) - 1);
    GtkEntry *password = admin_temporary_password(&form);
    gtk_label_set_text(form.status, "Mật khẩu tạm phải được đổi ở lần đăng nhập đầu.");
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
    while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
        const char *login = gtk_entry_get_text(username);
        char *display_name = g_strdup(gtk_entry_get_text(name));
        g_strstrip(display_name);
        gboolean valid = ui_username_valid(login) && *display_name && admin_password_valid(password);
        if (!valid || has_account(ui->store, login)) {
            gtk_label_set_text(form.status, valid ? "Tên đăng nhập đã tồn tại." :
                "Nhập tên đăng nhập hợp lệ, họ tên và mật khẩu tạm dài 8–128 ký tự.");
            g_free(display_name);
            continue;
        }
        int index = gtk_combo_box_get_active(GTK_COMBO_BOX(role)) + 1;
        AdminRow row = {index + 1, {login, display_name, roles[index], "Hoạt động", "Ngoại tuyến", "Cần đổi"}};
        insert_admin_row(ui->store, &row, 0);
        record_preview_action(ui->board, 1, "Tạo tài khoản", login, roles[index]);
        gtk_label_set_text(ui->notice, "Đã thêm tài khoản mẫu.");
        char *count = g_strdup_printf("%d", gtk_tree_model_iter_n_children(GTK_TREE_MODEL(ui->store), NULL));
        gtk_label_set_text(GTK_LABEL(ui->board->users_stat), count);
        g_free(count);
        g_free(display_name);
        break;
    }
    gtk_widget_destroy(form.dialog);
}

static int select_new_role(GtkWidget *parent, int current) {
    UiForm form = ui_form_create(parent, "Đổi vai trò và thu hồi phiên", "Đổi vai trò");
    GtkComboBoxText *role = ui_form_combo(&form, "Vai trò mới", roles, G_N_ELEMENTS(roles));
    gtk_combo_box_set_active(GTK_COMBO_BOX(role), current - 1);
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
    int selected = 0;
    while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
        selected = gtk_combo_box_get_active(GTK_COMBO_BOX(role)) + 1;
        if (selected != current) break;
        selected = 0;
        gtk_label_set_text(form.status, "Chọn vai trò khác vai trò đang dùng.");
    }
    gtk_widget_destroy(form.dialog);
    return selected;
}

static gboolean reset_preview_password(GtkWidget *parent) {
    UiForm form = ui_form_create(parent, "Đặt lại mật khẩu và thu hồi phiên", "Đặt lại");
    GtkEntry *password = admin_temporary_password(&form);
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
    gboolean accepted = FALSE;
    while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
        if (admin_password_valid(password)) {
            accepted = TRUE;
            break;
        }
        gtk_label_set_text(form.status, "Mật khẩu tạm phải dài 8–128 ký tự.");
    }
    gtk_widget_destroy(form.dialog);
    return accepted;
}

static const char *update_preview_user(GtkWidget *button, AdminActions *ui, AdminAction action, AdminRow *row) {
    if (!strcmp(row->cells[0], "admin01")) {
        gtk_label_set_text(ui->notice, "Phiên quản trị mẫu hiện tại được bảo vệ.");
        return NULL;
    }
    switch (action) {
    case TOGGLE_LOCK: {
        gboolean locked = !strcmp(row->cells[3], "Đã khóa");
        const char *label = locked ? "Mở khóa tài khoản" : "Khóa tài khoản và thu hồi phiên";
        if (!ui_confirm(button, label, row->cells[0], locked ? "Mở khóa" : "Khóa")) return NULL;
        row->cells[3] = locked ? "Hoạt động" : "Đã khóa";
        row->cells[4] = "Ngoại tuyến";
        return locked ? "Mở khóa tài khoản" : "Khóa tài khoản";
    }
    case CHANGE_ROLE: {
        int role = select_new_role(button, row->group);
        if (!role) return NULL;
        row->group = role;
        row->cells[2] = roles[role - 1];
        row->cells[4] = "Ngoại tuyến";
        return "Đổi vai trò";
    }
    case RESET_PASSWORD:
        if (!reset_preview_password(button)) return NULL;
        row->cells[4] = "Ngoại tuyến";
        row->cells[5] = "Cần đổi";
        return "Đặt lại mật khẩu";
    case KICK_SESSION:
        if (strcmp(row->cells[4], "Đang kết nối")) {
            gtk_label_set_text(ui->notice, "Tài khoản này không có phiên đang kết nối.");
            return NULL;
        }
        if (!ui_confirm(button, "Ngắt phiên", row->cells[0], "Ngắt phiên")) return NULL;
        row->cells[4] = "Ngoại tuyến";
        return "Ngắt phiên";
    default:
        return NULL;
    }
}

static const char *update_preview_room(GtkWidget *button, AdminActions *ui, AdminAction action, AdminRow *row) {
    if (row->group != ROOM_WAITING + 1 && row->group != ROOM_RUNNING + 1) {
        gtk_label_set_text(ui->notice, "Chọn phòng chưa bắt đầu hoặc đang thi.");
        return NULL;
    }
    const char *label = action == CLOSE_ROOM ? "Đóng phòng cưỡng chế" : "Hủy phòng";
    if (!ui_confirm(button, label, row->cells[0], action == CLOSE_ROOM ? "Đóng phòng" : "Hủy phòng")) return NULL;
    row->group = (action == CLOSE_ROOM ? ROOM_FINISHED : ROOM_CANCELLED) + 1;
    row->cells[3] = action == CLOSE_ROOM ? "Đã kết thúc" : "Đã hủy";
    return label;
}

static void update_running_stat(AdminActions *ui) {
    if (!ui->board->running_stat) return;
    GtkTreeModel *model = GTK_TREE_MODEL(ui->store);
    GtkTreeIter row;
    unsigned running = 0;
    for (gboolean found = gtk_tree_model_get_iter_first(model, &row); found; found = gtk_tree_model_iter_next(model, &row)) {
        int group;
        gtk_tree_model_get(model, &row, ADMIN_GROUP, &group, -1);
        running += group == ROOM_RUNNING + 1;
    }
    char *text = g_strdup_printf("%u", running);
    gtk_label_set_text(GTK_LABEL(ui->board->running_stat), text);
    g_free(text);
}

static void on_admin_action(GtkButton *button, gpointer data) {
    AdminActions *ui = data;
    AdminAction action = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "admin-action"));
    GtkWidget *widget = GTK_WIDGET(button);
    if (ui->session) {
        if (ui->busy) return;
        if (action == CLOSE_ROOM || action == CANCEL_ROOM || action == VIEW_RESULTS) {
            GtkTreeModel *model;
            GtkTreeIter selected, row;
            if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(ui->table), &model, &selected)) {
                gtk_label_set_text(ui->notice, "Chọn một phòng thi trước.");
                return;
            }
            gtk_tree_model_filter_convert_iter_to_child_iter(GTK_TREE_MODEL_FILTER(model), &row, &selected);
            char *id, *name;
            int group;
            gtk_tree_model_get(GTK_TREE_MODEL(ui->store), &row, 5, &id, 0, &name, ADMIN_GROUP, &group, -1);
            if (action == VIEW_RESULTS) {
                ui_results_dialog(widget, ui->session, id, name);
                g_free(id);
                g_free(name);
                return;
            }
            gboolean cancel = action == CANCEL_ROOM || group == ROOM_WAITING + 1;
            const char *title = cancel ? "Hủy phòng thi" : "Đóng phòng và thu bài";
            if (group > ROOM_RUNNING + 1) gtk_label_set_text(ui->notice, "Phòng đã kết thúc hoặc đã bị hủy.");
            else if (ui_confirm(widget, title, name, cancel ? "Hủy phòng" : "Thu bài")) {
                GString *request = g_string_new(NULL);
                ui_room_field(request, id);
                ui_room_field(request, cancel ? "CANCEL" : "CLOSE");
                const char *error = ui_room_rpc(widget, ui->session, REQ_ADM_CLOSE_ROOM,
                                                RES_ADM_CLOSE_ROOM, request, NULL);
                g_string_free(request, TRUE);
                gtk_label_set_text(ui->notice, error ? error : cancel ? "Đã hủy phòng." : "Máy chủ đang thu bài.");
                if (!error) ui_live_set(GTK_WIDGET(ui->table), NULL, 0, NULL);
                if (!error && cancel) {
                    gtk_list_store_set(ui->store, &row, ADMIN_GROUP, ROOM_CANCELLED + 1, 3, "Đã hủy", -1);
                    update_running_stat(ui);
                } else if (!error) gtk_list_store_set(ui->store, &row, 3, "Đang thu bài", -1);
            }
            g_free(id);
            g_free(name);
            return;
        }
        if (action == ADD_USER) {
            UiForm form = ui_form_create(widget, "Tạo tài khoản mới", "Tạo tài khoản");
            GtkEntry *username = ui_form_entry(&form, "Tên đăng nhập", NULL, 32);
            GtkEntry *name = ui_form_entry(&form, "Họ và tên", NULL, 100);
            GtkComboBoxText *role = ui_form_combo(&form, "Vai trò", roles, G_N_ELEMENTS(roles));
            gtk_combo_box_set_active(GTK_COMBO_BOX(role), 1); /* Mặc định chọn Giảng viên */
            GtkEntry *password = admin_temporary_password(&form);
            gtk_label_set_text(form.status, "Mật khẩu tạm phải dài 8–128 ký tự và đổi ở lần đăng nhập đầu.");
            gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
            while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
                const char *login = gtk_entry_get_text(username);
                char *display_name = g_strdup(gtk_entry_get_text(name));
                g_strstrip(display_name);
                if (!ui_username_valid(login) || !*display_name || !admin_password_valid(password)) {
                    gtk_label_set_text(form.status,
                        "Nhập tên đăng nhập hợp lệ (3–32 ký tự), họ tên và mật khẩu tạm 8–128 ký tự.");
                    g_free(display_name);
                    continue;
                }
                int group = gtk_combo_box_get_active(GTK_COMBO_BOX(role)) + 1;
                const char *fields[] = {
                    ui->session->token, login, gtk_entry_get_text(password),
                    display_name, role_code_from_group(group)
                };
                char *msg = g_strdup_printf("Đã tạo tài khoản %s (%s).", login, roles[group - 1]);
                submit_admin_net_job(ui, REQ_ADM_CREATE_USER, fields, 5,
                                     "Đang tạo tài khoản...", msg);
                g_free(msg);
                g_free(display_name);
                break;
            }
            gtk_widget_destroy(form.dialog);
            return;
        }
        GtkTreeModel *model;
        GtkTreeIter selected, underlying;
        if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(ui->table), &model, &selected)) {
            gtk_label_set_text(ui->notice, "Chọn một tài khoản trong bảng trước.");
            return;
        }
        gtk_tree_model_filter_convert_iter_to_child_iter(GTK_TREE_MODEL_FILTER(model), &underlying, &selected);
        GtkTreeModel *store = GTK_TREE_MODEL(ui->store);
        int group = 3;
        char *uname = NULL, *status_label = NULL;
        gtk_tree_model_get(store, &underlying, ADMIN_GROUP, &group, 0, &uname, 3, &status_label, -1);
        if (action == TOGGLE_LOCK) {
            gboolean locked = !g_strcmp0(status_label, "Đã khóa");
            const char *title = locked ? "Mở khóa tài khoản" : "Khóa tài khoản và thu hồi phiên";
            if (ui_confirm(widget, title, uname, locked ? "Mở khóa" : "Khóa")) {
                const char *fields[] = {ui->session->token, uname, "SET_STATUS", locked ? "ACTIVE" : "LOCKED"};
                char *msg = g_strdup_printf("%s · %s", locked ? "Đã mở khóa" : "Đã khóa", uname);
                submit_admin_net_job(ui, REQ_ADM_UPDATE_USER, fields, 4, "Đang cập nhật trạng thái...", msg);
                g_free(msg);
            }
        } else if (action == CHANGE_ROLE) {
            int new_group = select_new_role(widget, group);
            if (new_group) {
                const char *fields[] = {ui->session->token, uname, "SET_ROLE", role_code_from_group(new_group)};
                char *msg = g_strdup_printf("Đã đổi vai trò %s -> %s.", uname, roles[new_group - 1]);
                submit_admin_net_job(ui, REQ_ADM_UPDATE_USER, fields, 4, "Đang cập nhật vai trò...", msg);
                g_free(msg);
            }
        } else if (action == RESET_PASSWORD) {
            UiForm form = ui_form_create(widget, "Đặt lại mật khẩu tạm và thu hồi phiên", "Đặt lại");
            GtkEntry *password = admin_temporary_password(&form);
            gtk_label_set_text(form.status, "Phiên đang hoạt động của tài khoản này sẽ bị ngắt ngay lập tức.");
            gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
            while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
                if (admin_password_valid(password)) {
                    const char *fields[] = {ui->session->token, uname, gtk_entry_get_text(password)};
                    char *msg = g_strdup_printf("Đã đặt lại mật khẩu tạm cho %s.", uname);
                    submit_admin_net_job(ui, REQ_ADM_RESET_PWD, fields, 3, "Đang đặt lại mật khẩu...", msg);
                    g_free(msg);
                    break;
                }
                gtk_label_set_text(form.status, "Mật khẩu tạm phải dài 8–128 ký tự.");
            }
            gtk_widget_destroy(form.dialog);
        } else if (action == KICK_SESSION) {
            g_autofree char *message = g_strdup_printf(
                "Ngắt mọi phiên của %s? Bài thi chính thức đang làm sẽ được thu.", uname);
            if (ui_confirm(widget, "Ngắt phiên", message, "Ngắt phiên")) {
                const char *fields[] = {ui->session->token, uname};
                submit_admin_net_job(ui, REQ_ADM_KICK_SESSION, fields, 2, "Đang ngắt phiên…", "Đã ngắt phiên.");
            }
        }
        g_free(uname);
        g_free(status_label);
        return;
    }

    if (action == ADD_USER) {
        add_preview_user(widget, ui);
        return;
    }
    GtkTreeModel *model;
    GtkTreeIter selected, underlying;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(ui->table), &model, &selected)) {
        gtk_label_set_text(ui->notice, "Chọn một dòng trong bảng trước.");
        return;
    }
    gtk_tree_model_filter_convert_iter_to_child_iter(GTK_TREE_MODEL_FILTER(model), &underlying, &selected);
    GtkTreeModel *store = GTK_TREE_MODEL(ui->store);
    AdminRow row;
    char *cells[ADMIN_COLUMNS];
    gtk_tree_model_get(store, &underlying, ADMIN_GROUP, &row.group, -1);
    for (int i = 0; i < ADMIN_COLUMNS; ++i) {
        gtk_tree_model_get(store, &underlying, i, &cells[i], -1);
        row.cells[i] = cells[i];
    }
    gboolean room = action == CLOSE_ROOM || action == CANCEL_ROOM;
    const char *name = room ? update_preview_room(widget, ui, action, &row) : update_preview_user(widget, ui, action, &row);
    if (name) {
        write_admin_row(ui->store, &underlying, &row, 0);
        record_preview_action(ui->board, room ? 2 : 1, name, row.cells[0], room ? row.cells[3] : row.cells[2]);
        char *notice = g_strdup_printf("%s · %s", name, row.cells[0]);
        gtk_label_set_text(ui->notice, notice);
        g_free(notice);
        if (room) update_running_stat(ui);
    }
    for (size_t i = 0; i < G_N_ELEMENTS(cells); ++i) g_free(cells[i]);
}

static size_t load_admin_rooms(GtkListStore *store, const GPtrArray *rooms) {
    static const char *states[] = {"Chưa bắt đầu", "Đang thi", "Đã kết thúc", "Đã hủy"};
    size_t running = 0;
    gtk_list_store_clear(store);
    for (guint i = 0; i < rooms->len; ++i) {
        const UiLiveRoom *room = g_ptr_array_index(rooms, i);
        char **roster = g_strsplit(room->roster, ",", -1);
        char *progress = g_strdup_printf("%s/%u", room->submitted, g_strv_length(roster));
        AdminRow row = {room->state + 1, {room->name, room->subject, room->owner,
                                         states[room->state], progress, room->id}};
        insert_admin_row(store, &row, -1);
        g_strfreev(roster);
        g_free(progress);
        running += room->state == ROOM_RUNNING;
    }
    return running;
}

static void sync_admin_rooms(gpointer data, char **fields) {
    AdminActions *ui = data;
    if (!fields) return;
    g_autoptr(GPtrArray) rooms = ui_parse_rooms(fields);
    if (!rooms) return;
    g_autofree char *selected = selected_key(ui->table, 5);
    load_admin_rooms(ui->store, rooms);
    restore_key(ui->table, 5, selected);
    update_running_stat(ui);
}

static void refresh_admin_rooms(GtkButton *button, gpointer data) {
    AdminActions *ui = data;
    const char *error = NULL;
    GPtrArray *rooms = ui_room_list(GTK_WIDGET(button), ui->session, &error);
    if (rooms) {
        ui_live_set(GTK_WIDGET(ui->table), NULL, 0, NULL);
        load_admin_rooms(ui->store, rooms);
        update_running_stat(ui);
        g_ptr_array_unref(rooms);
    }
    gtk_label_set_text(ui->notice, error ? error : "");
}

static void add_admin_actions(GtkWidget *page, GtkListStore *store, ReviewBoard *board,
                              gboolean rooms, ClientSession *session) {
    static const char *const titles[] = {
        "Tạo tài khoản", "Khóa / Mở khóa", "Đổi vai trò", "Đặt lại mật khẩu", "Ngắt phiên", "Đóng cưỡng chế", "Hủy phòng", "Xem kết quả"
    };
    static const char *const names[] = {
        "admin-add-user", "admin-lock", "admin-role", "admin-reset", "admin-kick", "admin-close-room", "admin-cancel-room", "admin-results"
    };
    AdminActions *ui = g_new0(AdminActions, 1);
    ui->refs = 1;
    ui->table = g_object_get_data(G_OBJECT(page), "admin-table-widget");
    ui->store = store;
    ui->board = board;
    ui->session = session ? client_session_ref(session) : NULL;
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(ui->table), GTK_SELECTION_SINGLE);
    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    ui->toolbar = toolbar;
    for (int action = rooms ? CLOSE_ROOM : ADD_USER; action <= (rooms ? (session ? VIEW_RESULTS : CANCEL_ROOM) : KICK_SESSION); ++action) {
        GtkWidget *button = gtk_button_new_with_label(titles[action]);
        gtk_widget_set_name(button, names[action]);
        g_object_set_data(G_OBJECT(button), "admin-action", GINT_TO_POINTER(action));
        g_signal_connect(button, "clicked", G_CALLBACK(on_admin_action), ui);
        gtk_box_pack_start(GTK_BOX(toolbar), button, FALSE, FALSE, 0);
    }
    if (session && rooms) {
        GtkWidget *refresh = gtk_button_new_with_label("Làm mới");
        gtk_widget_set_name(refresh, "admin-refresh-rooms");
        g_signal_connect(refresh, "clicked", G_CALLBACK(refresh_admin_rooms), ui);
        gtk_box_pack_start(GTK_BOX(toolbar), refresh, FALSE, FALSE, 0);
    }
    if (session && !rooms) {
        GtkWidget *filters = g_object_get_data(G_OBJECT(page), "filters");
        ui->search = g_object_get_data(G_OBJECT(page), "search");
        gtk_entry_set_max_length(ui->search, 100);
        ui->role = g_object_get_data(G_OBJECT(page), "role");
        ui->status = GTK_COMBO_BOX(gtk_combo_box_text_new());
        GtkComboBoxText *status = GTK_COMBO_BOX_TEXT(ui->status);
        gtk_combo_box_text_append(status, "ALL", "Tất cả trạng thái");
        gtk_combo_box_text_append(status, "ACTIVE", "Hoạt động");
        gtk_combo_box_text_append(status, "LOCKED", "Đã khóa");
        gtk_combo_box_set_active(ui->status, 0);
        gtk_container_add(GTK_CONTAINER(filters), GTK_WIDGET(status));
        ui->prev = ui_button(toolbar, "Trước", G_CALLBACK(on_live_refresh_users), ui);
        ui->next = ui_button(toolbar, "Sau", G_CALLBACK(on_live_refresh_users), ui);
        GtkWidget *refresh = gtk_button_new_with_label("Lọc / Làm mới");
        gtk_widget_set_name(refresh, "admin-refresh-users");
        g_signal_connect(refresh, "clicked", G_CALLBACK(on_live_refresh_users), ui);
        gtk_box_pack_start(GTK_BOX(toolbar), refresh, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(page), toolbar, FALSE, FALSE, 0);
    gtk_box_reorder_child(GTK_BOX(page), toolbar, 2);
    ui->notice = GTK_LABEL(ui_dashboard_label("", "muted"));
    gtk_widget_set_name(GTK_WIDGET(ui->notice), "admin-action-notice");
    gtk_box_pack_start(GTK_BOX(page), GTK_WIDGET(ui->notice), FALSE, FALSE, 0);
    g_signal_connect(page, "destroy", G_CALLBACK(on_admin_actions_destroy), ui);
    if (session && rooms) {
        ui_live_bind(GTK_WIDGET(ui->table), session, REQ_LIST_ROOMS, RES_LIST_ROOMS, sync_admin_rooms, ui);
        ui_live_set(GTK_WIDGET(ui->table), NULL, 0, NULL);
    } else if (session) {
        ui_live_bind(GTK_WIDGET(ui->table), session, REQ_ADM_LIST_USERS, RES_ADM_LIST_USERS, sync_users, ui);
        start_live_reload_users(ui);
    }
}

static GtkWidget *stat_card(const char *title, GtkWidget *value) {
    GtkWidget *card = ui_dashboard_card();
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(title, "muted"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), value, FALSE, FALSE, 0);
    return card;
}

static GtkWidget *create_stats_page(ReviewBoard *board, size_t users, size_t running, gboolean preview) {
    static const double scores[] = {3.5, 5, 5.5, 6, 6.5, 6.5, 7, 7, 7.5, 8, 8, 8.5, 9, 9.5, 10};
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label("Thống kê hệ thống", "page-title"), FALSE, FALSE, 0);
    if (!preview) {
        gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label("Chưa có dữ liệu thống kê.", "muted"), FALSE, FALSE, 0);
        return page;
    }
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_set_homogeneous(GTK_BOX(row), TRUE);
    char *user_count = g_strdup_printf("%zu", users);
    char *running_count = g_strdup_printf("%zu", running);
    board->pending_stat = ui_dashboard_label("", "stat-value");
    board->users_stat = ui_dashboard_label(user_count, "stat-value");
    board->running_stat = ui_dashboard_label(running_count, "stat-value");
    gtk_widget_set_name(board->pending_stat, "admin-pending-stat");
    update_pending_stat(board);
    gtk_box_pack_start(GTK_BOX(row), stat_card("Tài khoản", board->users_stat), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), stat_card("Phòng đang thi", board->running_stat), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), stat_card("Câu chờ duyệt", board->pending_stat), TRUE, TRUE, 0);
    g_free(user_count);
    g_free(running_count);
    gtk_box_pack_start(GTK_BOX(page), row, FALSE, FALSE, 0);

    GtkWidget *card = ui_dashboard_card();
    GtkWidget *chart = ui_distribution_create();
    ui_distribution_set_scores(chart, scores, G_N_ELEMENTS(scores));
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Phổ điểm các bài nộp mẫu", "card-title"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), chart, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), card, FALSE, FALSE, 0);
    return page;
}

static GtkWidget *create_admin_dashboard(gboolean preview, ClientSession *session, const GPtrArray *live_rooms) {
    static const char *const user_groups[] = {"Tất cả vai trò", "Quản trị viên", "Giảng viên", "Sinh viên", NULL};
    static const char *const room_groups[] = {"Tất cả trạng thái", "Chưa bắt đầu", "Đang thi", "Đã kết thúc", "Đã hủy", NULL};
    static const char *const log_groups[] = {"Tất cả hoạt động", "Tài khoản", "Phòng thi", "Duyệt câu hỏi", NULL};
    static const char *const user_columns[] = {"Tài khoản", "Họ và tên", "Vai trò", "Trạng thái", "Phiên", "Mật khẩu tạm", NULL};
    static const char *const room_columns[] = {"Phòng thi", "Môn học", "Giảng viên", "Trạng thái", "Đã nộp", NULL};
    static const char *const log_columns[] = {"Thời điểm", "Tài khoản", "Hoạt động", "Đối tượng", "Ghi chú", NULL};
    static const AdminRow users[] = {
        {1, {"admin01", "Quản trị NetQuiz", "Quản trị viên", "Hoạt động", "Đang kết nối", ""}},
        {2, {"teacher01", "Nguyễn Thu Hà", "Giảng viên", "Hoạt động", "Đang kết nối", ""}},
        {3, {"student01", "Trần Minh Anh", "Sinh viên", "Hoạt động", "Đang kết nối", ""}},
        {3, {"student02", "Lê Hoàng Nam", "Sinh viên", "Đã khóa", "Ngoại tuyến", ""}},
    };
    static const AdminRow rooms[] = {
        {1, {"Kiểm tra giữa kỳ", "Lập trình mạng", "teacher01", "Chưa bắt đầu", "0/2"}},
        {2, {"Kiểm tra chương 3", "Mạng máy tính", "teacher01", "Đang thi", "7/20"}},
        {3, {"Kiểm tra chương 2", "Mạng máy tính", "teacher01", "Đã kết thúc", "14/14"}},
        {4, {"Kiểm tra bổ sung", "Lập trình mạng", "teacher01", "Đã hủy", "0/6"}},
    };
    static const AdminRow activity[] = {
        {3, {"2026-11-09 10:25", "teacher01", "Gửi duyệt câu hỏi", "Q-103", "Chờ quản trị viên duyệt"}},
        {2, {"2026-11-09 10:00", "teacher01", "Bắt đầu phòng", "Kiểm tra chương 3", "Thành công"}},
        {1, {"2026-11-09 09:52", "student01", "Đăng nhập", "student01", "Thành công"}},
        {3, {"2026-11-08 14:20", "admin01", "Phê duyệt câu hỏi", "Q-101", "Đã duyệt"}},
    };
    static const ReviewQuestion questions[] = {
        {"Q-103", "Lời gọi nào giúp theo dõi nhiều socket cùng lúc?",
         "Q-103 · Lập trình mạng · Luyện tập · teacher01",
         "A. select() (đáp án đúng)\nB. listen()\nC. socket()\nD. bind()",
         "select() theo dõi các file descriptor sẵn sàng để thực hiện I/O."},
        {"Q-104", "TCP xác định ranh giới giữa các thông điệp ứng dụng bằng cách nào?",
         "Q-104 · Lập trình mạng · Thi chính thức · teacher01",
         "A. Theo mỗi lần send()\nB. Theo mỗi segment\nC. Ứng dụng tự đóng khung (đáp án đúng)\nD. Theo kích thước bộ đệm",
         "TCP cung cấp dòng byte. Ứng dụng dùng header độ dài hoặc quy tắc đóng khung riêng."},
    };

    GtkListStore *user_store = create_admin_store();
    GtkListStore *room_store = create_admin_store();
    GtkListStore *log_store = create_admin_store();
    size_t running = 0;
    if (preview) {
        for (size_t i = 0; i < G_N_ELEMENTS(users); ++i)
            insert_admin_row(user_store, &users[i], -1);
        for (size_t i = 0; i < G_N_ELEMENTS(rooms); ++i) {
            insert_admin_row(room_store, &rooms[i], -1);
            running += rooms[i].group == ROOM_RUNNING + 1;
        }
        for (size_t i = 0; i < G_N_ELEMENTS(activity); ++i)
            insert_admin_row(log_store, &activity[i], -1);
    }

    if (live_rooms) running = load_admin_rooms(room_store, live_rooms);
    GtkStack *stack;
    GtkWidget *dashboard = ui_dashboard_create("Quản trị viên", preview, &stack);
    gtk_widget_set_name(GTK_WIDGET(stack), "admin-pages");
    ReviewBoard *board = g_new0(ReviewBoard, 1);
    board->logs = log_store;
    board->pending = preview ? G_N_ELEMENTS(questions) : 0;
    g_object_set_data_full(G_OBJECT(dashboard), "admin-review-board", board, free_review_board);

    GtkWidget *people = admin_table_page("admin-users", "Quản lý người dùng", "Tìm tài khoản hoặc họ tên", user_groups, user_columns, user_store);
    GtkWidget *exam_rooms = admin_table_page("admin-rooms", "Phòng thi toàn hệ thống", "Tìm phòng thi hoặc môn học", room_groups, room_columns, room_store);
    GtkWidget *logs = session ? ui_logs_create(session) : admin_table_page("admin-logs", "Nhật ký hoạt động", "Tìm hoạt động, tài khoản hoặc đối tượng", log_groups, log_columns, log_store);
    if (preview) {
        add_admin_actions(people, user_store, board, FALSE, NULL);
        add_admin_actions(exam_rooms, room_store, board, TRUE, NULL);
    } else if (session) {
        add_admin_actions(people, user_store, board, FALSE, session);
        add_admin_actions(exam_rooms, room_store, board, TRUE, session);
    }
    ui_dashboard_add_page(stack, people, "users", "Người dùng");
    ui_dashboard_add_page(stack, exam_rooms, "rooms", "Phòng thi");
    if (session) ui_dashboard_add_page(stack, ui_subjects_create(session), "subjects", "Môn học");
    ui_dashboard_add_page(stack, session ? ui_questions_create(session) : create_review_page(board, questions, board->pending), "review", "Duyệt câu hỏi");
    ui_dashboard_add_page(stack, logs, "logs", "Nhật ký");
    ui_dashboard_add_page(stack, session ? ui_stats_create(session) : create_stats_page(board, G_N_ELEMENTS(users), running, preview), "stats", "Thống kê");
    g_object_unref(user_store);
    g_object_unref(room_store);
    return dashboard;
}

GtkWidget *ui_admin_live_create(ClientSession *session, const GPtrArray *rooms) {
    return create_admin_dashboard(FALSE, session, rooms);
}

GtkWidget *ui_admin_create(void) {
    return create_admin_dashboard(FALSE, NULL, NULL);
}

GtkWidget *ui_admin_preview_create(void) {
    return create_admin_dashboard(TRUE, NULL, NULL);
}
