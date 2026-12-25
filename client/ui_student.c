#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_forms.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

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

typedef struct {
    ClientSession *session;
    GtkStack *flow;
    GtkWidget *dashboard;
    GtkWidget *stage;
    GtkComboBoxText *subject_combo;
    GtkComboBoxText *diff_combo;
    GtkComboBoxText *count_combo;
    GtkSpinButton *duration_spin;
    GtkWidget *start_btn;
    GtkLabel *status;
    GArray *subject_codes;
    UiExamBackFunc on_after_practice;
    gpointer back_data;
    gint refs;
    gboolean closed;
    gboolean busy;
} LivePracticeUi;

static void release_practice_ui(LivePracticeUi *ui) {
    if (g_atomic_int_dec_and_test(&ui->refs)) {
        if (ui->subject_codes) {
            for (guint i = 0; i < ui->subject_codes->len; ++i)
                g_free(g_array_index(ui->subject_codes, char *, i));
            g_array_unref(ui->subject_codes);
        }
        g_free(ui);
    }
}

static void on_practice_ui_destroy(GtkWidget *widget, gpointer data) {
    (void)widget;
    LivePracticeUi *ui = data;
    ui->closed = TRUE;
    release_practice_ui(ui);
}

static void on_live_exam_back(gpointer data) {
    LivePracticeUi *ui = data;
    if (ui->closed) return;
    GtkWidget *old = ui->stage;
    ui->stage = NULL;
    gtk_stack_set_visible_child(ui->flow, ui->dashboard);
    if (old) gtk_widget_destroy(old);
    if (ui->on_after_practice) ui->on_after_practice(ui->back_data);
}

typedef struct {
    LivePracticeUi *ui;
    uint8_t opcode;
    char *fields[5];
    size_t field_count;
    char *subject_label;
    uint8_t res_opcode;
    char *res_payload;
    size_t res_len;
    int net_rc;
} PracticeNetJob;

static void free_practice_net_job(gpointer data) {
    PracticeNetJob *job = data;
    release_practice_ui(job->ui);
    for (size_t i = 0; i < 5; ++i) g_free(job->fields[i]);
    g_free(job->subject_label);
    g_free(job->res_payload);
    g_free(job);
}

