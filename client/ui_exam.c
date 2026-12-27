#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_forms.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Difficulty 0 belongs to the official preview. Levels 1–3 belong to practice. */
static const ExamQuestion questions[] = {
    {0, "Vì sao cần đóng khung thông điệp khi dùng TCP?", {"TCP giữ ranh giới gói", "TCP cung cấp dòng byte", "TCP chỉ gửi được chữ", "TCP luôn đóng socket sau khi gửi"}, 1, NULL},
    {0, "Trường nào cho biết số byte phần dữ liệu?", {"Opcode", "Checksum", "Payload length", "Version"}, 2, NULL},
    {0, "Điều gì xảy ra khi socket non-blocking chưa có dữ liệu?", {"recv() báo EAGAIN hoặc EWOULDBLOCK", "recv() luôn trả về 0", "Socket tự đóng", "Hệ điều hành cấp một cổng mới"}, 0, NULL},
    {0, "Luồng worker trả kết quả cho GTK bằng cách nào?", {"Vẽ trực tiếp từ worker", "Ghi vào cổng TCP ngẫu nhiên", "Khởi động lại GTK", "Đưa callback vào vòng lặp chính"}, 3, NULL},
    {0, "Server kiểm tra quyền dựa trên dữ liệu nào?", {"Vai trò trong phiên đã xác thực", "Màu nút trong GTK", "Vai trò do client nhập", "Tên của socket"}, 0, NULL},
    {1, "Hàm nào tạo một socket?", {"bind()", "accept()", "socket()", "recv()"}, 2, "socket() tạo đầu cuối giao tiếp và trả về một file descriptor."},
    {1, "Hàm nào gắn socket với địa chỉ cục bộ?", {"bind()", "send()", "connect()", "close()"}, 0, "bind() gắn địa chỉ và cổng cục bộ với socket."},
    {1, "Hàm nào lấy một kết nối đang chờ ở server?", {"write()", "socket()", "listen()", "accept()"}, 3, "accept() tạo socket riêng để trao đổi với client đã kết nối."},
    {1, "Client thường dùng hàm nào để thiết lập kết nối TCP?", {"accept()", "connect()", "listen()", "fcntl()"}, 1, "connect() khởi tạo kết nối đến địa chỉ máy chủ."},
    {1, "IPv4 có bao nhiêu bit địa chỉ?", {"16", "64", "32", "128"}, 2, "IPv4 dùng địa chỉ 32 bit."},
    {1, "Địa chỉ loopback IPv4 thường dùng là gì?", {"127.0.0.1", "0.0.0.0", "8.8.8.8", "255.255.255.255"}, 0, "127.0.0.1 trỏ về máy đang chạy."},
    {1, "TCP thường dùng loại socket nào?", {"SOCK_RAW", "SOCK_STREAM", "SOCK_DGRAM", "SOCK_PACKET"}, 1, "SOCK_STREAM cung cấp giao tiếp dạng dòng."},
    {1, "Một cổng TCP có kích thước bao nhiêu bit?", {"8", "32", "64", "16"}, 3, "Số cổng là một trường 16 bit."},
    {1, "Hàm nào được dùng để đóng file descriptor của socket?", {"bind()", "listen()", "close()", "poll()"}, 2, "close() giải phóng file descriptor đang sử dụng."},
    {1, "Máy chủ ghi log để làm gì?", {"Theo dõi sự kiện khi vận hành", "Tăng số cổng TCP", "Thay địa chỉ IPv4", "Tạo checksum"}, 0, "Nhật ký giúp theo dõi sự kiện và chẩn đoán lỗi."},
    {2, "recv() trả về 0 trên TCP nghĩa là gì?", {"Không có tạm thời", "Đầu bên kia đã đóng luồng gửi", "Checksum sai", "Cổng đã đổi"}, 1, "Khi đọc hết dữ liệu, 0 báo phía bên kia đã đóng luồng gửi."},
    {2, "Một lần send() có thể chỉ gửi phần dữ liệu không?", {"Chỉ với UDP", "Chỉ khi gói rỗng", "Không bao giờ", "Có"}, 3, "Ứng dụng phải theo dõi số byte gửi được và tiếp tục gửi phần còn lại."},
    {2, "Hàm nào đổi cổng 16 bit sang thứ tự byte mạng?", {"htonl()", "ntohs()", "htons()", "inet_ntop()"}, 2, "htons() đổi giá trị 16 bit từ host sang network byte order."},
    {2, "Mục đích của sequence ID là gì?", {"Ghép phản hồi với yêu cầu", "Thay payload", "Mã hóa mật khẩu", "Chọn cổng đích"}, 0, "Sequence ID giúp đối chiếu yêu cầu với phản hồi tương ứng."},
    {2, "Vì sao cần bộ đệm nhận riêng cho mỗi client?", {"Để dùng nhiều cổng", "Để tránh giữ trạng thái", "Để dùng UDP", "Vì mỗi dòng TCP được đọc độc lập"}, 3, "Mỗi kết nối có dữ liệu và tiến độ ráp thông điệp riêng."},
    {2, "Worker truy vấn DB giúp vòng lặp mạng thế nào?", {"Xóa cơ chế TCP", "Tránh chờ DB trong vòng lặp mạng", "Tự chọn đáp án", "Tắt kiểm tra phiên"}, 1, "Truy vấn chậm được xử lý ngoài luồng phục vụ socket."},
    {2, "Payload rỗng có được phép trong giao thức đóng khung không?", {"Có thể, nếu opcode cho phép", "Chỉ khi đổi cổng", "Chỉ với UDP", "Không bao giờ"}, 0, "Header vẫn xác định loại thông điệp và độ dài 0."},
    {2, "Khi nào server nên đặt socket vào nhóm theo dõi khả năng ghi?", {"Mọi lúc", "Chỉ khi mạng đã ngắt", "Khi còn dữ liệu trong hàng đợi gửi", "Chỉ trước accept()"}, 2, "Theo dõi khi cần gửi để tránh vòng lặp bị đánh thức liên tục."},
    {2, "Header có độ dài cố định giúp client làm gì?", {"Bỏ qua deadline", "Lấy được độ dài payload trước khi đọc tiếp", "Bỏ qua opcode", "Nhận luôn toàn bộ file"}, 1, "Client đọc đủ header trước, sau đó đọc đúng số byte payload."},
    {2, "Kiểm tra PING/PONG xác nhận được điều gì?", {"Điểm bài thi", "Kết quả duyệt câu hỏi", "Quyền quản trị viên", "Hai bên trao đổi được thông điệp kiểm tra"}, 3, "PING/PONG kiểm tra kênh liên lạc và xử lý thông điệp tương ứng."},
    {3, "Khi nhận đủ một frame và còn byte trong bộ đệm, parser nên làm gì?", {"Tiếp tục phân tích frame sau", "Bỏ hết byte còn lại", "Đóng socket", "Đợi client đổi cổng"}, 0, "TCP có thể gộp nhiều thông điệp trong một lần đọc."},
    {3, "Làm gì khi thông điệp báo độ dài vượt giới hạn giao thức?", {"Cấp phát theo độ dài đó", "Từ chối frame", "Chuyển sang UDP", "Cộng thêm byte"}, 1, "Kiểm tra độ dài trước khi cấp phát hoặc đọc phần thân."},
    {3, "Checksum đơn giản có tác dụng gì?", {"Xác thực danh tính", "Mã hóa thông điệp", "Phát hiện một số lỗi dữ liệu", "Thay thế TLS"}, 2, "Checksum phát hiện lỗi dữ liệu. Xác thực và mã hóa cần cơ chế riêng."},
    {3, "Tại sao kết quả DB cần nhận diện phiên của socket?", {"Để gán kết quả cho mọi client", "Để đổi múi giờ", "Để bypass checksum", "Vì file descriptor có thể được dùng lại"}, 3, "Kết quả xử lý trễ phải được đối chiếu với kết nối ban đầu."},
    {3, "Đồng hồ đếm ngược cục bộ nên lấy mốc nào để tránh đổi giờ hệ thống?", {"Đồng hồ monotonic", "Chuỗi thời gian trong log", "Ngày tạo tài khoản", "Múi giờ client"}, 0, "Đồng hồ monotonic đo khoảng thời gian độc lập với chỉnh đồng hồ hệ thống."},
    {3, "Khi khôi phục bài thi thật, client nên lấy thời gian nào?", {"Thời gian đã cấu hình ban đầu", "Thời gian còn lại từ server", "Thời gian trên máy bất kỳ", "Thời gian của lần đăng nhập trước"}, 1, "Server giữ trạng thái có thẩm quyền và gửi lại thời gian còn lại."},
    {3, "Vì sao thao tác đổi đáp án cần mã câu hỏi?", {"Để tạo lại địa chỉ MAC", "Để tăng kích thước header", "Để chỉ rõ câu cần cập nhật", "Để đổi mật khẩu"}, 2, "Mã câu giúp ghi đáp án đúng vị trí, kể cả khi thứ tự câu khác nhau."},
    {3, "Tại sao server cần xử lý nộp bài lặp?", {"Để chấm cùng bài nhiều lần", "Để cấp thêm token", "Để tự tăng số câu", "Vì client có thể gửi lại khi không nhận được phản hồi"}, 3, "Yêu cầu lặp nên trả kết quả nhất quán và chỉ lưu một lần."},
    {3, "Khi luồng mạng nhận được cập nhật giao diện, nó nên làm gì?", {"Xếp cập nhật vào luồng GTK", "Gọi GTK trực tiếp từ worker", "Khởi động GTK mới", "Đóng cửa sổ"}, 0, "Widget GTK được cập nhật trong luồng giao diện."},
    {3, "Quy tắc quyền trên giao diện có thay kiểm tra quyền ở server không?", {"Có, nếu dùng GTK3", "Không, server vẫn phải kiểm tra từng yêu cầu", "Có, nếu gói có checksum", "Có, nếu kết nối qua LAN"}, 1, "Client có thể bị thay đổi. Server phải kiểm tra danh tính, vai trò và tài nguyên."},
};

