#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_forms.h"
#include "ui_room_rpc.h"

typedef struct {
    GtkStack *flow, *tabs;
    GtkWidget *dashboard, *stage, *history, *joined;
    GArray *results;
    char *student;
} StudentPreview;

static void on_join_room(GtkButton *button, gpointer data);

static GtkWidget *room_card(const UiStudentRoom *room, StudentPreview *preview) {
    GtkWidget *card = ui_dashboard_card();
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    GtkWidget *description = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *title = ui_dashboard_label(room->name, "card-title");
    char *details = g_strdup_printf("%s  ·  %u phút", room->subject, room->minutes);
    GtkWidget *subtitle = ui_dashboard_label(details, "muted");
    g_free(details);
    gtk_box_pack_start(GTK_BOX(description), title, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(description), subtitle, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), description, TRUE, TRUE, 0);
    GtkWidget *status = ui_dashboard_room_status(room->state);
    gtk_box_pack_end(GTK_BOX(row), status, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), row, FALSE, FALSE, 0);
    if (preview && room->state == ROOM_WAITING) {
        GtkWidget *join = gtk_button_new_with_label("Tham gia phòng");
        gtk_widget_set_name(join, "student-join");
        gtk_widget_set_halign(join, GTK_ALIGN_START);
        gtk_style_context_add_class(gtk_widget_get_style_context(join), GTK_STYLE_CLASS_SUGGESTED_ACTION);
        g_object_set_data(G_OBJECT(join), "student-room", (gpointer)room);
        g_object_set_data(G_OBJECT(join), "student-room-status", status);
        g_signal_connect(join, "clicked", G_CALLBACK(on_join_room), preview);
        gtk_box_pack_start(GTK_BOX(card), join, FALSE, FALSE, 0);
    }
    return card;
}

static GtkWidget *create_rooms_page(const UiStudentRoom *rooms, size_t count, StudentPreview *preview) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label("Phòng thi được chỉ định", "page-title"), FALSE, FALSE, 0);
    if (count == 0) {
        GtkWidget *empty = ui_dashboard_card();
        GtkWidget *label = ui_dashboard_label("Bạn chưa được chỉ định phòng thi nào.", "muted");
        gtk_box_pack_start(GTK_BOX(empty), label, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(page), empty, FALSE, FALSE, 0);
    }
    for (size_t i = 0; i < count; ++i)
        gtk_box_pack_start(GTK_BOX(page), room_card(&rooms[i], preview), FALSE, FALSE, 0);
    return page;
}

static GtkWidget *result_table(const UiStudentResult *results, size_t count) {
    enum { RESULT_NAME, RESULT_MODE, RESULT_DATE, RESULT_CORRECT, RESULT_SCORE, COLUMN_COUNT };
    const char *titles[] = {"Bài làm", "Chế độ", "Ngày nộp", "Số câu đúng", "Điểm / 10"};
    const int widths[] = {220, 132, 112, 112, 94};
    GtkListStore *store = gtk_list_store_new(COLUMN_COUNT,
        G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    for (size_t i = count; i > 0; --i) {
        const UiStudentResult *result = &results[i - 1];
        char correct[32], score[32];
        g_snprintf(correct, sizeof(correct), "%u/%u", result->correct, result->total);
        g_snprintf(score, sizeof(score), "%.2f", result->score);
        gtk_list_store_insert_with_values(store, NULL, -1,
            RESULT_NAME, result->name, RESULT_MODE, result->practice ? "Luyện tập" : "Thi chính thức",
            RESULT_DATE, result->submitted_on, RESULT_CORRECT, correct, RESULT_SCORE, score, -1);
    }

    GtkWidget *table = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);
    gtk_widget_set_name(table, "student-result-table");
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(table), FALSE);
    for (int i = 0; i < COLUMN_COUNT; ++i) {
        GtkCellRenderer *renderer = gtk_cell_renderer_text_new();
        g_object_set(renderer, "xpad", 9, "ypad", 7, NULL);
        GtkTreeViewColumn *column = gtk_tree_view_column_new_with_attributes(titles[i], renderer, "text", i, NULL);
        gtk_tree_view_column_set_min_width(column, widths[i]);
        gtk_tree_view_column_set_expand(column, i == RESULT_NAME);
        gtk_tree_view_column_set_resizable(column, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(table), column);
    }
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 250);
    gtk_container_add(GTK_CONTAINER(scroll), table);
    return scroll;
}

