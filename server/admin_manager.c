#include "admin_manager.h"
#include <string.h>

int admin_may_change_account(int is_self, UserRole current_role,
                             UserRole next_role, int will_lock, int active_admins) {
    if (next_role < ROLE_TEACHER || next_role > ROLE_ADMIN) return 0;
    int removes_admin = next_role != ROLE_ADMIN || will_lock;
    if (is_self && removes_admin) return 0;
    if (current_role == ROLE_ADMIN && removes_admin && active_admins <= 1) return 0;
    return 1;
}

const char *admin_role_to_str(UserRole role) {
    switch (role) {
    case ROLE_ADMIN: return "ADMIN";
    case ROLE_TEACHER: return "TEACHER";
    case ROLE_STUDENT: return "STUDENT";
    default: return "NONE";
    }
}

UserRole admin_role_from_str(const char *str) {
    if (!str) return ROLE_NONE;
    if (strcmp(str, "ADMIN") == 0 || strcmp(str, "3") == 0) return ROLE_ADMIN;
    if (strcmp(str, "TEACHER") == 0 || strcmp(str, "1") == 0) return ROLE_TEACHER;
    if (strcmp(str, "STUDENT") == 0 || strcmp(str, "2") == 0) return ROLE_STUDENT;
    return ROLE_NONE;
}
