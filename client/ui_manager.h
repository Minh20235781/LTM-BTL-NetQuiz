#ifndef NETQUIZ_UI_MANAGER_H
#define NETQUIZ_UI_MANAGER_H
#include <gtk/gtk.h>
#include "client_network.h"
#include "exam_network.h"
#include "protocol.h"

typedef struct {
    char *id, *name, *subject, *roster, *owner, *submitted;
    gboolean admission_open;
    unsigned questions, minutes, easy, medium, hard;
    RoomState state;
} UiLiveRoom;

typedef struct {
    const char *name;
    const char *subject;
    unsigned int minutes;
    RoomState state;
} UiStudentRoom;

typedef struct {
    const char *name;
    const char *submitted_on;
    gboolean practice;
    unsigned int correct;
    unsigned int total;
    double score;
} UiStudentResult;

typedef struct {
    double score;
    char label[16];
} UiScorePoint;

typedef struct {
    int id;
    char *prompt;
    char *options[4];
} LiveExamQuestion;

GtkWidget *ui_login_create(const char *host, unsigned short port);
GtkWidget *ui_auth_preview_create(void);
GtkWidget *ui_admin_create(void);
GtkWidget *ui_admin_live_create(ClientSession *session, const GPtrArray *rooms);
GtkWidget *ui_admin_preview_create(void);
GtkWidget *ui_teacher_create(void);
GtkWidget *ui_teacher_live_create(ClientSession *session, const GPtrArray *rooms);
GtkWidget *ui_teacher_preview_create(void);
/* Results are ordered by submission time, from oldest to newest. */
GtkWidget *ui_student_create(const UiStudentRoom *rooms, size_t room_count,
                             const UiStudentResult *results, size_t result_count);
GtkWidget *ui_student_preview_create(void);
GtkWidget *ui_student_preview_for(const char *student);
GtkWidget *ui_student_live_create(ClientSession *session, const GPtrArray *rooms,
                                  char **history, const char *history_error);
GtkWidget *ui_exam_create(void);
typedef void (*UiExamResultFunc)(const char *title, gboolean practice, unsigned correct, unsigned total, gpointer data);
typedef void (*UiExamBackFunc)(gpointer data);
GtkWidget *ui_exam_live_create(const char *title, const char *student, ClientPaper *paper,
                               ExamLink *link, UiExamBackFunc on_back, gpointer data);
void ui_exam_live_event(GtkWidget *exam, const ExamEvent *event);
unsigned ui_practice_available(int difficulty);
GtkWidget *ui_exam_preview_create(const char *title, const char *student, unsigned minutes,
                                  gboolean practice, int difficulty, unsigned count,
                                  UiExamResultFunc on_result, UiExamBackFunc on_back, gpointer data);
GtkWidget *ui_practice_exam_create(ClientSession *session, const char *title, long room_id,
                               unsigned duration_sec, const LiveExamQuestion *items, size_t count,
                               UiExamBackFunc on_back, gpointer data);
/* Panel luyện tập dùng chung cho cả dashboard Sinh viên và Giảng viên trong chế độ live. */
GtkWidget *ui_practice_launcher_create(ClientSession *session, GtkStack *flow,
                                       GtkWidget *dashboard, UiExamBackFunc on_after_practice,
                                       gpointer back_data);
GtkWidget *ui_charts_create(const UiScorePoint *points, size_t count);
GtkWidget *ui_distribution_create(void);
void ui_distribution_set_scores(GtkWidget *chart, const double *scores, size_t count);
GtkWidget *ui_room_results(ClientSession *session, const char *id);
void ui_results_dialog(GtkWidget *parent, ClientSession *session, const char *id, const char *name);
GtkWidget *ui_logs_create(ClientSession *session);
GtkWidget *ui_stats_create(ClientSession *session);
const char *ui_subjects_load(GtkWidget *parent, ClientSession *session, GtkComboBoxText *combo);
GtkWidget *ui_subjects_create(ClientSession *session);
GtkWidget *ui_questions_create(ClientSession *session);
#endif