static GtkWidget *create_history_page(const UiStudentResult *results, size_t count) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label("Lịch sử kết quả", "page-title"), FALSE, FALSE, 0);
    if (count == 0) {
        GtkWidget *empty = ui_dashboard_card();
        GtkWidget *label = ui_dashboard_label("Kết quả bài thi và bài luyện tập sẽ xuất hiện tại đây.", "muted");
        gtk_box_pack_start(GTK_BOX(empty), label, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(page), empty, FALSE, FALSE, 0);
        return page;
    }

    UiScorePoint *points = g_new(UiScorePoint, count);
    for (size_t i = 0; i < count; ++i) {
        points[i].score = results[i].score;
        g_strlcpy(points[i].label, results[i].submitted_on, sizeof(points[i].label));
    }
    GtkWidget *chart = ui_charts_create(points, count);
    g_free(points);
    GtkWidget *progress = ui_dashboard_card();
    gtk_box_pack_start(GTK_BOX(progress), ui_dashboard_label("Tiến độ điểm", "card-title"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(progress), chart, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), progress, FALSE, FALSE, 0);

    GtkWidget *history = ui_dashboard_card();
    gtk_box_pack_start(GTK_BOX(history), ui_dashboard_label("Bài đã nộp", "card-title"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(history), result_table(results, count), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), history, FALSE, FALSE, 0);
    return page;
}

static GtkWidget *create_dashboard(const UiStudentRoom *rooms, size_t room_count,
                                   const UiStudentResult *results, size_t result_count, StudentPreview *preview) {
    GtkStack *stack;
    GtkWidget *dashboard = ui_dashboard_create("Sinh viên", preview != NULL, &stack);
    gtk_widget_set_name(GTK_WIDGET(stack), "student-pages");
    ui_dashboard_add_page(stack, create_rooms_page(rooms, room_count, preview), "rooms", "Phòng thi");
    GtkWidget *history = create_history_page(results, result_count);
    if (preview) {
        preview->tabs = stack;
        preview->history = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_box_pack_start(GTK_BOX(preview->history), history, FALSE, FALSE, 0);
        history = preview->history;
    }
    ui_dashboard_add_page(stack, history, "history", "Lịch sử kết quả");
    return dashboard;
}

GtkWidget *ui_student_create(const UiStudentRoom *rooms, size_t room_count,
                             const UiStudentResult *results, size_t result_count) {
    return create_dashboard(rooms, room_count, results, result_count, NULL);
}

static void student_show_stage(StudentPreview *preview, GtkWidget *stage) {
    GtkWidget *old = preview->stage;
    preview->stage = stage;
    gtk_container_add(GTK_CONTAINER(preview->flow), stage);
    gtk_widget_show_all(stage);
    gtk_stack_set_visible_child(preview->flow, stage);
    if (old) gtk_widget_destroy(old);
}

static void student_back(gpointer data) {
    StudentPreview *preview = data;
    GtkWidget *stage = preview->stage;
    preview->stage = NULL;
    gtk_stack_set_visible_child(preview->flow, preview->dashboard);
    gtk_widget_destroy(stage);
}

static void on_leave_lobby(GtkButton *button, gpointer data) {
    (void)button;
    student_back(data);
}

static void clear_student_result(gpointer data) {
    UiStudentResult *result = data;
    g_free((gpointer)result->name);
    g_free((gpointer)result->submitted_on);
}

