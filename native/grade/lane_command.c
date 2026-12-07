#include "lane_command.h"

#include "gate_checkout.h"
#include "grade_end.h"
#include "interrupts.h"
#include "lane.h"
#include "lane_places.h"
#include "look.h"
#include "native_text.h"
#include "product_files.h"
#include "pyrepr.h"
#include "standard_files.h"
#include "tree_daemon.h"
#include "untouched.h"
#include "work_directory.h"

#include <stdlib.h>
#include <string.h>

enum { LANE_MODULES, LANE_PRODUCT, LANE_REPOSITORY, LANE_HEAD, LANE_WORK, LANE_UNCACHED, LANE_APPROVALS, LANE_SIGNERS, LANE_OPTIONS };

static const struct option_spec lane_options[LANE_OPTIONS] = {
    {"MODULE", OPTION_WORDS, 1, true}, {"--product", OPTION_VALUE, 1, true},    {"--repo", OPTION_VALUE, 1, false},
    {"--head", OPTION_VALUE, 1, false}, {"--work", OPTION_VALUE, 1, false},     {"--uncached", OPTION_FLAG, 0, false},
    {"--approvals", OPTION_VALUE, 1, false}, {"--allowed-signers", OPTION_VALUE, 1, false}};

static const struct option_parser lane_parser = {"rigor lane-mutants",
                                                 "usage: rigor lane-mutants [-h] --product PRODUCT [--repo REPO] [--head HEAD]\n"
                                                 "                          [--work WORK] [--uncached] [--approvals APPROVALS]\n"
                                                 "                          [--allowed-signers ALLOWED_SIGNERS]\n"
                                                 "                          MODULE [MODULE ...]\n",
                                                 lane_options, LANE_OPTIONS};

static bool is_label_byte(char byte)
{
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9') || (byte != '\0' && strchr("_.+-", byte) != NULL);
}

static size_t name_length(struct text label, size_t start, bool with_slash)
{
    size_t end = start;
    while (end < label.length && (is_label_byte(label.bytes[end]) || (with_slash && label.bytes[end] == '/'))) {
        end++;
    }
    return end - start;
}

static bool is_root_label(struct text given)
{
    size_t end = 2 + name_length(given, 2, true);
    if (end == given.length) {
        return true;
    }
    size_t name = given.bytes[end] == ':' ? name_length(given, end + 1, false) : 0;
    return name > 0 && end + 1 + name == given.length;
}

static struct text with_name(struct arena *arena, struct text package)
{
    struct buffer full;
    buffer_start(&full, arena);
    buffer_add_text(&full, package);
    buffer_add_byte(&full, ':');
    buffer_add_text(&full, text_after_last(package, '/'));
    return buffer_text(&full);
}

static bool refuse_label(const struct grading *grading, const char *why, struct text given)
{
    struct buffer label;
    buffer_start(&label, grading->arena);
    pyrepr_text(&label, given);
    return grading_refuse(grading, why, buffer_text(&label));
}

static bool read_label(const struct grading *grading, struct text given, struct text *label)
{
    struct text package = given;
    if (!text_starts_with(given, text_of("//")) || !is_root_label(given)) {
        return refuse_label(grading, "not a target label of the product: ", given);
    }
    while (package.length > 0 && package.bytes[package.length - 1] == '/') {
        package.length--;
    }
    bool is_named = memchr(given.bytes, ':', given.length) != NULL;
    *label = is_named || package.length == 0 ? given : with_name(grading->arena, package);
    return is_named || package.length > 0 || refuse_label(grading, "no package in ", given);
}

static bool read_modules(const struct command *command, struct lane *lane)
{
    const struct grading *grading = lane->grade.grading;
    lane->wanted.items = arena_allocate(grading->arena, (command->options.count + 1) * sizeof *lane->wanted.items);
    for (size_t i = 0; i < command->options.count; i++) {
        const struct option_use *use = &command->options.uses[i];
        if (use->option != LANE_MODULES) {
            continue;
        }
        struct text given = native_text_decode(grading->arena, use->values[0]);
        if (!read_label(grading, given, &lane->wanted.items[lane->wanted.count++])) {
            return false;
        }
    }
    return true;
}

static bool read_options(struct command *command, struct lane *lane)
{
    struct grading *grading = lane->grade.grading;
    const char *head = command_option(command, LANE_HEAD);
    grading->command = command;
    grading->statuses = json_new(grading->arena, JSON_OBJECT);
    grading->left_to_judges = json_new(grading->arena, JSON_OBJECT);
    grading->archives = json_new(grading->arena, JSON_OBJECT);
    grading->options.tier = text_of("nightly");
    grading->options.cell = text_of("product");
    grading->options.allow_dirty = true;
    grading->options.uncached = options_has(&command->options, LANE_UNCACHED);
    grading->options.head = head == NULL ? "HEAD" : head;
    grading->gate.built_from = getenv("RIGOR_GATE_COMMIT");
    const struct lane_places places = {.repository = command_option(command, LANE_REPOSITORY),
                                       .product = command_option(command, LANE_PRODUCT),
                                       .approvals = command_option(command, LANE_APPROVALS),
                                       .allowed_signers = command_option(command, LANE_SIGNERS),
                                       .work = command_option(command, LANE_WORK)};
    return lane_places_read(grading, &places);
}

static bool read_product(struct command *command, struct lane *lane)
{
    struct grading *grading = lane->grade.grading;
    return product_load(&command->context, grading->sources.product, &grading->product) && product_files_list(grading) && read_modules(command, lane);
}

static bool start(struct command *command, struct lane *lane)
{
    struct grading *grading = lane->grade.grading;
    interrupts_catch();
    return standard_files_open_missing(grading->arena, grading->failure) && read_options(command, lane) && work_directory_seal(grading) &&
           (command_option(command, LANE_HEAD) != NULL || lane_places_require_committed(grading)) &&
           read_product(command, lane) && gate_checkout_find(grading) && work_directory_open(grading) && grade_end_begin(grading) &&
           work_directory_clear(grading);
}

static bool conclude(const struct lane *lane, size_t left, int *exit_code)
{
    const struct grading *grading = lane->grade.grading;
    return tree_daemon_require_stopped(grading, "tree", left) && untouched_require(grading, lane->grade.files[0]) &&
           look_all_worked(grading->arena, grading->failure) && lane_report(lane, exit_code);
}

static bool run_lane(struct command *command, int *exit_code)
{
    struct arena *arena = command_arena(command);
    struct grading *grading = arena_allocate(arena, sizeof *grading);
    struct lane *lane = arena_allocate(arena, sizeof *lane);
    size_t left = 0;
    memset(grading, 0, sizeof *grading);
    memset(lane, 0, sizeof *lane);
    grading->arena = arena;
    grading->failure = command_failure(command);
    lane->grade.grading = grading;
    if (!grade_end_adopt(grading) || !start(command, lane)) {
        return grade_end_early(grading);
    }
    bool is_measured = lane_measure(lane) && lane_judge(lane);
    bool is_interrupted = interrupts_end() && is_measured;
    bool is_quiet = tree_daemon_stop(grading, "tree", &left);
    return grade_end_finish(grading) && is_measured && is_quiet &&
           (is_interrupted ? grading_refuse(grading, "interrupted", text_of("")) : conclude(lane, left, exit_code));
}

const struct command_entry lane_command = {"lane-mutants", NULL, &lane_parser, NULL, run_lane};
