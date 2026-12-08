#include "ui_manager.h"

typedef struct {
    size_t count;
    UiScorePoint points[];
} ScoreChart;

static void draw_label(cairo_t *cr, PangoLayout *layout, const char *text,
                       double x, double y, double align) {
    pango_layout_set_text(layout, text, -1);
    int width;
    pango_layout_get_pixel_size(layout, &width, NULL);
    cairo_move_to(cr, x - width * align, y);
    pango_cairo_show_layout(cr, layout);
}

static double point_x(size_t index, size_t count, double left, double width) {
    return left + width * (count == 1 ? 0.5 : (double)index / (double)(count - 1));
}

static double point_y(double score, double top, double height) {
    return top + height * (1.0 - CLAMP(score, 0.0, 10.0) / 10.0);
}

static void draw_grid(cairo_t *cr, PangoLayout *labels, double left, double top,
                      double width, double height, unsigned int step, unsigned int intervals) {
    cairo_set_line_width(cr, 1.0);
    for (unsigned int i = 0; i <= intervals; ++i) {
        double y = top + height * (1.0 - (double)i / intervals);
        cairo_set_source_rgb(cr, 0.87, 0.90, 0.94);
        cairo_move_to(cr, left, y);
        cairo_line_to(cr, left + width, y);
        cairo_stroke(cr);
        char text[16];
        g_snprintf(text, sizeof(text), "%u", i * step);
        cairo_set_source_rgb(cr, 0.30, 0.37, 0.46);
        draw_label(cr, labels, text, left - 10, y - 8, 1.0);
    }
}

static gboolean draw_chart(GtkWidget *widget, cairo_t *cr, gpointer data) {
    const ScoreChart *chart = data;
    const double left = 42.0, right = 44.0, top = 30.0, bottom = 30.0;
    double width = gtk_widget_get_allocated_width(widget) - left - right;
    double height = gtk_widget_get_allocated_height(widget) - top - bottom;
    if (width < 1.0 || height < 1.0 || chart->count == 0) return FALSE;

    PangoLayout *labels = pango_cairo_create_layout(cr);
    PangoFontDescription *font = pango_font_description_from_string("Sans 9");
    pango_layout_set_font_description(labels, font);
    pango_font_description_free(font);
    draw_grid(cr, labels, left, top, width, height, 2, 5);
    draw_label(cr, labels, "Điểm / 10", left, 3, 0);

    cairo_set_source_rgb(cr, 0.15, 0.40, 0.72);
    cairo_set_line_width(cr, 2.4);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_new_path(cr);
    cairo_move_to(cr, point_x(0, chart->count, left, width),
                  point_y(chart->points[0].score, top, height));
    for (size_t i = 1; i < chart->count; ++i) {
        double x = point_x(i, chart->count, left, width);
        double y = point_y(chart->points[i].score, top, height);
        cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);
    if (chart->count <= 20) {
        for (size_t i = 0; i < chart->count; ++i) {
            double x = point_x(i, chart->count, left, width);
            double y = point_y(chart->points[i].score, top, height);
            cairo_new_sub_path(cr);
            cairo_arc(cr, x, y, 3.5, 0, 2 * G_PI);
        }
        cairo_fill(cr);
    }

    cairo_set_source_rgb(cr, 0.30, 0.37, 0.46);
    size_t label_slots = (size_t)(width / 90.0) + 1;
    size_t label_count = MIN(chart->count, label_slots);
    for (size_t i = 0; i < label_count; ++i) {
        size_t point = label_count == 1 ? 0 : i * (chart->count - 1) / (label_count - 1);
        double x = point_x(point, chart->count, left, width);
        draw_label(cr, labels, chart->points[point].label, x, top + height + 9, 0.5);
    }
    g_object_unref(labels);
    return FALSE;
}