static gboolean finish_practice_net_job(gpointer data) {
    PracticeNetJob *job = data;
    LivePracticeUi *ui = job->ui;
    if (ui->closed) return G_SOURCE_REMOVE;
    ui->busy = FALSE;
    if (ui->start_btn) gtk_widget_set_sensitive(ui->start_btn, TRUE);

    if (job->net_rc != 0 || job->res_opcode == RES_ERROR) {
        const char *msg = job->net_rc != 0 ? "Không kết nối được máy chủ."
            : (!g_strcmp0(job->res_payload, "DB_DISABLED") ? "Máy chủ đang chạy chế độ --no-db."
               : (job->res_payload && *job->res_payload ? job->res_payload : "Lỗi máy chủ."));
        gtk_label_set_text(ui->status, msg);
        return G_SOURCE_REMOVE;
    }

    if (job->field_count == 2 && !g_strcmp0(job->fields[1], "LIST_SUBJECTS") &&
        job->res_opcode == RES_PRACTICE) {
        enum { HEADER_F = 2, ROW_F = 3, MAX_ROWS = 100 };
        char *scratch = g_malloc0(MAX_PAYLOAD_SIZE + 1);
        const char **f = g_new0(const char *, HEADER_F + MAX_ROWS * ROW_F);
        size_t count = 0;
        if (protocol_unpack_fields((const uint8_t *)job->res_payload, job->res_len,
                                   scratch, MAX_PAYLOAD_SIZE + 1, f,
                                   HEADER_F + MAX_ROWS * ROW_F, &count) == 0 &&
            count >= HEADER_F && !g_strcmp0(f[0], "SUBJECTS")) {
            gtk_combo_box_text_remove_all(ui->subject_combo);
            for (guint i = 0; i < ui->subject_codes->len; ++i)
                g_free(g_array_index(ui->subject_codes, char *, i));
            g_array_set_size(ui->subject_codes, 0);
            int nrows = atoi(f[1]);
            if (nrows < 0) nrows = 0;
            if ((size_t)(HEADER_F + nrows * ROW_F) > count) nrows = (int)((count - HEADER_F) / ROW_F);
            for (int i = 0; i < nrows; ++i) {
                const char *code = f[HEADER_F + i * ROW_F + 0];
                const char *name = f[HEADER_F + i * ROW_F + 1];
                const char *qcnt = f[HEADER_F + i * ROW_F + 2];
                char *code_copy = g_strdup(code);
                g_array_append_val(ui->subject_codes, code_copy);
                char *label = g_strdup_printf("%s · %s (%s câu PRACTICE đã duyệt)", code, name, qcnt);
                gtk_combo_box_text_append_text(ui->subject_combo, label);
                g_free(label);
            }
            if (nrows > 0) {
                gtk_combo_box_set_active(GTK_COMBO_BOX(ui->subject_combo), 0);
                gtk_label_set_text(ui->status, "Sẵn sàng luyện tập. Câu hỏi được chọn từ ngân hàng APPROVED (PRACTICE).");
            } else {
                gtk_label_set_text(ui->status, "Chưa có môn học nào trong cơ sở dữ liệu.");
            }
        }
        g_free(f);
        g_free(scratch);
        return G_SOURCE_REMOVE;
    }

    if (job->res_opcode == RES_PRACTICE) {
        enum { HEADER_F = 3, ROW_F = 6, MAX_ROWS = 30 };
        char *scratch = g_malloc0(MAX_PAYLOAD_SIZE + 1);
        const char **f = g_new0(const char *, HEADER_F + MAX_ROWS * ROW_F);
        size_t count = 0;
        if (protocol_unpack_fields((const uint8_t *)job->res_payload, job->res_len,
                                   scratch, MAX_PAYLOAD_SIZE + 1, f,
                                   HEADER_F + MAX_ROWS * ROW_F, &count) == 0 && count >= 2) {
            if (!g_strcmp0(f[0], "0") && count >= HEADER_F) {
                unsigned dur_sec = (unsigned)atoi(f[1]);
                unsigned qcnt = (unsigned)atoi(f[2]);
                if (qcnt > MAX_ROWS) qcnt = MAX_ROWS;
                if ((size_t)(HEADER_F + qcnt * ROW_F) > count)
                    qcnt = (unsigned)((count - HEADER_F) / ROW_F);
                if (qcnt > 0) {
                    LiveExamQuestion *items = g_new0(LiveExamQuestion, qcnt);
                    for (unsigned i = 0; i < qcnt; ++i) {
                        const char **q = &f[HEADER_F + i * ROW_F];
                        items[i].id = atoi(q[0]);
                        items[i].prompt = (char *)q[1];
                        items[i].options[0] = (char *)q[2];
                        items[i].options[1] = (char *)q[3];
                        items[i].options[2] = (char *)q[4];
                        items[i].options[3] = (char *)q[5];
                    }
                    GtkWidget *old = ui->stage;
                    char *title = g_strdup_printf("Luyện tập · %s",
                                                  job->subject_label ? job->subject_label : "");
                    ui->stage = ui_exam_live_create(ui->session, title, 0, dur_sec,
                                                    items, qcnt, on_live_exam_back, ui);
                    g_free(title);
                    g_free(items);
                    gtk_container_add(GTK_CONTAINER(ui->flow), ui->stage);
                    gtk_widget_show_all(ui->stage);
                    gtk_stack_set_visible_child(ui->flow, ui->stage);
                    if (old) gtk_widget_destroy(old);
                    gtk_label_set_text(ui->status, "");
                }
            } else if (!g_strcmp0(f[1], "NO_PRACTICE_QUESTIONS")) {
                gtk_label_set_text(ui->status, "Chưa có câu hỏi PRACTICE đã được ADMIN duyệt cho môn/độ khó này.");
            } else {
                gtk_label_set_text(ui->status, f[1] ? f[1] : "Không khởi tạo được đề luyện tập.");
            }
        }
        g_free(f);
        g_free(scratch);
    }
    return G_SOURCE_REMOVE;
}

