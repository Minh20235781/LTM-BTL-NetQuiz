#include "ui_manager.h"
#include "client_network.h"
#include <signal.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
static int smoke_result = 1;
static const char *smoke_host;
static unsigned short smoke_port;

typedef struct {
    const char *option;
    const char *title;
    int width;
    GtkWidget *(*create)(void);
} PreviewMode;

static const PreviewMode preview_modes[] = {
    {"--preview-student", "NetQuiz • Xem trước dashboard sinh viên", 880, ui_student_preview_create},
    {"--preview-teacher", "NetQuiz • Xem trước dashboard giảng viên", 920, ui_teacher_preview_create},
    {"--preview-admin", "NetQuiz • Xem trước dashboard quản trị viên", 920, ui_admin_preview_create},
    {"--preview-exam", "NetQuiz • Xem trước màn hình làm bài", 920, ui_exam_create},
    {"--preview-auth", "NetQuiz • Xem trước đăng nhập và đổi mật khẩu", 920, ui_auth_preview_create},
};

static gboolean smoke_finish(gpointer data) {
    (void)data; gtk_main_quit(); return G_SOURCE_REMOVE;
}
static void *smoke_worker(void *data) {
    (void)data;
    char message[160];
    smoke_result = client_ping(smoke_host, smoke_port, message, sizeof(message)) == 0 ? 0 : 1;
    puts(message); g_idle_add(smoke_finish, NULL); return NULL;
}
static gboolean smoke_check(gpointer data) {
    (void)data;
    GtkWidget *panels[] = {
        ui_admin_create(), ui_admin_preview_create(), ui_teacher_create(), ui_teacher_preview_create(),
        ui_student_create(NULL, 0, NULL, 0),
        ui_student_preview_create(), ui_exam_create(), ui_auth_preview_create()
    };
    for (size_t i = 0; i < G_N_ELEMENTS(panels); ++i) {
        g_object_ref_sink(panels[i]); gtk_widget_destroy(panels[i]); g_object_unref(panels[i]);
    }
    pthread_t worker;
    if (pthread_create(&worker, NULL, smoke_worker, NULL)) gtk_main_quit();
    else pthread_detach(worker);
    return G_SOURCE_REMOVE;
}
int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    if (argc == 2 && !strcmp(argv[1], "--help")) {
        printf("Usage: %s [IPv4 PORT]\n       %s --preview-auth | --preview-student | --preview-teacher | --preview-admin | --preview-exam\n"
               "       %s --smoke IPv4 PORT (requires a display)\n", argv[0], argv[0], argv[0]);
        return 0;
    }
    int smoke = argc > 1 && !strcmp(argv[1], "--smoke");
    const PreviewMode *preview = NULL;
    if (argc > 1) {
        for (size_t i = 0; i < G_N_ELEMENTS(preview_modes); ++i)
            if (!strcmp(argv[1], preview_modes[i].option))
                preview = &preview_modes[i];
    }
    int index = smoke || preview ? 2 : 1;
    int has_endpoint = !preview && argc == index + 2;
    if (argc != index && !has_endpoint) {
        fprintf(stderr, "Invalid arguments; see --help.\n");
        return 1;
    }
    const char *host = has_endpoint ? argv[index] : "127.0.0.1";
    unsigned short port = 8888;
    if (has_endpoint && protocol_parse_port(argv[index + 1], &port)) { fprintf(stderr, "Invalid port.\n"); return 1; }
    if (!gtk_init_check(NULL, NULL)) { fprintf(stderr, "No GTK display. Use WSLg or xvfb-run for tests.\n"); return 1; }
    GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    const char *title = preview ? preview->title : "NetQuiz";
    gtk_window_set_title(GTK_WINDOW(window), title);
    GtkHeaderBar *header = GTK_HEADER_BAR(gtk_header_bar_new());
    gtk_header_bar_set_title(header, title);
    gtk_header_bar_set_show_close_button(header, TRUE);
    gtk_header_bar_set_decoration_layout(header, ":minimize,maximize,close");
    gtk_window_set_titlebar(GTK_WINDOW(window), GTK_WIDGET(header));
    gtk_window_set_default_size(GTK_WINDOW(window), preview ? preview->width : 780, preview ? 740 : 510);
    GtkWidget *content = preview ? preview->create() : ui_login_create(has_endpoint || smoke ? host : NULL, port);
    gtk_container_add(GTK_CONTAINER(window), content);
    g_signal_connect(window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    gtk_widget_show_all(window);
    if (smoke) { smoke_host = host; smoke_port = port; g_idle_add(smoke_check, NULL); }
    gtk_main();
    return smoke ? smoke_result : 0;
}
