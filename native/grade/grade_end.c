#define _POSIX_C_SOURCE 200809L

#include "grade_end.h"

#include "file_io.h"
#include "process_tree.h"

#include <errno.h>
#include <string.h>

static const char started_mark[] = "grade.started";
static const char ended_mark[] = "grade.ended";
static const char boot_path[] = "/proc/sys/kernel/random/boot_id";

bool grade_end_adopt(const struct grading *grading)
{
    return process_tree_adopt() || grading_refuse(grading, "cannot become the subreaper of the grade's processes", text_of(""));
}

static bool refuse_unclean(const struct grading *grading)
{
    struct buffer message;
    buffer_start(&message, grading->arena);
    buffer_add_string(&message, "an earlier grade in ");
    buffer_add_string(&message, grading->work);
    buffer_add_string(&message, " started in this boot and has no clean end, so processes of it may still run; end them, then remove ");
    buffer_add_string(&message, grading_path(grading, started_mark));
    return grading_refuse(grading, "", buffer_text(&message));
}

static bool earlier_checked(const struct grading *grading, struct text boot)
{
    struct text started;
    struct text ended;
    int start_error = file_try_read(grading->arena, grading_path(grading, started_mark), &started);
    if (start_error == ENOENT) {
        return true;
    }
    if (start_error != 0) {
        return file_os_error(grading->arena, start_error, grading_path(grading, started_mark), grading->failure);
    }
    int end_error = file_try_read(grading->arena, grading_path(grading, ended_mark), &ended);
    if (end_error != 0 && end_error != ENOENT) {
        return file_os_error(grading->arena, end_error, grading_path(grading, ended_mark), grading->failure);
    }
    return end_error == 0 || !text_equal(started, boot) || refuse_unclean(grading);
}

bool grade_end_begin(struct grading *grading)
{
    struct text boot;
    if (!file_read(grading->arena, boot_path, &boot, grading->failure) || !earlier_checked(grading, boot)) {
        return false;
    }
    if (!file_write_atomic(grading->arena, grading_path(grading, started_mark), boot, grading->failure)) {
        return false;
    }
    grading->marked = true;
    return file_remove_if_present(grading->arena, grading_path(grading, ended_mark), grading->failure);
}

bool grade_end_finish(const struct grading *grading)
{
    struct rusage usage;
    memset(&usage, 0, sizeof usage);
    bool ended = process_tree_end(0, &usage) || grading_refuse(grading, "cannot list the processes, so those of the grade cannot be ended", text_of(""));
    if (!ended || !grading->marked) {
        return ended;
    }
    return file_write_atomic(grading->arena, grading_path(grading, ended_mark), text_of("ended\n"), grading->failure);
}

bool grade_end_early(const struct grading *grading)
{
    grade_end_finish(grading);
    return false;
}