static void *practice_net_worker(void *data) {
    PracticeNetJob *job = data;
    const char *f[5];
    for (size_t i = 0; i < job->field_count; ++i) f[i] = job->fields[i];
    job->res_payload = g_malloc0(MAX_PAYLOAD_SIZE + 1);
    job->net_rc = client_session_request(job->ui->session, job->opcode, f, job->field_count,
                                         &job->res_opcode, job->res_payload,
                                         MAX_PAYLOAD_SIZE + 1, &job->res_len);
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, finish_practice_net_job, job, free_practice_net_job);
    return NULL;
}

static void submit_practice_job(LivePracticeUi *ui, const char *const *fields, size_t count,
                                const char *subject_label, const char *loading_msg) {
    if (!ui || !ui->session || ui->busy || count > 5) return;
    PracticeNetJob *job = g_new0(PracticeNetJob, 1);
    job->ui = ui;
    job->opcode = REQ_PRACTICE;
    job->field_count = count;
    for (size_t i = 0; i < count; ++i) job->fields[i] = g_strdup(fields[i] ? fields[i] : "");
    job->subject_label = g_strdup(subject_label);
    g_atomic_int_inc(&ui->refs);
    ui->busy = TRUE;
    if (ui->start_btn) gtk_widget_set_sensitive(ui->start_btn, FALSE);
    gtk_label_set_text(ui->status, loading_msg);
    pthread_t worker;
    if (pthread_create(&worker, NULL, practice_net_worker, job) != 0) {
        ui->busy = FALSE;
        if (ui->start_btn) gtk_widget_set_sensitive(ui->start_btn, TRUE);
        gtk_label_set_text(ui->status, "Không thể tạo luồng mạng.");
        free_practice_net_job(job);
    } else {
        pthread_detach(worker);
    }
}

static void on_live_practice_start(GtkButton *button, gpointer data) {
    (void)button;
    LivePracticeUi *ui = data;
    int idx = gtk_combo_box_get_active(GTK_COMBO_BOX(ui->subject_combo));
    if (idx < 0 || (guint)idx >= ui->subject_codes->len) {
        gtk_label_set_text(ui->status, "Hãy chọn môn học trước.");
        return;
    }
    const char *code = g_array_index(ui->subject_codes, char *, (guint)idx);
    int diff = gtk_combo_box_get_active(GTK_COMBO_BOX(ui->diff_combo));
    int num_q = 10 * (1 + gtk_combo_box_get_active(GTK_COMBO_BOX(ui->count_combo)));
    int dur_min = gtk_spin_button_get_value_as_int(ui->duration_spin);
    char diff_s[8], num_s[8], dur_s[8];
    g_snprintf(diff_s, sizeof(diff_s), "%d", diff);
    g_snprintf(num_s, sizeof(num_s), "%d", num_q);
    g_snprintf(dur_s, sizeof(dur_s), "%d", dur_min);
    const char *fields[] = {ui->session->token, code, diff_s, num_s, dur_s};
    submit_practice_job(ui, fields, 5, code, "Đang tạo đề luyện tập từ Supabase...");
}