static void on_student_result(const char *title, gboolean practice, unsigned correct, unsigned total, gpointer data) {
    StudentPreview *preview = data;
    if (!practice && preview->joined) {
        GtkWidget *status = g_object_get_data(G_OBJECT(preview->joined), "student-room-status");
        gtk_label_set_text(GTK_LABEL(status), "Đã kết thúc");
        GtkStyleContext *style = gtk_widget_get_style_context(status);
        gtk_style_context_remove_class(style, "positive");
        gtk_style_context_add_class(style, "neutral");
        gtk_button_set_label(GTK_BUTTON(preview->joined), "Đã nộp bài");
        gtk_widget_set_sensitive(preview->joined, FALSE);
        preview->joined = NULL;
    }
    GDateTime *now = g_date_time_new_now_local();
    UiStudentResult result = {
        g_strdup(title), g_date_time_format(now, "%Y-%m-%d"), practice, correct, total, 10.0 * correct / total
    };
    g_date_time_unref(now);
    g_array_append_val(preview->results, result);
    GList *children = gtk_container_get_children(GTK_CONTAINER(preview->history));
    gtk_widget_destroy(GTK_WIDGET(children->data));
    g_list_free(children);
    GtkWidget *history = create_history_page((const UiStudentResult *)preview->results->data, preview->results->len);
    gtk_box_pack_start(GTK_BOX(preview->history), history, FALSE, FALSE, 0);
    gtk_widget_show_all(history);
    gtk_stack_set_visible_child_name(preview->tabs, "history");
}

typedef struct {
    ClientSession *session;
    GtkStack *flow, *tabs;
    GtkWidget *rooms, *history, *stage, *exam, *status, *notice, *joined;
    GArray *results;
    ExamLink *link;
    guint source;
    char *title;
} LiveStudent;

static void live_back(gpointer data) {
    LiveStudent *ui = data;
    gtk_stack_set_visible_child_name(ui->flow, "dashboard");
    gtk_widget_destroy(ui->stage);
    ui->stage = ui->exam = NULL;
    GtkWidget *logout = g_object_get_data(G_OBJECT(ui->flow), "live-logout");
    if (logout) gtk_widget_set_sensitive(logout, TRUE);
}

static void live_back_clicked(GtkButton *button, gpointer data) {
    (void)button;
    live_back(data);
}

static void live_history(LiveStudent *ui, const ExamEvent *event) {
    GDateTime *now = g_date_time_new_now_local();
    UiStudentResult result = {g_strdup(ui->title), g_date_time_format(now, "%Y-%m-%d"),
                              FALSE, event->correct, event->total, event->score};
    g_date_time_unref(now);
    g_array_append_val(ui->results, result);
    GtkWidget *old = gtk_bin_get_child(GTK_BIN(ui->history));
    if (old) gtk_widget_destroy(old);
    GtkWidget *page = create_history_page((const UiStudentResult *)ui->results->data, ui->results->len);
    gtk_container_add(GTK_CONTAINER(ui->history), page);
    gtk_widget_show_all(page);
    gtk_stack_set_visible_child_name(ui->tabs, "history");
}

