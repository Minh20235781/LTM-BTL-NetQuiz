#include "ui_manager.h"
#include "client_network.h"
#include <signal.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
static int smoke_result = 1;
static const char *smoke_host;
static unsigned short smoke_port;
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
    GtkWidget *panels[] = {ui_admin_create(), ui_teacher_create(), ui_student_create(), ui_exam_create(), ui_charts_create()};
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
        printf("Usage: %s [IPv4 PORT]\n       %s --smoke IPv4 PORT (requires a display)\n", argv[0], argv[0]);
        return 0;
    }
    int smoke = argc > 1 && !strcmp(argv[1], "--smoke");
    int index = smoke ? 2 : 1;
    if (argc != index && argc != index + 2) { fprintf(stderr, "Expected IPv4 PORT; see --help.\n"); return 1; }
    const char *host = argc > index ? argv[index] : "127.0.0.1";
    unsigned short port = 8888;
    if (argc > index && protocol_parse_port(argv[index + 1], &port)) { fprintf(stderr, "Invalid port.\n"); return 1; }
    if (!gtk_init_check(NULL, NULL)) { fprintf(stderr, "No GTK display. Use WSLg or xvfb-run for tests.\n"); return 1; }
    GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "NetQuiz");
    gtk_window_set_default_size(GTK_WINDOW(window), 620, 340);
    gtk_container_add(GTK_CONTAINER(window), ui_login_create(host, port));
    g_signal_connect(window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    gtk_widget_show_all(window);
    if (smoke) { smoke_host = host; smoke_port = port; g_idle_add(smoke_check, NULL); }
    gtk_main();
    return smoke ? smoke_result : 0;
}