GtkWidget *ui_practice_launcher_create(ClientSession *session, GtkStack *flow,
                                       GtkWidget *dashboard, UiExamBackFunc on_after_practice,
                                       gpointer back_data) {
    LivePracticeUi *ui = g_new0(LivePracticeUi, 1);
    ui->refs = 1;
    ui->session = session;
    ui->flow = flow;
    ui->dashboard = dashboard;
    ui->on_after_practice = on_after_practice;
    ui->back_data = back_data;
    ui->subject_codes = g_array_new(FALSE, FALSE, sizeof(char *));

    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(page), ui_dashboard_label("Luyện tập", "page-title"), FALSE, FALSE, 0);
    GtkWidget *card = ui_dashboard_card();
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Cấu hình đề luyện tập", "card-title"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(
        "Chỉ chọn câu hỏi APPROVED có mục đích PRACTICE. Điểm, đáp án và giải thích hiển thị sau khi nộp.",
        "muted"), FALSE, FALSE, 0);

    GtkGrid *grid = GTK_GRID(gtk_grid_new());
    gtk_grid_set_row_spacing(grid, 8);
    gtk_grid_set_column_spacing(grid, 14);
    ui->subject_combo = GTK_COMBO_BOX_TEXT(gtk_combo_box_text_new());
    ui->diff_combo = GTK_COMBO_BOX_TEXT(gtk_combo_box_text_new());
    ui->count_combo = GTK_COMBO_BOX_TEXT(gtk_combo_box_text_new());
    ui->duration_spin = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(5, 120, 5));
    gtk_spin_button_set_value(ui->duration_spin, 20);
    const char *levels[] = {"Trộn độ khó", "Dễ", "Trung bình", "Khó"};
    const char *sizes[] = {"10 câu", "20 câu", "30 câu"};
    for (size_t i = 0; i < G_N_ELEMENTS(levels); ++i)
        gtk_combo_box_text_append_text(ui->diff_combo, levels[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(ui->diff_combo), 0);
    for (size_t i = 0; i < G_N_ELEMENTS(sizes); ++i)
        gtk_combo_box_text_append_text(ui->count_combo, sizes[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(ui->count_combo), 0);

    gtk_grid_attach(grid, ui_dashboard_label("Môn học", "muted"), 0, 0, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(ui->subject_combo), 1, 0, 1, 1);
    gtk_grid_attach(grid, ui_dashboard_label("Độ khó", "muted"), 0, 1, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(ui->diff_combo), 1, 1, 1, 1);
    gtk_grid_attach(grid, ui_dashboard_label("Số câu", "muted"), 0, 2, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(ui->count_combo), 1, 2, 1, 1);
    gtk_grid_attach(grid, ui_dashboard_label("Thời gian (phút)", "muted"), 0, 3, 1, 1);
    gtk_grid_attach(grid, GTK_WIDGET(ui->duration_spin), 1, 3, 1, 1);
    gtk_box_pack_start(GTK_BOX(card), GTK_WIDGET(grid), FALSE, FALSE, 4);

    ui->start_btn = gtk_button_new_with_label("Bắt đầu luyện tập");
    gtk_widget_set_name(ui->start_btn, "live-practice-start");
    gtk_widget_set_halign(ui->start_btn, GTK_ALIGN_START);
    gtk_style_context_add_class(gtk_widget_get_style_context(ui->start_btn), GTK_STYLE_CLASS_SUGGESTED_ACTION);
    g_signal_connect(ui->start_btn, "clicked", G_CALLBACK(on_live_practice_start), ui);
    gtk_box_pack_start(GTK_BOX(card), ui->start_btn, FALSE, FALSE, 4);

    ui->status = GTK_LABEL(ui_dashboard_label("", "muted"));
    gtk_label_set_line_wrap(ui->status, TRUE);
    gtk_label_set_xalign(ui->status, 0);
    gtk_box_pack_start(GTK_BOX(card), GTK_WIDGET(ui->status), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), card, FALSE, FALSE, 0);
    g_signal_connect(page, "destroy", G_CALLBACK(on_practice_ui_destroy), ui);

    const char *list_fields[] = {session->token, "LIST_SUBJECTS"};
    submit_practice_job(ui, list_fields, 2, NULL, "Đang tải danh mục môn học...");
    return page;
}

typedef struct {
    ClientSession *session;
    GtkWidget *history_box;
    gint refs;
    gboolean closed;
} StudentLiveUi;

static void release_student_live_ui(StudentLiveUi *ui) {
    if (g_atomic_int_dec_and_test(&ui->refs)) g_free(ui);
}

static void on_student_live_destroy(GtkWidget *widget, gpointer data) {
    (void)widget;
    StudentLiveUi *ui = data;
    ui->closed = TRUE;
    release_student_live_ui(ui);
}

typedef struct {
    StudentLiveUi *ui;
    uint8_t res_opcode;
    char *res_payload;
    size_t res_len;
    int net_rc;
} HistoryNetJob;

static void free_history_net_job(gpointer data) {
    HistoryNetJob *job = data;
    release_student_live_ui(job->ui);
    g_free(job->res_payload);
    g_free(job);
}