typedef struct {
    GtkWidget *root, *taking, *result, *clock, *warning, *prompt, *progress, *back, *next, *submit, *toggle;
    GtkWidget *options[4], *blank;
    GtkWidget **navigation;
    GtkStack *pages;
    const ExamQuestion **items;
    int *answers;
    char *title;
    unsigned count, current, correct, losses;
    gint64 deadline, paused_at;
    unsigned remaining;
    guint timer;
    gboolean updating, paused, submitted, published, practice;
    UiExamResultFunc on_result;
    UiExamBackFunc on_back;
    gpointer data;
    /* Trạng thái kết nối live tới server (NULL nếu đang chạy chế độ xem trước). */
    ExamLink *link;
    ClientPaper *paper;
    double score;
    unsigned elapsed;
    ClientSession *session;
    long room_id;
    LiveExamQuestion *live_items;
    GtkWidget *reconnect_btn;
    GtkWidget *live_status;
    gint refs;
    gboolean closed;
    gboolean reconnecting;
    gboolean submitting;
    gint64 last_ping_at;
    gint64 last_retry_at;
} ExamUi;

unsigned ui_practice_available(int difficulty) {
    unsigned count = 0;
    for (size_t i = 0; i < G_N_ELEMENTS(questions); ++i)
        count += questions[i].difficulty > 0 && (!difficulty || questions[i].difficulty == difficulty);
    return count;
}

static void update_clock(ExamUi *ui) {
    char display[24];
    g_snprintf(display, sizeof(display), "%02u:%02u", ui->remaining / 60, ui->remaining % 60);
    gtk_label_set_text(GTK_LABEL(ui->clock), display);
    GtkStyleContext *style = gtk_widget_get_style_context(ui->clock);
    if (ui->remaining < 300) gtk_style_context_add_class(style, "urgent");
    else gtk_style_context_remove_class(style, "urgent");
}

