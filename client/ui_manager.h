#ifndef NETQUIZ_UI_MANAGER_H
#define NETQUIZ_UI_MANAGER_H
#include <gtk/gtk.h>
#include "protocol.h"
GtkWidget *ui_login_create(const char *host, unsigned short port);
GtkWidget *ui_admin_create(void);
GtkWidget *ui_teacher_create(void);
GtkWidget *ui_student_create(void);
GtkWidget *ui_exam_create(void);
GtkWidget *ui_charts_create(void);
/* TODO: select dashboard only after verified RES_LOGIN, never a local role toggle. */
#endif