/* GTK chỉ xử lý sự kiện đã được worker nhận và kiểm tra. */
static gboolean live_events(gpointer data) {
    LiveStudent *ui = data;
    ExamEvent *event;
    while ((event = exam_link_next(ui->link))) {
        if (event->type == EXAM_READY) {
            if (ui->exam) gtk_widget_destroy(ui->exam);
            ui->exam = ui_exam_live_create(ui->title, ui->session->full_name, event->paper,
                                          ui->link, live_back, ui);
            event->paper = NULL;
            gtk_box_pack_start(GTK_BOX(ui->stage), ui->exam, TRUE, TRUE, 0);
            gtk_widget_show_all(ui->exam);
            gtk_widget_hide(ui->status);
        } else if (event->type == EXAM_SCORE || event->type == EXAM_CANCELLED || event->type == EXAM_FAILED) {
            if (event->type != EXAM_FAILED) {
                gtk_button_set_label(GTK_BUTTON(ui->joined),
                                     event->type == EXAM_SCORE ? "Đã nộp bài" : "Phòng đã hủy");
                gtk_widget_set_sensitive(ui->joined, FALSE);
            }
            ui->joined = NULL;
            if (event->type == EXAM_SCORE) {
                live_history(ui, event);
                if (ui->exam) ui_exam_live_event(ui->exam, event);
            }
            if (event->type != EXAM_SCORE || !ui->exam) {
                if (ui->exam) gtk_widget_hide(ui->exam);
                gtk_label_set_text(GTK_LABEL(ui->status), event->message);
                gtk_widget_show(ui->status);
                GtkWidget *back = gtk_button_new_with_label("Về dashboard");
                g_signal_connect(back, "clicked", G_CALLBACK(live_back_clicked), ui);
                gtk_box_pack_start(GTK_BOX(ui->stage), back, FALSE, FALSE, 0);
                gtk_widget_show(back);
            }
            exam_link_stop(ui->link, ui->session);
            ui->link = NULL;
            ui->source = 0;
            exam_event_free(event);
            return G_SOURCE_REMOVE;
        } else if (ui->exam) ui_exam_live_event(ui->exam, event);
        else gtk_label_set_text(GTK_LABEL(ui->status), event->message);
        exam_event_free(event);
    }
    return G_SOURCE_CONTINUE;
}

static void live_join(GtkButton *button, gpointer data) {
    LiveStudent *ui = data;
    if (ui->link) return;
    const char *id = g_object_get_data(G_OBJECT(button), "room-id");
    ui->link = exam_link_start(ui->session, id);
    if (!ui->link) {
        gtk_label_set_text(GTK_LABEL(ui->notice), "Mất kết nối. Hãy đăng nhập lại.");
        return;
    }
    g_free(ui->title);
    ui->joined = GTK_WIDGET(button);
    ui->title = g_strdup(g_object_get_data(G_OBJECT(button), "room-title"));
    GtkWidget *logout = g_object_get_data(G_OBJECT(ui->flow), "live-logout");
    if (logout) gtk_widget_set_sensitive(logout, FALSE);
    ui->stage = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    GtkWidget *card = ui_dashboard_card();
    gtk_container_set_border_width(GTK_CONTAINER(card), 24);
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(ui->title, "page-title"), FALSE, FALSE, 0);
    ui->status = ui_dashboard_label("Đang tham gia phòng…", "muted");
    gtk_widget_set_name(ui->status, "student-lobby");
    gtk_box_pack_start(GTK_BOX(card), ui->status, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ui->stage), card, FALSE, FALSE, 0);
    gtk_stack_add_named(ui->flow, ui->stage, "stage");
    gtk_widget_show_all(ui->stage);
    gtk_stack_set_visible_child(ui->flow, ui->stage);
    ui->source = g_timeout_add(50, live_events, ui);
}

static void live_rooms(LiveStudent *ui, const GPtrArray *rooms) {
    GtkWidget *old = gtk_bin_get_child(GTK_BIN(ui->rooms));
    if (old) gtk_widget_destroy(old);
    GtkWidget *list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(list), ui_dashboard_label("Phòng thi được chỉ định", "page-title"), FALSE, FALSE, 0);
    if (!rooms->len)
        gtk_box_pack_start(GTK_BOX(list), ui_dashboard_label("Bạn chưa được chỉ định phòng thi nào.", "muted"), FALSE, FALSE, 0);
    for (guint i = 0; i < rooms->len; ++i) {
        const UiLiveRoom *room = g_ptr_array_index(rooms, i);
        UiStudentRoom info = {room->name, room->subject, room->minutes, room->state};
        GtkWidget *card = room_card(&info, NULL);
        if (room->state == ROOM_WAITING) {
            GtkWidget *join = gtk_button_new_with_label("Tham gia phòng");
            gtk_widget_set_name(join, "student-join");
            gtk_widget_set_halign(join, GTK_ALIGN_START);
            gtk_style_context_add_class(gtk_widget_get_style_context(join), GTK_STYLE_CLASS_SUGGESTED_ACTION);
            g_object_set_data_full(G_OBJECT(join), "room-id", g_strdup(room->id), g_free);
            g_object_set_data_full(G_OBJECT(join), "room-title", g_strdup(room->name), g_free);
            g_signal_connect(join, "clicked", G_CALLBACK(live_join), ui);
            gtk_box_pack_start(GTK_BOX(card), join, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(list), card, FALSE, FALSE, 0);
    }
    gtk_container_add(GTK_CONTAINER(ui->rooms), list);
    gtk_widget_show_all(list);
}