static void show_question(ExamUi *ui) {
    const char *prompt_text = ui->live_items ? ui->live_items[ui->current].prompt : ui->items[ui->current]->prompt;
    const char *const *opt_texts = ui->live_items
        ? (const char *const *)ui->live_items[ui->current].options
        : ui->items[ui->current]->options;
    unsigned answered = 0;
    for (unsigned i = 0; i < ui->count; ++i) {
        GtkStyleContext *style = gtk_widget_get_style_context(ui->navigation[i]);
        gtk_style_context_remove_class(style, "exam-current");
        if (ui->answers[i] < 0) gtk_style_context_remove_class(style, "exam-answered");
        else {
            gtk_style_context_add_class(style, "exam-answered");
            ++answered;
        }
    }
    gtk_style_context_add_class(gtk_widget_get_style_context(ui->navigation[ui->current]), "exam-current");
    char *progress = g_strdup_printf("Câu %u/%u  ·  Đã trả lời %u/%u", ui->current + 1, ui->count, answered, ui->count);
    gtk_label_set_text(GTK_LABEL(ui->progress), progress);
    g_free(progress);
    gtk_label_set_text(GTK_LABEL(ui->prompt), prompt_text);
    ui->updating = TRUE;
    for (size_t i = 0; i < G_N_ELEMENTS(ui->options); ++i) {
        char *line = g_strdup_printf("%c. %s", (int)('A' + i), opt_texts[i]);
        GtkWidget *label = gtk_bin_get_child(GTK_BIN(ui->options[i]));
        gtk_label_set_text(GTK_LABEL(label), line);
        g_free(line);
        gtk_widget_set_sensitive(ui->options[i], !ui->paused && !ui->submitting);
    }
    GtkWidget *selected = ui->answers[ui->current] < 0 ? ui->blank : ui->options[ui->answers[ui->current]];
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(selected), TRUE);
    ui->updating = FALSE;
    gtk_widget_set_sensitive(ui->back, ui->current > 0);
    gtk_widget_set_sensitive(ui->next, ui->current + 1 < ui->count);
    gtk_widget_set_sensitive(ui->submit, !ui->paused && !ui->submitting);
}

static void on_navigate(GtkButton *button, gpointer data) {
    ExamUi *ui = data;
    if (GTK_WIDGET(button) == ui->back) {
        if (ui->current > 0) --ui->current;
    } else if (GTK_WIDGET(button) == ui->next) {
        if (ui->current + 1 < ui->count) ++ui->current;
    } else {
        ui->current = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(button), "exam-index"));
    }
    show_question(ui);
}

static void on_back_to_dashboard(GtkButton *button, gpointer data);
static void destroy_child(GtkWidget *child, gpointer data);

static void release_exam_ui(ExamUi *ui) {
    if (g_atomic_int_dec_and_test(&ui->refs)) {
        if (ui->live_items) {
            for (unsigned i = 0; i < ui->count; ++i) {
                g_free(ui->live_items[i].prompt);
                for (int k = 0; k < 4; ++k) g_free(ui->live_items[i].options[k]);
            }
            g_free(ui->live_items);
        }
        g_free(ui->answers);
        g_free(ui->items);
        g_free(ui->navigation);
        g_free(ui->title);
        g_free(ui->paper);
        client_session_unref(ui->session);
        g_free(ui);
    }
}

typedef struct {
    ExamUi *ui;
    uint8_t opcode;
    char *fields[4];
    size_t field_count;
    uint8_t res_opcode;
    char *res_payload;
    size_t res_len;
    int net_rc;
} ExamNetJob;

static void free_exam_net_job(gpointer data) {
    ExamNetJob *job = data;
    release_exam_ui(job->ui);
    for (size_t i = 0; i < 4; ++i) g_free(job->fields[i]);
    g_free(job->res_payload);
    g_free(job);
}

static void live_enter_paused(ExamUi *ui, const char *reason) {
    if (ui->paused || ui->submitted) return;
    gint64 now = g_get_monotonic_time();
    gint64 delta = MAX(ui->deadline - now, 0);
    ui->remaining = (unsigned)((delta + G_TIME_SPAN_SECOND - 1) / G_TIME_SPAN_SECOND);
    ui->paused = TRUE;
    ui->paused_at = now;
    ui->last_retry_at = now;
    if (ui->warning) {
        gtk_label_set_text(GTK_LABEL(ui->warning), reason);
        gtk_widget_show(ui->warning);
    }
    if (ui->reconnect_btn) gtk_widget_show(ui->reconnect_btn);
    update_clock(ui);
    show_question(ui);
}

static void live_show_submit_result(ExamUi *ui, const char *payload, size_t len) {
    ui->submitted = TRUE;
    ui->published = TRUE;
    if (ui->timer) { g_source_remove(ui->timer); ui->timer = 0; }
    gtk_container_foreach(GTK_CONTAINER(ui->result), destroy_child, NULL);

    enum { HEADER_F = 6, ROW_F = 2, MAX_ROWS = 100 };
    char *scratch = g_malloc0(MAX_PAYLOAD_SIZE + 1);
    const char **f = g_new0(const char *, HEADER_F + MAX_ROWS * ROW_F);
    size_t count = 0;
    if (protocol_unpack_fields((const uint8_t *)payload, len, scratch, MAX_PAYLOAD_SIZE + 1,
                               f, HEADER_F + MAX_ROWS * ROW_F, &count) == 0 &&
        count >= HEADER_F && !g_strcmp0(f[0], "0")) {
        GtkWidget *card = ui_dashboard_card();
        gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Kết quả bài luyện tập", "page-title"), FALSE, FALSE, 0);
        char *score = g_strdup_printf("%s/10  ·  Đúng %s/%s câu  ·  Thời gian %s giây",
                                      f[1], f[2], f[3], f[4]);
        GtkWidget *score_label = ui_dashboard_label(score, "stat-value");
        gtk_widget_set_name(score_label, "exam-score");
        gtk_box_pack_start(GTK_BOX(card), score_label, FALSE, FALSE, 0);
        g_free(score);
        if (ui->on_back) {
            GtkWidget *back = gtk_button_new_with_label("Về dashboard");
            gtk_widget_set_name(back, "exam-back-dashboard");
            gtk_widget_set_halign(back, GTK_ALIGN_START);
            g_signal_connect(back, "clicked", G_CALLBACK(on_back_to_dashboard), ui);
            gtk_box_pack_start(GTK_BOX(card), back, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(ui->result), card, FALSE, FALSE, 0);

        unsigned qcnt = (unsigned)atoi(f[5]);
        if (qcnt > ui->count) qcnt = ui->count;
        if ((size_t)(HEADER_F + qcnt * ROW_F) > count) qcnt = (unsigned)((count - HEADER_F) / ROW_F);
        for (unsigned i = 0; i < qcnt; ++i) {
            const char *corr_opt = f[HEADER_F + i * ROW_F + 0];
            const char *expl = f[HEADER_F + i * ROW_F + 1];
            const LiveExamQuestion *q = &ui->live_items[i];
            GtkWidget *review = ui_dashboard_card();
            char *title = g_strdup_printf("Câu %u. %s", i + 1, q->prompt);
            int ans = ui->answers[i];
            char *choice = ans < 0 ? g_strdup("Chưa trả lời")
                                   : g_strdup_printf("Bạn chọn %c. %s", 'A' + ans, q->options[ans]);
            int corr_idx = (corr_opt[0] >= 'A' && corr_opt[0] <= 'D') ? corr_opt[0] - 'A' : 0;
            char *detail = g_strdup_printf("%s  ·  Đáp án đúng %c. %s",
                                           choice, 'A' + corr_idx, q->options[corr_idx]);
            gtk_box_pack_start(GTK_BOX(review), ui_dashboard_label(title, "card-title"), FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(review), ui_dashboard_label(detail, "muted"), FALSE, FALSE, 0);
            if (*expl)
                gtk_box_pack_start(GTK_BOX(review), ui_dashboard_label(expl, "muted"), FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(ui->result), review, FALSE, FALSE, 0);
            g_free(choice);
            g_free(detail);
            g_free(title);
        }
    } else {
        GtkWidget *card = ui_dashboard_card();
        gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Đã nộp bài", "page-title"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Không đọc được chi tiết kết quả từ máy chủ.", "muted"), FALSE, FALSE, 0);
        if (ui->on_back) {
            GtkWidget *back = gtk_button_new_with_label("Về dashboard");
            g_signal_connect(back, "clicked", G_CALLBACK(on_back_to_dashboard), ui);
            gtk_box_pack_start(GTK_BOX(card), back, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(ui->result), card, FALSE, FALSE, 0);
    }
    g_free(f);
    g_free(scratch);
    gtk_stack_set_visible_child_name(ui->pages, "result");
    gtk_widget_show_all(ui->result);
}

