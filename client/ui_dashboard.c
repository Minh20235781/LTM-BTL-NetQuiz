#include "ui_dashboard.h"

static const char dashboard_css[] =
    "#netquiz-dashboard { background-color: #f3f6fa; color: #17273b; }"
    "#netquiz-dashboard .dashboard-header { background-color: #14263d; color: #f8fbff; padding: 18px 28px; }"
    "#netquiz-dashboard .dashboard-brand { font-size: 19px; font-weight: 800; }"
    "#netquiz-dashboard .preview-note { color: #cbdbee; }"
    "#netquiz-dashboard .dashboard-nav button { min-height: 34px; padding: 0 16px;"
    " color: #425b75; background: #ffffff; border-color: #d5e0ed; }"
    "#netquiz-dashboard .dashboard-nav button:checked { background: #dcecff; color: #164985;"
    " border-color: #aac9ee; }"
    "#netquiz-dashboard .page-title { font-size: 25px; font-weight: 800; }"
    "#netquiz-dashboard .card-title { font-size: 16px; font-weight: 700; }"
    "#netquiz-dashboard .stat-value { font-size: 26px; font-weight: 800; }"
    "#netquiz-dashboard .exam-answered { background: #dff4e9; color: #075b43; }"
    "#netquiz-dashboard .exam-current { border-color: #2361a8; font-weight: 700; }"
    "#netquiz-dashboard .prep-clock { color: #185bb5; font-size: 46px; font-weight: 800; }"
    "#netquiz-dashboard .prep-clock.urgent { color: #b54428; }"
    "#netquiz-dashboard .prep-action { padding: 10px 16px; border-radius: 8px; font-weight: 600; }"
    "#netquiz-dashboard .exam-clock { font-size: 24px; font-weight: 800; }"
    "#netquiz-dashboard .exam-clock.urgent { color: #ffb9aa; }"
    "#netquiz-dashboard .exam-warning { background-color: #fff0d3; color: #754500;"
    " border-radius: 8px; padding: 8px 12px; }"
    "#netquiz-dashboard .muted { color: #52657b; }"
    "#netquiz-dashboard .dashboard-card { background-color: #ffffff; border: 1px solid #dae3ed;"
    " border-radius: 12px; padding: 14px 18px; }"
    "#netquiz-dashboard list.dashboard-list, #netquiz-dashboard list.dashboard-list row {"
    " background-color: transparent; }"
    "#netquiz-dashboard treeview.view { color: #17273b; }"
    "#netquiz-dashboard treeview.view header button { background: #edf3fa; color: #324963;"
    " font-weight: 600; padding: 7px 9px; border-color: #dbe5ef; }"
    "#netquiz-dashboard .state-label { font-weight: 600; border-radius: 12px; padding: 4px 10px; }"
    "#netquiz-dashboard .positive { color: #075b43; background-color: #dff4e9; }"
    "#netquiz-dashboard .pending { color: #754500; background-color: #fff0d3; }"
    "#netquiz-dashboard .neutral { color: #465b72; background-color: #eaf0f6; }";

GtkWidget *ui_dashboard_label(const char *text, const char *style) {
    GtkWidget *label = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_line_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_style_context_add_class(gtk_widget_get_style_context(label), style);
    return label;
}

GtkWidget *ui_dashboard_card(void) {
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_style_context_add_class(gtk_widget_get_style_context(card), "dashboard-card");
    return card;
}

GtkWidget *ui_dashboard_room_status(RoomState state) {
    const char *text = "Chưa rõ trạng thái";
    const char *style = "neutral";
    switch (state) {
    case ROOM_WAITING:
        text = "Chưa bắt đầu";
        style = "positive";
        break;
    case ROOM_RUNNING:
        text = "Đang thi";
        style = "pending";
        break;
    case ROOM_FINISHED:
        text = "Đã kết thúc";
        break;
    case ROOM_CANCELLED:
        text = "Đã hủy";
        break;
    }
    GtkWidget *label = ui_dashboard_label(text, style);
    gtk_style_context_add_class(gtk_widget_get_style_context(label), "state-label");
    gtk_widget_set_valign(label, GTK_ALIGN_CENTER);
    return label;
}