static void live_refresh(GtkButton *button, gpointer data) {
    LiveStudent *ui = data;
    const char *error = NULL;
    GPtrArray *rooms = ui_room_list(GTK_WIDGET(button), ui->session, &error);
    if (rooms) {
        live_rooms(ui, rooms);
        g_ptr_array_unref(rooms);
    }
    gtk_label_set_text(GTK_LABEL(ui->notice), error ? error : "");
}

static void destroy_live_student(GtkWidget *widget, gpointer data) {
    (void)widget;
    LiveStudent *ui = data;
    if (ui->source) g_source_remove(ui->source);
    exam_link_stop(ui->link, NULL);
    g_array_unref(ui->results);
    g_free(ui->title);
    g_free(ui);
}

GtkWidget *ui_student_live_create(ClientSession *session, const GPtrArray *rooms, const GString *history) {
    LiveStudent *ui = g_new0(LiveStudent, 1);
    ui->session = session;
    ui->results = g_array_new(FALSE, FALSE, sizeof(UiStudentResult));
    g_array_set_clear_func(ui->results, clear_student_result);
    const char *next = history->str, *end = next + history->len;
    while (next < end) {
        const char *fields[8];
        unsigned count = 0;
        while (count < G_N_ELEMENTS(fields) && next < end) {
            fields[count++] = next;
            next += strlen(next) + 1;
        }
        if (count != G_N_ELEMENTS(fields)) break;
        UiStudentResult result = {g_strdup(fields[1]), g_strdup(fields[3]), FALSE,
            (unsigned)g_ascii_strtoull(fields[4], NULL, 10), (unsigned)g_ascii_strtoull(fields[5], NULL, 10),
            g_ascii_strtod(fields[6], NULL)};
        g_array_prepend_val(ui->results, result);
    }
    ui->flow = GTK_STACK(gtk_stack_new());
    GtkWidget *dashboard = ui_dashboard_create("Sinh viên", FALSE, &ui->tabs);
    gtk_widget_set_name(GTK_WIDGET(ui->tabs), "student-pages");
    gtk_stack_add_named(ui->flow, dashboard, "dashboard");
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    GtkWidget *refresh = gtk_button_new_with_label("Làm mới danh sách");
    gtk_widget_set_halign(refresh, GTK_ALIGN_END);
    g_signal_connect(refresh, "clicked", G_CALLBACK(live_refresh), ui);
    gtk_box_pack_start(GTK_BOX(page), refresh, FALSE, FALSE, 0);
    ui->notice = ui_dashboard_label("", "muted");
    gtk_box_pack_start(GTK_BOX(page), ui->notice, FALSE, FALSE, 0);
    ui->rooms = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(ui->rooms), GTK_SHADOW_NONE);
    gtk_box_pack_start(GTK_BOX(page), ui->rooms, FALSE, FALSE, 0);
    live_rooms(ui, rooms);
    ui_dashboard_add_page(ui->tabs, page, "rooms", "Phòng thi");
    ui->history = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(ui->history), GTK_SHADOW_NONE);
    gtk_container_add(GTK_CONTAINER(ui->history),
        create_history_page((const UiStudentResult *)ui->results->data, ui->results->len));
    ui_dashboard_add_page(ui->tabs, ui->history, "history", "Lịch sử kết quả");
    g_signal_connect(ui->flow, "destroy", G_CALLBACK(destroy_live_student), ui);
    return GTK_WIDGET(ui->flow);
}