static gboolean finish_exam_net_job(gpointer data) {
    ExamNetJob *job = data;
    ExamUi *ui = job->ui;
    if (ui->closed) return G_SOURCE_REMOVE;

    if (job->opcode == REQ_RECONNECT) {
        ui->reconnecting = FALSE;
        if (ui->reconnect_btn) gtk_widget_set_sensitive(ui->reconnect_btn, TRUE);
        if (job->net_rc == 0 && job->res_opcode == RES_RECONNECT) {
            char scratch[1024];
            const char *f[4];
            size_t n = 0;
            if (protocol_unpack_fields((const uint8_t *)job->res_payload, job->res_len,
                                       scratch, sizeof(scratch), f, 4, &n) == 0 && n >= 2) {
                if (!g_strcmp0(f[0], "0")) {
                    unsigned srv_rem = (unsigned)atoi(f[1]);
                    ui->remaining = srv_rem;
                    ui->deadline = g_get_monotonic_time() + (gint64)srv_rem * G_TIME_SPAN_SECOND;
                    ui->paused = FALSE;
                    if (ui->warning) gtk_widget_hide(ui->warning);
                    if (ui->reconnect_btn) gtk_widget_hide(ui->reconnect_btn);
                    if (ui->live_status) gtk_label_set_text(GTK_LABEL(ui->live_status), "Đã kết nối lại thành công.");
                    char rdetail[64];
                    snprintf(rdetail, sizeof(rdetail), "remaining=%us", srv_rem);
                    client_log("EXAM_RESUME", "OK", rdetail);
                    update_clock(ui);
                    show_question(ui);
                    return G_SOURCE_REMOVE;
                }
                if (ui->live_status)
                    gtk_label_set_text(GTK_LABEL(ui->live_status), "Phiên đã hết hạn ân hạn hoặc quá số lần mất kết nối.");
            }
        }
        return G_SOURCE_REMOVE;
    }

    if (job->net_rc != 0) {
        if (job->opcode == REQ_SUBMIT_EXAM) ui->submitting = FALSE;
        char fdetail[64];
        snprintf(fdetail, sizeof(fdetail), "remaining=%us", ui->remaining);
        client_log("EXAM_PAUSED", "NET_LOST", fdetail);
        live_enter_paused(ui, "Mất kết nối tới máy chủ. Đồng hồ đã tạm dừng và đáp án được giữ.");
        return G_SOURCE_REMOVE;
    }

    if (job->res_opcode == NOTIFY_TIME_OUT) {
        ui->submitting = FALSE;
        client_log("EXAM_TIMEOUT", "AUTO_SUBMIT", "Server notified timeout");
        live_show_submit_result(ui, "", 0);
        return G_SOURCE_REMOVE;
    }

    if (job->opcode == REQ_SUBMIT_EXAM && job->res_opcode == RES_SUBMIT_EXAM) {
        ui->submitting = FALSE;
        live_show_submit_result(ui, job->res_payload, job->res_len);
    } else if (job->opcode == REQ_UPDATE_ANS && job->res_opcode == RES_UPDATE_ANS) {
        if (ui->live_status) gtk_label_set_text(GTK_LABEL(ui->live_status), "Đã đồng bộ đáp án lên máy chủ.");
    } else if (job->res_opcode == RES_ERROR) {
        if (job->opcode == REQ_SUBMIT_EXAM) {
            ui->submitting = FALSE;
            show_question(ui);
        }
        if (ui->live_status) gtk_label_set_text(GTK_LABEL(ui->live_status), job->res_payload);
    }
    return G_SOURCE_REMOVE;
}

