#ifndef RIGOR_LANE_PLACES_H
#define RIGOR_LANE_PLACES_H

#include "grading.h"

struct lane_places {
    const char *repository;
    const char *product;
    const char *approvals;
    const char *allowed_signers;
    const char *work;
};

bool lane_places_read(struct grading *grading, const struct lane_places *given);
bool lane_places_require_committed(const struct grading *grading);

#endif