static void on_start_mock_room(GtkButton *button, gpointer data) {
    StudentPreview *preview = data;
    const UiStudentRoom *room = g_object_get_data(G_OBJECT(button), "student-room");
    GtkWidget *exam = ui_exam_preview_create(room->name, preview->student, room->minutes, FALSE, 0, 5,
                                              on_student_result, student_back, preview);
    student_show_stage(preview, exam);
}

static void on_join_room(GtkButton *button, gpointer data) {
    StudentPreview *preview = data;
    preview->joined = GTK_WIDGET(button);
    const UiStudentRoom *room = g_object_get_data(G_OBJECT(button), "student-room");
    GtkWidget *stage = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    ui_dashboard_apply_style(stage);
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_style_context_add_class(gtk_widget_get_style_context(header), "dashboard-header");
    gtk_box_pack_start(GTK_BOX(header), ui_dashboard_label("NetQuiz · Sảnh chờ", "dashboard-brand"), TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(header), ui_dashboard_label("Dữ liệu mẫu", "preview-note"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(stage), header, FALSE, FALSE, 0);
    GtkWidget *card = ui_dashboard_card();
    gtk_widget_set_margin_start(card, 28);
    gtk_widget_set_margin_end(card, 28);
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(room->name, "page-title"), FALSE, FALSE, 0);
    char *description = g_strdup_printf("%s  ·  %u phút  ·  %s", room->subject, room->minutes, preview->student);
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(description, "muted"), FALSE, FALSE, 0);
    g_free(description);
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Đã vào sảnh. Đang chờ giảng viên bắt đầu.", "muted"), FALSE, FALSE, 0);
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *leave = gtk_button_new_with_label("Rời sảnh");
    GtkWidget *start = gtk_button_new_with_label("Mô phỏng giảng viên bắt đầu");
    gtk_widget_set_name(start, "student-lobby-start");
    gtk_style_context_add_class(gtk_widget_get_style_context(start), GTK_STYLE_CLASS_SUGGESTED_ACTION);
    g_object_set_data(G_OBJECT(start), "student-room", (gpointer)room);
    g_signal_connect(leave, "clicked", G_CALLBACK(on_leave_lobby), preview);
    g_signal_connect(start, "clicked", G_CALLBACK(on_start_mock_room), preview);
    gtk_box_pack_start(GTK_BOX(actions), leave, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(actions), start, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), actions, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(stage), card, FALSE, FALSE, 0);
    student_show_stage(preview, stage);
}

static void on_practice_setup(GtkButton *button, gpointer data) {
    StudentPreview *preview = data;
    UiForm form = ui_form_create(GTK_WIDGET(button), "Cấu hình bài luyện tập", "Bắt đầu");
    const char *subjects[] = {"Lập trình mạng"};
    const char *levels[] = {"Trộn độ khó", "Dễ", "Trung bình", "Khó"};
    const char *sizes[] = {"10 câu", "20 câu", "30 câu"};
    ui_form_combo(&form, "Môn học", subjects, G_N_ELEMENTS(subjects));
    GtkComboBoxText *difficulty = ui_form_combo(&form, "Độ khó", levels, G_N_ELEMENTS(levels));
    GtkComboBoxText *count = ui_form_combo(&form, "Số câu", sizes, G_N_ELEMENTS(sizes));
    GtkSpinButton *duration = ui_form_spin(&form, "Thời gian (phút)", 5, 120, 20);
    gtk_widget_show_all(gtk_dialog_get_content_area(GTK_DIALOG(form.dialog)));
    GtkWidget *exam = NULL;
    while (gtk_dialog_run(GTK_DIALOG(form.dialog)) == GTK_RESPONSE_ACCEPT) {
        int level = gtk_combo_box_get_active(GTK_COMBO_BOX(difficulty));
        unsigned requested = 10 * (1 + gtk_combo_box_get_active(GTK_COMBO_BOX(count)));
        unsigned available = ui_practice_available(level);
        if (requested > available) {
            char *message = g_strdup_printf("Độ khó này có %u câu mẫu. Hãy chọn ít câu hơn hoặc trộn độ khó.", available);
            gtk_label_set_text(form.status, message);
            g_free(message);
            continue;
        }
        exam = ui_exam_preview_create("Luyện tập Lập trình mạng", preview->student,
                                       (unsigned)gtk_spin_button_get_value_as_int(duration), TRUE, level, requested,
                                       on_student_result, student_back, preview);
        break;
    }
    gtk_widget_destroy(form.dialog);
    if (exam) student_show_stage(preview, exam);
}