static void *exam_net_worker(void *data) {
    ExamNetJob *job = data;
    const char *f[4];
    for (size_t i = 0; i < job->field_count; ++i) f[i] = job->fields[i];
    job->res_payload = g_malloc0(MAX_PAYLOAD_SIZE + 1);
    if (job->opcode == REQ_RECONNECT) {
        /* Đóng socket cũ trước khi thử nối TCP mới + REQ_RECONNECT. */
        int old_fd = job->ui->session->sockfd;
        if (old_fd >= 0) {
            pthread_mutex_lock(&job->ui->session->io_lock);
            if (job->ui->session->sockfd >= 0) {
                close(job->ui->session->sockfd);
                job->ui->session->sockfd = -1;
            }
            pthread_mutex_unlock(&job->ui->session->io_lock);
        }
    }
    job->net_rc = client_session_request(job->ui->session, job->opcode, f, job->field_count,
                                         &job->res_opcode, job->res_payload,
                                         MAX_PAYLOAD_SIZE + 1, &job->res_len);
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, finish_exam_net_job, job, free_exam_net_job);
    return NULL;
}

static void submit_exam_net_job(ExamUi *ui, uint8_t opcode, const char *const *fields, size_t count) {
    if (!ui || !ui->session || ui->closed || count > 4) return;
    ExamNetJob *job = g_new0(ExamNetJob, 1);
    job->ui = ui;
    job->opcode = opcode;
    job->field_count = count;
    for (size_t i = 0; i < count; ++i) job->fields[i] = g_strdup(fields[i] ? fields[i] : "");
    g_atomic_int_inc(&ui->refs);
    pthread_t worker;
    if (pthread_create(&worker, NULL, exam_net_worker, job) != 0) {
        free_exam_net_job(job);
    } else {
        pthread_detach(worker);
    }
}

static void build_answers_csv(const ExamUi *ui, char *out, size_t cap) {
    size_t pos = 0;
    for (unsigned i = 0; i < ui->count && pos + 3 < cap; ++i) {
        char opt = ui->answers[i] >= 0 ? (char)('A' + ui->answers[i]) : '-';
        pos += (size_t)g_snprintf(out + pos, cap - pos, "%s%c", i ? "," : "", opt);
    }
    if (cap) out[pos] = '\0';
}

static void on_live_reconnect_clicked(GtkButton *button, gpointer data) {
    (void)button;
    ExamUi *ui = data;
    if (!ui->session || !ui->paused || ui->reconnecting || ui->submitted) return;
    ui->reconnecting = TRUE;
    if (ui->reconnect_btn) gtk_widget_set_sensitive(ui->reconnect_btn, FALSE);
    if (ui->live_status) gtk_label_set_text(GTK_LABEL(ui->live_status), "Đang kết nối lại máy chủ...");
    char room_s[32];
    g_snprintf(room_s, sizeof(room_s), "%ld", ui->room_id);
    const char *f[2] = {ui->session->token, room_s};
    submit_exam_net_job(ui, REQ_RECONNECT, f, 2);
}

static void on_answer(GtkToggleButton *button, gpointer data) {
    ExamUi *ui = data;
    if (ui->updating || ui->paused || !gtk_toggle_button_get_active(button)) return;
    int choice = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "option-index"));
    ui->answers[ui->current] = choice;
    show_question(ui);
    if (ui->link) {
        exam_link_answer(ui->link, ui->current + 1, 'A' + choice);
        gtk_label_set_text(GTK_LABEL(ui->toggle), "Đang lưu đáp án…");
    }
    if (ui->session && choice >= 0 && choice < 4) {
        char room_s[32], q_s[16], opt_s[2] = {(char)('A' + choice), '\0'};
        g_snprintf(room_s, sizeof(room_s), "%ld", ui->room_id);
        g_snprintf(q_s, sizeof(q_s), "%u", ui->current + 1);
        const char *f[4] = {ui->session->token, room_s, q_s, opt_s};
        submit_exam_net_job(ui, REQ_UPDATE_ANS, f, 4);
    }
}

static void on_back_to_dashboard(GtkButton *button, gpointer data) {
    (void)button;
    ExamUi *ui = data;
    ui->on_back(ui->data);
}

static void destroy_child(GtkWidget *child, gpointer data) {
    (void)data;
    gtk_widget_destroy(child);
}

static void show_score(ExamUi *ui) {
    if (ui->published) return;
    ui->published = TRUE;
    gtk_container_foreach(GTK_CONTAINER(ui->result), destroy_child, NULL);
    GtkWidget *card = ui_dashboard_card();
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Kết quả bài làm", "page-title"), FALSE, FALSE, 0);
    double value = ui->paper ? ui->score : 10.0 * ui->correct / ui->count;
    char *score = g_strdup_printf("%.2f/10  ·  Đúng %u/%u câu", value, ui->correct, ui->count);
    GtkWidget *label = ui_dashboard_label(score, "stat-value");
    gtk_widget_set_name(label, "exam-score");
    gtk_box_pack_start(GTK_BOX(card), label, FALSE, FALSE, 0);
    if (ui->paper) {
        char *time = g_strdup_printf("Thời gian làm bài  %02u:%02u", ui->elapsed / 60, ui->elapsed % 60);
        gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label(time, "muted"), FALSE, FALSE, 0);
        g_free(time);
    }
    g_free(score);
    gtk_box_pack_start(GTK_BOX(ui->result), card, FALSE, FALSE, 0);
    if (ui->practice) {
        for (unsigned i = 0; i < ui->count; ++i) {
            const ExamQuestion *item = ui->items[i];
            GtkWidget *review = ui_dashboard_card();
            char *title = g_strdup_printf("Câu %u. %s", i + 1, item->prompt);
            int answer = ui->answers[i];
            char *choice = answer < 0 ? g_strdup("Chưa trả lời")
                                       : g_strdup_printf("Bạn chọn %c. %s", 'A' + answer, item->options[answer]);
            char *detail = g_strdup_printf("%s  ·  Đáp án %c. %s",
                choice, (int)('A' + item->correct), item->options[item->correct]);
            gtk_box_pack_start(GTK_BOX(review), ui_dashboard_label(title, "card-title"), FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(review), ui_dashboard_label(detail, "muted"), FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(review), ui_dashboard_label(item->explanation, "muted"), FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(ui->result), review, FALSE, FALSE, 0);
            g_free(choice);
            g_free(detail);
            g_free(title);
        }
    }
    if (ui->on_back) {
        GtkWidget *back = gtk_button_new_with_label("Về dashboard");
        gtk_widget_set_name(back, "exam-back-dashboard");
        gtk_widget_set_halign(back, GTK_ALIGN_START);
        g_signal_connect(back, "clicked", G_CALLBACK(on_back_to_dashboard), ui);
        gtk_box_pack_start(GTK_BOX(card), back, FALSE, FALSE, 0);
    }
    gtk_widget_show_all(ui->result);
    if (ui->on_result) ui->on_result(ui->title, ui->practice, ui->correct, ui->count, ui->data);
}