static gboolean finish_history_net_job(gpointer data) {
    HistoryNetJob *job = data;
    StudentLiveUi *ui = job->ui;
    if (ui->closed) return G_SOURCE_REMOVE;
    if (job->net_rc != 0 || job->res_opcode != RES_VIEW_HISTORY) return G_SOURCE_REMOVE;

    enum { HEADER_F = 2, ROW_F = 6, MAX_ROWS = 50 };
    char *scratch = g_malloc0(MAX_PAYLOAD_SIZE + 1);
    const char **f = g_new0(const char *, HEADER_F + MAX_ROWS * ROW_F);
    size_t count = 0;
    if (protocol_unpack_fields((const uint8_t *)job->res_payload, job->res_len,
                               scratch, MAX_PAYLOAD_SIZE + 1, f,
                               HEADER_F + MAX_ROWS * ROW_F, &count) == 0 &&
        count >= HEADER_F && !g_strcmp0(f[0], "0")) {
        int nrows = atoi(f[1]);
        if (nrows < 0) nrows = 0;
        if ((size_t)(HEADER_F + nrows * ROW_F) > count) nrows = (int)((count - HEADER_F) / ROW_F);
        UiStudentResult *items = nrows > 0 ? g_new0(UiStudentResult, (size_t)nrows) : NULL;
        for (int i = 0; i < nrows; ++i) {
            const char **r = &f[HEADER_F + i * ROW_F];
            items[i].name = r[0];
            items[i].practice = !g_strcmp0(r[1], "PRACTICE");
            items[i].submitted_on = r[2];
            items[i].correct = (unsigned)atoi(r[3]);
            items[i].total = (unsigned)atoi(r[4]);
            items[i].score = g_ascii_strtod(r[5], NULL);
        }
        GList *children = gtk_container_get_children(GTK_CONTAINER(ui->history_box));
        for (GList *it = children; it; it = it->next) gtk_widget_destroy(GTK_WIDGET(it->data));
        g_list_free(children);
        GtkWidget *page = create_history_page(items, (size_t)nrows);
        gtk_box_pack_start(GTK_BOX(ui->history_box), page, FALSE, FALSE, 0);
        gtk_widget_show_all(ui->history_box);
        g_free(items);
    }
    g_free(f);
    g_free(scratch);
    return G_SOURCE_REMOVE;
}

static void *history_net_worker(void *data) {
    HistoryNetJob *job = data;
    const char *f[1] = {job->ui->session->token};
    job->res_payload = g_malloc0(MAX_PAYLOAD_SIZE + 1);
    job->net_rc = client_session_request(job->ui->session, REQ_VIEW_HISTORY, f, 1,
                                         &job->res_opcode, job->res_payload,
                                         MAX_PAYLOAD_SIZE + 1, &job->res_len);
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, finish_history_net_job, job, free_history_net_job);
    return NULL;
}

static void reload_student_history(gpointer data) {
    StudentLiveUi *ui = data;
    if (!ui || ui->closed || !ui->session) return;
    HistoryNetJob *job = g_new0(HistoryNetJob, 1);
    job->ui = ui;
    g_atomic_int_inc(&ui->refs);
    pthread_t worker;
    if (pthread_create(&worker, NULL, history_net_worker, job) != 0)
        free_history_net_job(job);
    else
        pthread_detach(worker);
}

GtkWidget *ui_student_live_create(ClientSession *session) {
    if (!session) return ui_student_create(NULL, 0, NULL, 0);
    StudentLiveUi *ui = g_new0(StudentLiveUi, 1);
    ui->refs = 1;
    ui->session = session;

    GtkStack *flow = GTK_STACK(gtk_stack_new());
    GtkStack *tabs;
    GtkWidget *dashboard = ui_dashboard_create("Sinh viên", FALSE, &tabs);
    gtk_widget_set_name(GTK_WIDGET(tabs), "student-pages");
    ui_dashboard_add_page(tabs, create_rooms_page(NULL, 0, NULL), "rooms", "Phòng thi");

    ui->history_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_pack_start(GTK_BOX(ui->history_box), create_history_page(NULL, 0), FALSE, FALSE, 0);
    ui_dashboard_add_page(tabs, ui->history_box, "history", "Lịch sử kết quả");
    ui_dashboard_add_page(tabs,
        ui_practice_launcher_create(session, flow, dashboard, reload_student_history, ui),
        "practice", "Luyện tập");
    gtk_stack_add_named(flow, dashboard, "dashboard");
    g_signal_connect(flow, "destroy", G_CALLBACK(on_student_live_destroy), ui);
    reload_student_history(ui);
    return GTK_WIDGET(flow);
}
