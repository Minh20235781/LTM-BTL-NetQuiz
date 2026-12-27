#include "exam_manager.h"
#include <stdint.h>
int exam_config_valid(int total, int minutes, int easy, int medium, int hard) {
    return total > 0 && minutes > 0 && easy >= 0 && medium >= 0 && hard >= 0 &&
        (int64_t)easy + medium + hard == total;
}
double exam_score(int correct, int total) {
    if (total <= 0 || correct < 0 || correct > total) return -1.0;
    return (double)correct * 10.0 / total;
}
int room_visible_to(UserRole role, int is_owner, int is_assigned) {
    return role == ROLE_ADMIN || (role == ROLE_TEACHER && is_owner) ||
        (role == ROLE_STUDENT && is_assigned);
}
int room_may_join(UserRole role, RoomState state, int is_assigned, int admission_open) {
    return role == ROLE_STUDENT && is_assigned &&
        (state == ROOM_WAITING || (state == ROOM_RUNNING && admission_open));
}
int room_may_assign(UserRole role, RoomState state, int is_owner) {
    return role == ROLE_TEACHER && state == ROOM_WAITING && is_owner;
}
int question_visible_to(UserRole role, int is_creator, int is_approved) {
    return role == ROLE_ADMIN || (role == ROLE_TEACHER && (is_creator || is_approved));
}
int question_eligible(QuestionUsage usage, QuestionUsage requested, int is_approved) {
    return is_approved && (usage == QUESTION_PRACTICE || usage == QUESTION_EXAM) && usage == requested;
}
