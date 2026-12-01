#ifndef RIGOR_LANE_H
#define RIGOR_LANE_H

#include "grade.h"
#include "planner.h"
#include "text_list.h"

struct lane {
    struct grade grade;
    struct text_list wanted;
    struct planned_modules modules;
    struct planner planner;
    struct json_value *plan;
    struct json_value *built;
};

bool lane_measure(struct lane *lane);
bool lane_judge(struct lane *lane);
bool lane_report(const struct lane *lane, int *exit_code);

#endif
