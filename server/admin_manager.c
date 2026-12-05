#include "admin_manager.h"
int admin_may_change_account(int is_self, UserRole current_role,
                             UserRole next_role, int will_lock, int active_admins) {
    if (next_role < ROLE_TEACHER || next_role > ROLE_ADMIN) return 0;
    int removes_admin = next_role != ROLE_ADMIN || will_lock;
    if (is_self && removes_admin) return 0;
    if (current_role == ROLE_ADMIN && removes_admin && active_admins <= 1) return 0;
    return 1;
}