static void on_publish_score(GtkButton *button, gpointer data) {
    (void)button;
    show_score(data);
}

static void finish_exam(ExamUi *ui) {
    if (ui->session) {
        if (ui->submitting || ui->submitted) return;
        ui->submitting = TRUE;
        if (ui->live_status) gtk_label_set_text(GTK_LABEL(ui->live_status), "Đang nộp bài và chấm điểm...");
        show_question(ui);
        char room_s[32], ans_csv[512] = {0};
        g_snprintf(room_s, sizeof(room_s), "%ld", ui->room_id);
        build_answers_csv(ui, ans_csv, sizeof(ans_csv));
        const char *f[3] = {ui->session->token, room_s, ans_csv};
        submit_exam_net_job(ui, REQ_SUBMIT_EXAM, f, 3);
        return;
    }
    if (ui->submitted) return;
    ui->submitted = TRUE;
    if (ui->timer) {
        g_source_remove(ui->timer);
        ui->timer = 0;
    }
    if (ui->link) {
        ui->paused = TRUE;
        show_question(ui);
        gtk_label_set_text(GTK_LABEL(ui->toggle), "Đang chờ máy chủ chấm bài…");
        return;
    }
    for (unsigned i = 0; i < ui->count; ++i)
        ui->correct += ui->answers[i] == (int)ui->items[i]->correct;
    gtk_stack_set_visible_child_name(ui->pages, "result");
    if (ui->practice) {
        show_score(ui);
    } else {
        GtkWidget *card = ui_dashboard_card();
        gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Đã nộp bài", "page-title"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Điểm sẽ hiển thị khi phòng thi kết thúc.", "muted"), FALSE, FALSE, 0);
        GtkWidget *publish = gtk_button_new_with_label("Mô phỏng phòng kết thúc");
        gtk_widget_set_name(publish, "exam-publish");
        gtk_widget_set_halign(publish, GTK_ALIGN_START);
        g_signal_connect(publish, "clicked", G_CALLBACK(on_publish_score), ui);
        gtk_box_pack_start(GTK_BOX(card), publish, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(ui->result), card, FALSE, FALSE, 0);
        gtk_widget_show_all(ui->result);
    }
}

static gboolean update_remaining(ExamUi *ui, gint64 now) {
    if (!ui->paused) {
        gint64 delta = MAX(ui->deadline - now, 0);
        ui->remaining = (unsigned)((delta + G_TIME_SPAN_SECOND - 1) / G_TIME_SPAN_SECOND);
    }
    update_clock(ui);
    return ui->remaining && !(ui->paused && now - ui->paused_at >= SESSION_TTL_SEC * G_TIME_SPAN_SECOND);
}

static gboolean tick_exam(gpointer data) {
    ExamUi *ui = data;
    if (ui->link && ui->paused) return G_SOURCE_CONTINUE;
    gint64 now = g_get_monotonic_time();
    if (ui->session && !ui->submitted) {
        if (!ui->paused && now - ui->last_ping_at >= 10 * G_TIME_SPAN_SECOND) {
            ui->last_ping_at = now;
            const char *pf[1] = {"hb"};
            submit_exam_net_job(ui, REQ_PING, pf, 1);
        } else if (ui->paused && !ui->reconnecting &&
                   now - ui->last_retry_at >= 3 * G_TIME_SPAN_SECOND) {
            ui->last_retry_at = now;
            on_live_reconnect_clicked(NULL, ui);
        }
    }
    if (update_remaining(ui, now)) return G_SOURCE_CONTINUE;
    ui->timer = 0;
    finish_exam(ui);
    return G_SOURCE_REMOVE;
}

static void on_toggle_connection(GtkButton *button, gpointer data) {
    ExamUi *ui = data;
    gint64 now = g_get_monotonic_time();
    if (!update_remaining(ui, now)) {
        finish_exam(ui);
        return;
    }
    if (!ui->paused) {
        if (++ui->losses > MAX_EXAM_DISCONNECTS) {
            finish_exam(ui);
            return;
        }
        ui->paused_at = now;
    } else {
        ui->deadline = now + (gint64)ui->remaining * G_TIME_SPAN_SECOND;
    }
    ui->paused = !ui->paused;
    gtk_widget_set_visible(ui->warning, ui->paused);
    gtk_button_set_label(button, ui->paused ? "Mô phỏng kết nối lại" : "Mô phỏng mất kết nối");
    show_question(ui);
}

static void on_submit(GtkButton *button, gpointer data) {
    ExamUi *ui = data;
    GtkWidget *root = g_object_ref(ui->root);
    unsigned unanswered = 0;
    for (unsigned i = 0; i < ui->count; ++i)
        unanswered += ui->answers[i] < 0;
    char *message = unanswered ? g_strdup_printf("Bạn còn %u câu chưa trả lời.", unanswered)
                               : g_strdup("Bạn đã trả lời tất cả câu hỏi.");
    if (ui_confirm(GTK_WIDGET(button), "Xác nhận nộp bài", message, "Nộp bài") &&
        g_object_get_data(G_OBJECT(root), "exam-ui") && !ui->submitted && !ui->paused) {
        if (ui->link) exam_link_submit(ui->link);
        finish_exam(ui);
    }
    g_free(message);
    g_object_unref(root);
}

static void on_exam_destroy(GtkWidget *widget, gpointer data) {
    g_object_set_data(G_OBJECT(widget), "exam-ui", NULL);
    ExamUi *ui = data;
    if (ui->timer) { g_source_remove(ui->timer); ui->timer = 0; }
    ui->closed = TRUE;
    release_exam_ui(ui);
}

