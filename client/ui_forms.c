#include "ui_forms.h"
#include <string.h>

UiForm ui_form_create(GtkWidget *parent, const char *title, const char *accept) {
    GtkWindow *window = GTK_WINDOW(gtk_widget_get_toplevel(parent));
    UiForm form = {0};
    form.dialog = gtk_dialog_new_with_buttons(title, window,
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "Hủy", GTK_RESPONSE_CANCEL, accept, GTK_RESPONSE_ACCEPT, NULL);
    gtk_window_set_default_size(GTK_WINDOW(form.dialog), 520, -1);
    gtk_dialog_set_default_response(GTK_DIALOG(form.dialog), GTK_RESPONSE_ACCEPT);
    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(form.dialog));
    gtk_container_set_border_width(GTK_CONTAINER(content), 18);
    form.grid = GTK_GRID(gtk_grid_new());
    gtk_grid_set_row_spacing(form.grid, 8);
    gtk_grid_set_column_spacing(form.grid, 14);
    gtk_box_pack_start(GTK_BOX(content), GTK_WIDGET(form.grid), TRUE, TRUE, 0);
    form.status = GTK_LABEL(gtk_label_new(""));
    gtk_label_set_line_wrap(form.status, TRUE);
    gtk_label_set_xalign(form.status, 0);
    gtk_box_pack_start(GTK_BOX(content), GTK_WIDGET(form.status), FALSE, FALSE, 8);
    return form;
}

GtkWidget *ui_form_field(UiForm *form, const char *label, GtkWidget *field) {
    GtkWidget *caption = gtk_label_new(label);
    gtk_label_set_xalign(GTK_LABEL(caption), 0);
    gtk_label_set_yalign(GTK_LABEL(caption), 0.5);
    gtk_label_set_mnemonic_widget(GTK_LABEL(caption), field);
    gtk_grid_attach(form->grid, caption, 0, form->row, 1, 1);
    gtk_grid_attach(form->grid, field, 1, form->row++, 1, 1);
    gtk_widget_set_hexpand(field, TRUE);
    return field;
}

GtkEntry *ui_form_entry(UiForm *form, const char *label, const char *value, int max_length) {
    GtkEntry *entry = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_max_length(entry, max_length);
    gtk_entry_set_text(entry, value ? value : "");
    gtk_entry_set_activates_default(entry, TRUE);
    ui_form_field(form, label, GTK_WIDGET(entry));
    return entry;
}

GtkComboBoxText *ui_form_combo(UiForm *form, const char *label, const char *const *options, size_t count) {
    GtkComboBoxText *combo = GTK_COMBO_BOX_TEXT(gtk_combo_box_text_new());
    for (size_t i = 0; i < count; ++i)
        gtk_combo_box_text_append_text(combo, options[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 0);
    ui_form_field(form, label, GTK_WIDGET(combo));
    return combo;
}

GtkSpinButton *ui_form_spin(UiForm *form, const char *label, int minimum, int maximum, int value) {
    GtkSpinButton *spin = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(minimum, maximum, 1));
    gtk_spin_button_set_value(spin, value);
    ui_form_field(form, label, GTK_WIDGET(spin));
    return spin;
}

gboolean ui_confirm(GtkWidget *parent, const char *title, const char *message, const char *accept) {
    GtkWindow *window = GTK_WINDOW(gtk_widget_get_toplevel(parent));
    GtkWidget *dialog = gtk_message_dialog_new(window, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", title);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s", message);
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "Hủy", GTK_RESPONSE_CANCEL, accept, GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_CANCEL);
    gboolean confirmed = gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT;
    gtk_widget_destroy(dialog);
    return confirmed;
}

gboolean ui_username_valid(const char *username) {
    static const char allowed[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-";
    size_t length = strlen(username);
    return length >= 3 && length <= 32 && strspn(username, allowed) == length;
}