void ui_dashboard_add_page(GtkStack *stack, GtkWidget *page, const char *name, const char *title) {
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_margin_start(page, 28);
    gtk_widget_set_margin_end(page, 28);
    gtk_widget_set_margin_bottom(page, 20);
    gtk_container_add(GTK_CONTAINER(scroll), page);
    gtk_stack_add_titled(stack, scroll, name, title);
}

static void remove_dashboard_style(GtkWidget *dashboard, gpointer provider) {
    gtk_style_context_remove_provider_for_screen(gtk_widget_get_screen(dashboard), GTK_STYLE_PROVIDER(provider));
}

void ui_dashboard_apply_style(GtkWidget *root) {
    gtk_widget_set_name(root, "netquiz-dashboard");
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider, dashboard_css, -1, NULL);
    GdkScreen *screen = gtk_widget_get_screen(root);
    gtk_style_context_add_provider_for_screen(screen, GTK_STYLE_PROVIDER(provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_set_data_full(G_OBJECT(root), "dashboard-css", provider, g_object_unref);
    g_signal_connect(root, "destroy", G_CALLBACK(remove_dashboard_style), provider);
}

/* A preferred width caps a centered box without increasing its minimum width.
 * The window can shrink again after leaving maximized mode. */
typedef struct {
    GtkBox parent;
    int maximum;
} CenteredBox;
typedef GtkBoxClass CenteredBoxClass;
G_DEFINE_TYPE(CenteredBox, centered_box, GTK_TYPE_BOX)

static void preferred_width(GtkWidget *widget, int *minimum, int *natural) {
    GTK_WIDGET_CLASS(centered_box_parent_class)->get_preferred_width(widget, minimum, natural);
    *natural = MAX(*minimum, ((CenteredBox *)widget)->maximum);
}

static void centered_box_class_init(CenteredBoxClass *klass) {
    GTK_WIDGET_CLASS(klass)->get_preferred_width = preferred_width;
}

static void centered_box_init(CenteredBox *box) {
    gtk_widget_set_halign(GTK_WIDGET(box), GTK_ALIGN_CENTER);
}

GtkWidget *ui_centered_box(int maximum, int spacing) {
    CenteredBox *box = g_object_new(centered_box_get_type(), "orientation", GTK_ORIENTATION_VERTICAL,
                                    "spacing", spacing, NULL);
    box->maximum = maximum;
    return GTK_WIDGET(box);
}

GtkWidget *ui_dashboard_create(const char *role, gboolean preview, GtkStack **stack) {
    GtkWidget *dashboard = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    ui_dashboard_apply_style(dashboard);
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    gtk_style_context_add_class(gtk_widget_get_style_context(header), "dashboard-header");
    gtk_box_pack_start(GTK_BOX(header), ui_dashboard_label("NetQuiz", "dashboard-brand"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(header), ui_dashboard_label(role, "preview-note"), FALSE, FALSE, 0);
    if (preview)
        gtk_box_pack_end(GTK_BOX(header), ui_dashboard_label("Bản xem trước · Dữ liệu mẫu", "preview-note"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(dashboard), header, FALSE, FALSE, 0);

    GtkWidget *body = ui_centered_box(1176, 14);
    gtk_box_pack_start(GTK_BOX(dashboard), body, TRUE, TRUE, 0);
    *stack = GTK_STACK(gtk_stack_new());
    GtkWidget *switcher = gtk_stack_switcher_new();
    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(switcher), *stack);
    gtk_widget_set_halign(switcher, GTK_ALIGN_START);
    gtk_widget_set_margin_start(switcher, 28);
    gtk_style_context_add_class(gtk_widget_get_style_context(switcher), "dashboard-nav");
    gtk_box_pack_start(GTK_BOX(body), switcher, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(body), GTK_WIDGET(*stack), TRUE, TRUE, 0);

    return dashboard;
}
