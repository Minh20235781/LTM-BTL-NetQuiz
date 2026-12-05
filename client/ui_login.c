#include "ui_manager.h"
#include "client_network.h"
#include <pthread.h>
#include <stdlib.h>

typedef struct {
    GtkWidget *host, *port, *status, *button;
    gint refs;
    gboolean closed;
} LoginUi;
typedef struct { LoginUi *ui; char *host; unsigned short port; char message[160]; } PingJob;
static void release_ui(LoginUi *ui) { if (g_atomic_int_dec_and_test(&ui->refs)) g_free(ui); }
static void on_destroy(GtkWidget *widget, gpointer data) {
    (void)widget; LoginUi *ui = data; ui->closed = TRUE; release_ui(ui);
}
static gboolean finish_ping(gpointer data) {
    PingJob *job = data;
    if (!job->ui->closed) {
        gtk_label_set_text(GTK_LABEL(job->ui->status), job->message);
        gtk_widget_set_sensitive(job->ui->button, TRUE);
    }
    release_ui(job->ui); g_free(job->host); g_free(job);
    return G_SOURCE_REMOVE;
}
static void *ping_worker(void *data) {
    PingJob *job = data;
    client_ping(job->host, job->port, job->message, sizeof(job->message));
    g_idle_add(finish_ping, job); return NULL;
}
static void on_ping(GtkButton *button, gpointer data) {
    (void)button; LoginUi *ui = data;
    unsigned short port;
    if (protocol_parse_port(gtk_entry_get_text(GTK_ENTRY(ui->port)), &port)) {
        gtk_label_set_text(GTK_LABEL(ui->status), "Port must be 1-65535."); return;
    }
    PingJob *job = g_new0(PingJob, 1);
    job->ui = ui; job->port = port;
    job->host = g_strdup(gtk_entry_get_text(GTK_ENTRY(ui->host)));
    g_atomic_int_inc(&ui->refs);
    gtk_widget_set_sensitive(ui->button, FALSE);
    gtk_label_set_text(GTK_LABEL(ui->status), "Connecting...");
    pthread_t worker;
    if (pthread_create(&worker, NULL, ping_worker, job)) {
        g_strlcpy(job->message, "Could not start network worker.", sizeof(job->message));
        finish_ping(job);
    } else pthread_detach(worker);
}
GtkWidget *ui_login_create(const char *host, unsigned short port) {
    LoginUi *ui = g_new0(LoginUi, 1); ui->refs = 1;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(box), 24);
    gtk_box_pack_start(GTK_BOX(box), gtk_label_new("NetQuiz - Development environment"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), gtk_label_new("Kiểm tra kết nối TCP. Đăng nhập và nghiệp vụ đang phát triển."), FALSE, FALSE, 0);
    ui->host = gtk_entry_new(); gtk_entry_set_text(GTK_ENTRY(ui->host), host);
    gtk_entry_set_placeholder_text(GTK_ENTRY(ui->host), "Server IPv4");
    ui->port = gtk_entry_new(); char text[8]; g_snprintf(text, sizeof(text), "%u", port);
    gtk_entry_set_text(GTK_ENTRY(ui->port), text);
    ui->button = gtk_button_new_with_label("Kiểm tra kết nối");
    ui->status = gtk_label_new("Chưa kết nối");
    GtkWidget *widgets[] = {ui->host, ui->port, ui->button, ui->status};
    for (size_t i = 0; i < G_N_ELEMENTS(widgets); ++i)
        gtk_box_pack_start(GTK_BOX(box), widgets[i], FALSE, FALSE, 0);
    g_signal_connect(ui->button, "clicked", G_CALLBACK(on_ping), ui);
    g_signal_connect(box, "destroy", G_CALLBACK(on_destroy), ui);
    return box;
}