static GtkWidget *exam_navigation(ExamUi *ui) {
    GtkWidget *card = ui_dashboard_card();
    gtk_widget_set_valign(card, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(card), ui_dashboard_label("Danh sách câu", "card-title"), FALSE, FALSE, 0);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 5);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 5);
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    for (unsigned i = 0; i < ui->count; ++i) {
        char index[12];
        g_snprintf(index, sizeof(index), "%u", i + 1);
        ui->navigation[i] = gtk_button_new_with_label(index);
        g_object_set_data(G_OBJECT(ui->navigation[i]), "exam-index", GUINT_TO_POINTER(i));
        g_signal_connect(ui->navigation[i], "clicked", G_CALLBACK(on_navigate), ui);
        gtk_grid_attach(GTK_GRID(grid), ui->navigation[i], (int)(i % 5), (int)(i / 5), 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(card), grid, FALSE, FALSE, 0);
    return card;
}

static GtkWidget *exam_content(ExamUi *ui, const char *student) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    gtk_style_context_add_class(gtk_widget_get_style_context(header), "dashboard-header");
    GtkWidget *identity = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_box_pack_start(GTK_BOX(identity), ui_dashboard_label(ui->title, "dashboard-brand"), FALSE, FALSE, 0);
    char *subtitle = g_strdup_printf("%s  ·  %s%s", student, ui->practice ? "Luyện tập" : "Thi chính thức",
                                     ui->session || ui->paper ? "" : "  ·  Dữ liệu mẫu");
    gtk_box_pack_start(GTK_BOX(identity), ui_dashboard_label(subtitle, "preview-note"), FALSE, FALSE, 0);
    g_free(subtitle);
    gtk_box_pack_start(GTK_BOX(header), identity, TRUE, TRUE, 0);
    ui->clock = ui_dashboard_label("", "exam-clock");
    gtk_widget_set_name(ui->clock, "exam-clock");
    gtk_box_pack_end(GTK_BOX(header), ui->clock, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), header, FALSE, FALSE, 0);

    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(body), 22);
    ui->warning = ui_dashboard_label("Mất kết nối. Đồng hồ đã tạm dừng và đáp án vẫn được giữ.", "exam-warning");
    gtk_widget_set_name(ui->warning, "exam-disconnected");
    gtk_widget_set_no_show_all(ui->warning, TRUE);
    gtk_box_pack_start(GTK_BOX(body), ui->warning, FALSE, FALSE, 0);
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_box_pack_start(GTK_BOX(row), exam_navigation(ui), FALSE, FALSE, 0);
    GtkWidget *card = ui_dashboard_card();
    gtk_widget_set_valign(card, GTK_ALIGN_START);
    ui->progress = ui_dashboard_label("", "muted");
    ui->prompt = ui_dashboard_label("", "card-title");
    gtk_widget_set_name(ui->prompt, "exam-prompt");
    gtk_box_pack_start(GTK_BOX(card), ui->progress, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), ui->prompt, FALSE, FALSE, 4);
    ui->blank = gtk_radio_button_new(NULL);
    gtk_widget_set_no_show_all(ui->blank, TRUE);
    gtk_box_pack_start(GTK_BOX(card), ui->blank, FALSE, FALSE, 0);
    for (size_t i = 0; i < G_N_ELEMENTS(ui->options); ++i) {
        ui->options[i] = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(ui->blank), "");
        gtk_label_set_line_wrap(GTK_LABEL(gtk_bin_get_child(GTK_BIN(ui->options[i]))), TRUE);
        char *name = g_strdup_printf("exam-option-%zu", i);
        gtk_widget_set_name(ui->options[i], name);
        g_free(name);
        g_object_set_data(G_OBJECT(ui->options[i]), "option-index", GINT_TO_POINTER((int)i));
        g_signal_connect(ui->options[i], "toggled", G_CALLBACK(on_answer), ui);
        gtk_box_pack_start(GTK_BOX(card), ui->options[i], FALSE, FALSE, 2);
    }
    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    ui->back = gtk_button_new_with_label("Câu trước");
    ui->next = gtk_button_new_with_label("Câu tiếp theo");
    ui->submit = gtk_button_new_with_label("Nộp bài");
    gtk_widget_set_name(ui->next, "exam-next");
    gtk_widget_set_name(ui->submit, "exam-submit");
    gtk_style_context_add_class(gtk_widget_get_style_context(ui->submit), GTK_STYLE_CLASS_SUGGESTED_ACTION);
    g_signal_connect(ui->back, "clicked", G_CALLBACK(on_navigate), ui);
    g_signal_connect(ui->next, "clicked", G_CALLBACK(on_navigate), ui);
    g_signal_connect(ui->submit, "clicked", G_CALLBACK(on_submit), ui);
    gtk_box_pack_start(GTK_BOX(controls), ui->back, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(controls), ui->next, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(controls), ui->submit, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card), controls, FALSE, FALSE, 6);
    gtk_box_pack_start(GTK_BOX(row), card, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(body), row, FALSE, FALSE, 0);
    if (ui->link) {
        ui->toggle = ui_dashboard_label("Đã nhận đề từ máy chủ", "muted");
        gtk_widget_set_name(ui->toggle, "exam-save-status");
        gtk_box_pack_start(GTK_BOX(body), ui->toggle, FALSE, FALSE, 0);
    } else if (ui->session) {
        GtkWidget *net_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        ui->reconnect_btn = gtk_button_new_with_label("Kết nối lại ngay");
        gtk_widget_set_no_show_all(ui->reconnect_btn, TRUE);
        g_signal_connect(ui->reconnect_btn, "clicked", G_CALLBACK(on_live_reconnect_clicked), ui);
        ui->live_status = ui_dashboard_label("Đã kết nối tới máy chủ.", "muted");
        gtk_box_pack_start(GTK_BOX(net_bar), ui->reconnect_btn, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(net_bar), ui->live_status, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(body), net_bar, FALSE, FALSE, 0);
    } else {
        ui->toggle = gtk_button_new_with_label("Mô phỏng mất kết nối");
        gtk_widget_set_name(ui->toggle, "exam-toggle-connection");
        gtk_widget_set_halign(ui->toggle, GTK_ALIGN_START);
        g_signal_connect(ui->toggle, "clicked", G_CALLBACK(on_toggle_connection), ui);
        gtk_box_pack_start(GTK_BOX(body), ui->toggle, FALSE, FALSE, 0);
    }
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scroll), body);
    gtk_box_pack_start(GTK_BOX(page), scroll, TRUE, TRUE, 0);
    return page;
}

static GtkWidget *build_exam(ExamUi *ui, const char *student, unsigned seconds);

