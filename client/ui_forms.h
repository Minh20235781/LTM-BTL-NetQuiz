#ifndef NETQUIZ_UI_FORMS_H
#define NETQUIZ_UI_FORMS_H

#include <gtk/gtk.h>

typedef struct {
    GtkWidget *dialog;
    GtkGrid *grid;
    GtkLabel *status;
    int row;
} UiForm;

UiForm ui_form_create(GtkWidget *parent, const char *title, const char *accept);
GtkWidget *ui_form_field(UiForm *form, const char *label, GtkWidget *field);
GtkEntry *ui_form_entry(UiForm *form, const char *label, const char *value, int max_length);
GtkComboBoxText *ui_form_combo(UiForm *form, const char *label, const char *const *options, size_t count);
GtkSpinButton *ui_form_spin(UiForm *form, const char *label, int minimum, int maximum, int value);
gboolean ui_confirm(GtkWidget *parent, const char *title, const char *message, const char *accept);
gboolean ui_username_valid(const char *username);

GtkWidget *ui_button(GtkWidget *box, const char *label, GCallback action, gpointer data);
GtkEntry *ui_filter(GtkWidget *box, const char *hint, int width);
void ui_clear_box(GtkWidget *box);
#endif