GtkWidget *ui_charts_create(const UiScorePoint *points, size_t count) {
    ScoreChart *chart = g_malloc(sizeof(*chart) + count * sizeof(*points));
    chart->count = count;
    for (size_t i = 0; i < count; ++i)
        chart->points[i] = points[i];
    GtkWidget *area = gtk_drawing_area_new();
    gtk_widget_set_name(area, "student-score-chart");
    gtk_widget_set_size_request(area, -1, 205);
    g_object_set_data_full(G_OBJECT(area), "score-chart-data", chart, g_free);
    g_signal_connect(area, "draw", G_CALLBACK(draw_chart), chart);
    return area;
}

static const char *const band_labels[] = {"0–<2", "2–<4", "4–<6", "6–<8", "8–10"};
typedef struct {
    unsigned int counts[G_N_ELEMENTS(band_labels)];
    unsigned int max_count;
} ScoreDistribution;

static gboolean draw_distribution(GtkWidget *widget, cairo_t *cr, gpointer data) {
    const ScoreDistribution *distribution = data;
    const double left = 44.0, top = 34.0;
    double width = gtk_widget_get_allocated_width(widget) - left - 18;
    double height = gtk_widget_get_allocated_height(widget) - top - 46;
    if (width < 1.0 || height < 1.0 || distribution->max_count == 0) return FALSE;

    PangoLayout *labels = pango_cairo_create_layout(cr);
    PangoFontDescription *font = pango_font_description_from_string("Sans 9");
    pango_layout_set_font_description(labels, font);
    pango_font_description_free(font);
    unsigned int step = 1 + (distribution->max_count - 1) / 5;
    unsigned int intervals = 1 + (distribution->max_count - 1) / step;
    double scale_max = (double)step * intervals;
    draw_grid(cr, labels, left, top, width, height, step, intervals);
    draw_label(cr, labels, "Số bài nộp", left, 3, 0);

    double slot = width / G_N_ELEMENTS(band_labels);
    double bar_width = MIN(64.0, slot * 0.64);
    for (size_t i = 0; i < G_N_ELEMENTS(band_labels); ++i) {
        unsigned int count = distribution->counts[i];
        double x = left + (i + 0.5) * slot;
        double bar_height = height * count / scale_max;
        double y = top + height - bar_height;
        cairo_set_source_rgb(cr, 0.15, 0.40, 0.72);
        cairo_rectangle(cr, x - bar_width / 2.0, y, bar_width, bar_height);
        cairo_fill(cr);
        char text[16];
        g_snprintf(text, sizeof(text), "%u", count);
        cairo_set_source_rgb(cr, 0.30, 0.37, 0.46);
        draw_label(cr, labels, text, x, y - 17, 0.5);
        draw_label(cr, labels, band_labels[i], x, top + height + 8, 0.5);
    }
    draw_label(cr, labels, "Khoảng điểm / 10", left + width / 2, top + height + 26, 0.5);
    g_object_unref(labels);
    return FALSE;
}

GtkWidget *ui_distribution_create(void) {
    ScoreDistribution *distribution = g_new0(ScoreDistribution, 1);
    GtkWidget *area = gtk_drawing_area_new();
    gtk_widget_set_name(area, "teacher-score-chart");
    gtk_widget_set_size_request(area, 270, 260);
    g_object_set_data_full(G_OBJECT(area), "score-distribution", distribution, g_free);
    g_signal_connect(area, "draw", G_CALLBACK(draw_distribution), distribution);
    return area;
}

void ui_distribution_set_scores(GtkWidget *chart, const double *scores, size_t count) {
    ScoreDistribution *distribution = g_object_get_data(G_OBJECT(chart), "score-distribution");
    *distribution = (ScoreDistribution){0};
    for (size_t i = 0; i < count; ++i) {
        double score = scores[i];
        if (!(score >= 0.0 && score <= 10.0)) continue;
        size_t band = MIN((size_t)(score / 2), G_N_ELEMENTS(band_labels) - 1);
        unsigned int band_count = ++distribution->counts[band];
        distribution->max_count = MAX(distribution->max_count, band_count);
    }
    gtk_widget_queue_draw(chart);
}
