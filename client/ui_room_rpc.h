#ifndef NETQUIZ_UI_ROOM_RPC_H
#define NETQUIZ_UI_ROOM_RPC_H

#include <gtk/gtk.h>
#include "client_network.h"

void ui_room_field(GString *payload, const char *value);
const char *ui_room_rpc(GtkWidget *parent, ClientSession *session,
                       uint8_t request, uint8_t expected, GString *payload, GString *reply);
GPtrArray *ui_room_list(GtkWidget *parent, ClientSession *session, const char **error);
GPtrArray *ui_parse_rooms(char **fields);

#define UI_REFRESH_SECONDS 4
/* Trường trả về thuộc về bộ nhớ đệm. NULL báo lỗi khi chưa có dữ liệu để hiển thị. */
typedef void (*UiLiveRender)(gpointer data, char **fields);
void ui_live_bind(GtkWidget *widget, ClientSession *session, uint8_t request, uint8_t response,
                  UiLiveRender render, gpointer data);
void ui_live_set(GtkWidget *widget, const char *const *args, size_t count, char **current);

const char *ui_query(GtkWidget *parent, ClientSession *session, uint8_t request, uint8_t response,
                     const char *const *args, size_t count, char ***values);
#endif
