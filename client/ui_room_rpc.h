#ifndef NETQUIZ_UI_ROOM_RPC_H
#define NETQUIZ_UI_ROOM_RPC_H

#include <gtk/gtk.h>
#include "client_network.h"

void ui_room_field(GString *payload, const char *value);
const char *ui_room_rpc(GtkWidget *parent, ClientSession *session,
                       uint8_t request, uint8_t expected, GString *payload, GString *reply);
GPtrArray *ui_room_list(GtkWidget *parent, ClientSession *session, const char **error);

const char *ui_query(GtkWidget *parent, ClientSession *session, uint8_t request, uint8_t response,
                     const char *const *args, size_t count, char ***values);
#endif
