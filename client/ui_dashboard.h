#ifndef NETQUIZ_UI_DASHBOARD_H
#define NETQUIZ_UI_DASHBOARD_H

#include <gtk/gtk.h>
#include "protocol.h"

GtkWidget *ui_dashboard_create(const char *role, gboolean preview, GtkStack **stack);
void ui_dashboard_add_page(GtkStack *stack, GtkWidget *page, const char *name, const char *title);
GtkWidget *ui_dashboard_label(const char *text, const char *style);
GtkWidget *ui_dashboard_card(void);
GtkWidget *ui_dashboard_room_status(RoomState state);
void ui_dashboard_apply_style(GtkWidget *root);
GtkWidget *ui_centered_box(int maximum, int spacing);

#endif