static GtkWidget *create_practice_page(StudentPreview *preview) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label("Luyện tập", "page-title"), FALSE, FALSE, 0);
    GtkWidget *card = ui_dashboard_card();
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Lập trình mạng", "card-title"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Chọn độ khó, số câu và thời lượng. Đáp án và giải thích mở sau khi nộp.", "muted"), FALSE, FALSE, 0);
    GtkWidget *button = gtk_button_new_with_label("Chọn bài luyện tập");
    gtk_widget_set_name(button, "student-practice-config");
    gtk_widget_set_halign(button, GTK_ALIGN_START);
    gtk_style_context_add_class(gtk_widget_get_style_context(button), GTK_STYLE_CLASS_SUGGESTED_ACTION);
    g_signal_connect(button, "clicked", G_CALLBACK(on_practice_setup), preview);
    gtk_box_pack_start(GTK_BOX(card), button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), card, FALSE, FALSE, 0);
    return page;
}

static void free_student_preview(gpointer data) {
    StudentPreview *preview = data;
    g_array_unref(preview->results);
    g_free(preview->student);
    g_free(preview);
}

GtkWidget *ui_student_preview_for(const char *student) {
    static const UiStudentRoom rooms[] = {
        {"Kiểm tra giữa kỳ", "Lập trình mạng", 45, ROOM_WAITING},
        {"Kiểm tra chương 3", "Mạng máy tính", 30, ROOM_RUNNING},
        {"Kiểm tra chương 2", "Mạng máy tính", 30, ROOM_FINISHED},
        {"Kiểm tra bổ sung", "Lập trình mạng", 25, ROOM_CANCELLED},
    };
    static const UiStudentResult results[] = {
        {"TCP và UDP", "2026-10-19", TRUE, 12, 20, 6.0},
        {"Đóng khung thông điệp TCP", "2026-10-26", TRUE, 15, 20, 7.5},
        {"Kiểm tra chương 2", "2026-11-02", FALSE, 14, 20, 7.0},
        {"Socket non-blocking", "2026-11-09", TRUE, 17, 20, 8.5},
    };
    StudentPreview *preview = g_new0(StudentPreview, 1);
    preview->student = g_strdup(student);
    preview->results = g_array_new(FALSE, FALSE, sizeof(UiStudentResult));
    g_array_set_clear_func(preview->results, clear_student_result);
    for (size_t i = 0; i < G_N_ELEMENTS(results); ++i) {
        UiStudentResult copy = results[i];
        copy.name = g_strdup(copy.name);
        copy.submitted_on = g_strdup(copy.submitted_on);
        g_array_append_val(preview->results, copy);
    }
    preview->flow = GTK_STACK(gtk_stack_new());
    preview->dashboard = create_dashboard(rooms, G_N_ELEMENTS(rooms), results, G_N_ELEMENTS(results), preview);
    ui_dashboard_add_page(preview->tabs, create_practice_page(preview), "practice", "Luyện tập");
    gtk_stack_add_named(preview->flow, preview->dashboard, "dashboard");
    g_object_set_data_full(G_OBJECT(preview->flow), "student-preview", preview, free_student_preview);
    return GTK_WIDGET(preview->flow);
}

GtkWidget *ui_student_preview_create(void) {
    return ui_student_preview_for("Sinh viên mẫu");
}
