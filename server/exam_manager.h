#ifndef NETQUIZ_EXAM_MANAGER_H
#define NETQUIZ_EXAM_MANAGER_H
#include "protocol.h"

/* Dùng cùng mốc mở sảnh trên danh sách, lúc vào phòng và lúc chấm vắng. */
#define EXAM_STRINGIFY_(n) #n
#define EXAM_STRINGIFY(n) EXAM_STRINGIFY_(n)
#define EXAM_CUTOFF_SQL "(r.start_time + interval '" EXAM_STRINGIFY(EXAM_PREP_SEC) " seconds')"
typedef enum { QUESTION_PRACTICE, QUESTION_EXAM } QuestionUsage;
int exam_config_valid(int total, int minutes, int easy, int medium, int hard);
double exam_score(int correct, int total);
/* Flags must come from server identity/DB lookups, never client-supplied role or IDs. */
int room_visible_to(UserRole role, int is_owner, int is_assigned);
int room_may_join(UserRole role, RoomState state, int is_assigned, int admission_open);
int room_may_assign(UserRole role, RoomState state, int is_owner);
int question_visible_to(UserRole role, int is_creator, int is_approved);
int question_eligible(QuestionUsage usage, QuestionUsage requested, int is_approved);
/* TODO (Minh): room registry, per-user shuffled exams, deadlines, submissions. */
#endif