GtkWidget *ui_exam_preview_create(const char *title, const char *student, unsigned minutes,
                                  gboolean practice, int difficulty, unsigned count,
                                  UiExamResultFunc on_result, UiExamBackFunc on_back, gpointer data) {
    unsigned available = practice ? ui_practice_available(difficulty) : 5;
    count = MIN(count, available);
    if (!count) return ui_dashboard_label("Chưa đủ câu hỏi mẫu cho lựa chọn này.", "muted");
    ExamUi *ui = g_new0(ExamUi, 1);
    ui->refs = 1;
    ui->title = g_strdup(title);
    ui->practice = practice;
    ui->count = count;
    ui->on_result = on_result;
    ui->on_back = on_back;
    ui->data = data;
    ui->items = g_new(const ExamQuestion *, count);
    ui->answers = g_new(int, count);
    ui->navigation = g_new(GtkWidget *, count);
    const ExamQuestion *pool[G_N_ELEMENTS(questions)];
    unsigned candidates = 0;
    for (size_t i = 0; i < G_N_ELEMENTS(questions); ++i) {
        int level = questions[i].difficulty;
        if (practice ? level > 0 && (!difficulty || level == difficulty) : level == 0)
            pool[candidates++] = &questions[i];
    }
    for (unsigned i = 0; i < count; ++i) {
        unsigned selected = practice ? (unsigned)g_random_int_range((int)i, (int)candidates) : i;
        ui->items[i] = pool[selected];
        pool[selected] = pool[i];
        ui->answers[i] = -1;
    }
    return build_exam(ui, student, minutes * 60);
}

static GtkWidget *build_exam(ExamUi *ui, const char *student, unsigned seconds) {
    ui->root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    ui_dashboard_apply_style(ui->root);
    ui->pages = GTK_STACK(gtk_stack_new());
    gtk_box_pack_start(GTK_BOX(ui->root), GTK_WIDGET(ui->pages), TRUE, TRUE, 0);
    ui->taking = exam_content(ui, student);
    gtk_stack_add_named(ui->pages, ui->taking, "taking");
    ui->result = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(ui->result), 24);
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scroll), ui->result);
    gtk_stack_add_named(ui->pages, scroll, "result");
    ui->remaining = seconds;
    ui->deadline = g_get_monotonic_time() + (gint64)ui->remaining * G_TIME_SPAN_SECOND;
    update_clock(ui);
    show_question(ui);
    ui->timer = g_timeout_add(200, tick_exam, ui);
    g_signal_connect(ui->root, "destroy", G_CALLBACK(on_exam_destroy), ui);
    g_object_set_data(G_OBJECT(ui->root), "exam-ui", ui);
    return ui->root;
}

GtkWidget *ui_exam_live_create(const char *title, const char *student, ClientPaper *paper,
                               ExamLink *link, UiExamBackFunc on_back, gpointer data) {
    ExamUi *ui = g_new0(ExamUi, 1);
    ui->title = g_strdup(title);
    ui->refs = 1;
    ui->link = link;
    ui->paper = paper;
    ui->count = paper->count;
    ui->on_back = on_back;
    ui->data = data;
    ui->items = g_new(const ExamQuestion *, ui->count);
    ui->answers = g_new(int, ui->count);
    ui->navigation = g_new(GtkWidget *, ui->count);
    for (unsigned i = 0; i < ui->count; ++i) {
        ui->items[i] = &paper->questions[i];
        ui->answers[i] = paper->answers[i];
    }
    return build_exam(ui, student, paper->seconds);
}

void ui_exam_live_event(GtkWidget *exam, const ExamEvent *event) {
    ExamUi *ui = g_object_get_data(G_OBJECT(exam), "exam-ui");
    if (event->type == EXAM_SAVED) {
        if (!ui->submitted && !ui->paused) gtk_label_set_text(GTK_LABEL(ui->toggle), event->message);
    } else if (event->type == EXAM_PAUSED || event->type == EXAM_COLLECTING) {
        if (!ui->paused) update_remaining(ui, g_get_monotonic_time());
        ui->paused = TRUE;
        gtk_label_set_text(GTK_LABEL(ui->warning), event->message);
        gtk_widget_show(ui->warning);
        show_question(ui);
    } else if (event->type == EXAM_SCORE) {
        if (ui->timer) g_source_remove(ui->timer);
        ui->timer = 0;
        ui->submitted = TRUE;
        ui->link = NULL;
        ui->score = event->score;
        ui->correct = event->correct;
        ui->elapsed = event->elapsed;
        gtk_stack_set_visible_child_name(ui->pages, "result");
        show_score(ui);
    }
}

GtkWidget *ui_exam_create(void) {
    return ui_exam_preview_create("Kiểm tra Lập trình mạng", "Sinh viên mẫu", 10, FALSE, 0, 5, NULL, NULL, NULL);
}

GtkWidget *ui_practice_exam_create(ClientSession *session, const char *title, long room_id,
                               unsigned duration_sec, const LiveExamQuestion *items, size_t count,
                               UiExamBackFunc on_back, gpointer data) {
    if (!session || !items || count == 0)
        return ui_dashboard_label("Không có câu hỏi nào để bắt đầu.", "muted");
    ExamUi *ui = g_new0(ExamUi, 1);
    ui->refs = 1;
    ui->session = client_session_ref(session);
    ui->room_id = room_id;
    ui->title = g_strdup(title ? title : "Luyện tập");
    ui->practice = (room_id == 0);
    ui->count = (unsigned)count;
    ui->on_back = on_back;
    ui->data = data;
    ui->live_items = g_new0(LiveExamQuestion, count);
    ui->answers = g_new(int, count);
    ui->navigation = g_new(GtkWidget *, count);
    for (size_t i = 0; i < count; ++i) {
        ui->live_items[i].id = items[i].id;
        ui->live_items[i].prompt = g_strdup(items[i].prompt);
        for (int k = 0; k < 4; ++k) ui->live_items[i].options[k] = g_strdup(items[i].options[k]);
        ui->answers[i] = -1;
    }
    ui->last_ping_at = g_get_monotonic_time();
    return build_exam(ui, session->full_name[0] ? session->full_name : session->username,
                      duration_sec > 0 ? duration_sec : 600);
}
