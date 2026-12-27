#include "ui_manager.h"
#include <assert.h>
#include <string.h>

/* Bấm các widget thật dưới Xvfb. Mỗi bước chờ phản hồi GTK/TCP của bước trước. */
static GtkWidget *find(GtkWidget *root, const char *name) {
    if (!strcmp(gtk_widget_get_name(root), name)) return root;
    if (!GTK_IS_CONTAINER(root)) return NULL;
    GtkWidget *found = NULL;
    GList *children = gtk_container_get_children(GTK_CONTAINER(root));
    for (GList *item = children; item && !found; item = item->next)
        found = find(item->data, name);
    g_list_free(children);
    return found;
}

static GtkWidget *wait_for(GtkWidget *root, const char *name) {
    gint64 deadline = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
    while (g_get_monotonic_time() < deadline) {
        while (g_main_context_iteration(NULL, FALSE)) {}
        GtkWidget *widget = find(root, name);
        if (widget && gtk_widget_get_mapped(widget)) return widget;
        g_usleep(10000);
    }
    g_error("Missing widget: %s", name);
}

static gboolean confirm(gpointer data) {
    (void)data;
    GList *windows = gtk_window_list_toplevels();
    gboolean done = FALSE;
    for (GList *item = windows; item; item = item->next) {
        GtkWidget *widget = item->data;
        if (GTK_IS_MESSAGE_DIALOG(widget) && gtk_widget_get_visible(widget) &&
            gtk_dialog_get_widget_for_response(GTK_DIALOG(widget), GTK_RESPONSE_ACCEPT)) {
            gtk_dialog_response(GTK_DIALOG(widget), GTK_RESPONSE_ACCEPT);
            done = TRUE;
            break;
        }
    }
    g_list_free(windows);
    return !done;
}

static GtkWidget *login(const char *username, const char *password, unsigned short port) {
    GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_default_size(GTK_WINDOW(window), 1100, 880);
    gtk_container_add(GTK_CONTAINER(window), ui_login_create("127.0.0.1", port));
    gtk_widget_show_all(window);
    gtk_entry_set_text(GTK_ENTRY(wait_for(window, "login-username")), username);
    gtk_entry_set_text(GTK_ENTRY(wait_for(window, "login-password")), password);
    gtk_button_clicked(GTK_BUTTON(wait_for(window, "auth-login-submit")));
    wait_for(window, "live-logout");
    return window;
}

static gboolean fill_question(gpointer data) {
    (void)data;
    GList *windows = gtk_window_list_toplevels();
    for (GList *item = windows; item; item = item->next) {
        GtkWidget *dialog = item->data;
        if (!GTK_IS_DIALOG(dialog) || !gtk_widget_get_visible(dialog)) continue;
        GtkWidget *grid = find(dialog, "question-form");
        if (!grid) continue;
        const char *values[] = {"GTK", "Test question", "One", "Two", "Three", "Four", "Explanation"};
        int rows[] = {1, 4, 5, 6, 7, 8, 10};
        for (int i = 0; i < 7; ++i) {
            GtkWidget *entry = gtk_grid_get_child_at(GTK_GRID(grid), 1, rows[i]);
            gtk_entry_set_text(GTK_ENTRY(entry), values[i]);
        }
        gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

int main(int argc, char **argv) {
    gtk_init(&argc, &argv);
    assert(argc == 6);
    unsigned short port;
    assert(!protocol_parse_port(argv[1], &port));
    GtkWidget *teacher = login(argv[2], argv[4], port);
    GtkWidget *student = login(argv[3], argv[4], port);
    gtk_button_clicked(GTK_BUTTON(wait_for(student, "student-join")));
    GtkWidget *lobby = wait_for(student, "student-lobby");
    gint64 deadline = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
    while (!strstr(gtk_label_get_text(GTK_LABEL(lobby)), "Đã vào sảnh")) {
        assert(g_get_monotonic_time() < deadline);
        g_main_context_iteration(NULL, TRUE);
    }
    GtkWidget *start = wait_for(teacher, "teacher-start");
    g_idle_add(confirm, NULL);
    gtk_button_clicked(GTK_BUTTON(start));
    GtkWidget *prompt = wait_for(student, "exam-prompt");
    assert(g_str_has_prefix(gtk_label_get_text(GTK_LABEL(prompt)), "Q"));
    int right = -1;
    GtkWidget *options[4];
    for (int i = 0; i < 4; ++i) {
        char name[20];
        g_snprintf(name, sizeof(name), "exam-option-%d", i);
        options[i] = wait_for(student, name);
        GtkLabel *label = GTK_LABEL(gtk_bin_get_child(GTK_BIN(options[i])));
        if (strstr(gtk_label_get_text(label), "right")) right = i;
    }
    assert(right >= 0);
    gtk_button_clicked(GTK_BUTTON(options[(right + 1) % 4]));
    gtk_button_clicked(GTK_BUTTON(options[right]));
    GtkWidget *saved = wait_for(student, "exam-save-status");
    deadline = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
    while (strcmp(gtk_label_get_text(GTK_LABEL(saved)), "Đã lưu đáp án")) {
        assert(g_get_monotonic_time() < deadline);
        g_main_context_iteration(NULL, TRUE);
    }
    /* Đóng hẳn client, đăng nhập lại bằng mật khẩu và kiểm tra đề cùng đáp án đã lưu. */
    char *question = g_strdup(gtk_label_get_text(GTK_LABEL(prompt)));
    gtk_widget_destroy(student);
    gtk_stack_set_visible_child_name(GTK_STACK(wait_for(teacher, "teacher-pages")), "questions");
    GtkWidget *create = wait_for(teacher, "teacher-add-draft");
    g_idle_add(fill_question, NULL);
    gtk_button_clicked(GTK_BUTTON(create));
    GtkWidget *admin = login(argv[5], argv[4], port);
    gtk_stack_set_visible_child_name(GTK_STACK(wait_for(admin, "admin-pages")), "review");
    GtkWidget *approve = wait_for(admin, "admin-review-approve");
    g_idle_add(confirm, NULL);
    gtk_button_clicked(GTK_BUTTON(approve));
    gtk_widget_destroy(admin);
    g_usleep(500000);
    student = login(argv[3], argv[4], port);
    prompt = wait_for(student, "exam-prompt");
    assert(!strcmp(question, gtk_label_get_text(GTK_LABEL(prompt))));
    g_free(question);
    char selected[20];
    g_snprintf(selected, sizeof(selected), "exam-option-%d", right);
    assert(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(wait_for(student, selected))));
    gtk_button_clicked(GTK_BUTTON(wait_for(student, "exam-next")));
    GtkWidget *submit = wait_for(student, "exam-submit");
    g_idle_add(confirm, NULL);
    gtk_button_clicked(GTK_BUTTON(submit));
    GtkWidget *score = wait_for(student, "exam-score");
    assert(strstr(gtk_label_get_text(GTK_LABEL(score)), "3.33/10"));
    gtk_button_clicked(GTK_BUTTON(wait_for(student, "exam-back-dashboard")));
    wait_for(student, "student-pages");
    gtk_widget_destroy(student);
    gtk_widget_destroy(teacher);
    g_print("GTK live exam passed: login, lobby, start, answer change, submit and score.\n");
    return 0;
}
