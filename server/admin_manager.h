#ifndef NETQUIZ_ADMIN_MANAGER_H
#define NETQUIZ_ADMIN_MANAGER_H
#include "protocol.h"
int admin_may_change_account(int is_self, UserRole current_role,
                             UserRole next_role, int will_lock, int active_admins);
const char *admin_role_to_str(UserRole role);
UserRole admin_role_from_str(const char *str);
#endif
