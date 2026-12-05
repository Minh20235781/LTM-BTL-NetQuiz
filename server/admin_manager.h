#ifndef NETQUIZ_ADMIN_MANAGER_H
#define NETQUIZ_ADMIN_MANAGER_H
#include "protocol.h"
int admin_may_change_account(int is_self, UserRole current_role,
                             UserRole next_role, int will_lock, int active_admins);
/* TODO: apply this guard inside a transaction locking the relevant admin rows. */
/* TODO: user CRUD, audit/statistics, kick session and emergency room handling. */
#endif
