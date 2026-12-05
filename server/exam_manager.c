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
