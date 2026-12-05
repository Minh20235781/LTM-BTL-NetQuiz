#include "ui_manager.h"
static gboolean draw_chart(GtkWidget *widget, cairo_t *cr, gpointer data) {
    (void)widget; (void)data;
    cairo_set_source_rgb(cr, 0.2, 0.2, 0.2);
    cairo_move_to(cr, 20, 35);
    cairo_show_text(cr, "No statistics loaded");
    return FALSE;
}
GtkWidget *ui_charts_create(void) {
    GtkWidget *area = gtk_drawing_area_new();
    gtk_widget_set_size_request(area, 480, 300);
    g_signal_connect(area, "draw", G_CALLBACK(draw_chart), NULL);
    return area;
}
