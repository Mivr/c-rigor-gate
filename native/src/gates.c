#include "gates.h"

#include "applicability_judge.h"
#include "buckfiles_judge.h"
#include "build_judge.h"
#include "catalog_judge.h"
#include "contract_judge.h"
#include "decoupling_judge.h"
#include "fuzz_judge.h"
#include "layering_judge.h"
#include "modes_judge.h"
#include "mutants_judge.h"
#include "mutants_witness.h"
#include "oracle_judge.h"
#include "perf_targets_judge.h"
#include "semantic_judge.h"
#include "sim_judge.h"
#include "structure_judge.h"
#include "suppressions_judge.h"
#include "symbols_judge.h"
#include "tests_judge.h"
#include "tests_stub_judge.h"
#include "witness_judge.h"

#include <string.h>

static const struct gate_spec all_gates[] = {
    {"applicability",
     applicability_judge,
     {{"facts", ROLE_REQUIRED}, {"structure", ROLE_REQUIRED}, {"policy", ROLE_REQUIRED}, {"third_party", ROLE_REQUIRED}, {"plan", ROLE_REQUIRED}}},
    {"buckfiles",
     buckfiles_judge,
     {{"view", ROLE_REQUIRED},
      {"plan", ROLE_REQUIRED},
      {"product", ROLE_REQUIRED},
      {"gitfacts", ROLE_REQUIRED},
      {"third_party", ROLE_REQUIRED}}},
    {"build", build_judge, {{"status", ROLE_REQUIRED}}},
    {"catalog",
     catalog_judge,
     {{"catalogs", ROLE_OPTIONAL},
      {"scans", ROLE_OPTIONAL},
      {"tree", ROLE_OPTIONAL},
      {"gitfacts", ROLE_OPTIONAL},
      {"base_locks", ROLE_OPTIONAL},
      {"approvals", ROLE_OPTIONAL},
      {"plan", ROLE_OPTIONAL},
      {"structure", ROLE_OPTIONAL}}},
    {"contract", contract_judge, {{"gitfacts", ROLE_REQUIRED}, {"task", ROLE_REQUIRED}}},
    {"decoupling",
     decoupling_judge,
     {{"config", ROLE_OPTIONAL},
      {"architecture", ROLE_OPTIONAL},
      {"baseline", ROLE_OPTIONAL},
      {"tree", ROLE_OPTIONAL},
      {"plan", ROLE_OPTIONAL},
      {"gitfacts", ROLE_OPTIONAL},
      {"facts", ROLE_OPTIONAL}}},
    {"fuzz",
     fuzz_judge,
     {{"task", ROLE_REQUIRED},
      {"plan", ROLE_OPTIONAL},
      {"policy", ROLE_OPTIONAL},
      {"applicability", ROLE_OPTIONAL},
      {"facts", ROLE_OPTIONAL},
      {"results", ROLE_OPTIONAL},
      {"regressions", ROLE_OPTIONAL}}},
    {"layering",
     layering_judge,
     {{"architecture", ROLE_OPTIONAL}, {"facts", ROLE_OPTIONAL}, {"policy", ROLE_OPTIONAL}, {"third_party", ROLE_OPTIONAL}}},
    {"mode-divergence",
     modes_judge,
     {{"plan", ROLE_REQUIRED},
      {"release", ROLE_OPTIONAL},
      {"san", ROLE_OPTIONAL},
      {"msan", ROLE_OPTIONAL},
      {"tsan", ROLE_OPTIONAL},
      {"release_san", ROLE_OPTIONAL},
      {"release_msan", ROLE_OPTIONAL},
      {"release_tsan", ROLE_OPTIONAL}}},
    {"mutants",
     mutants_judge,
     {{"task", ROLE_REQUIRED},
      {"policy", ROLE_REQUIRED},
      {"perf", ROLE_OPTIONAL},
      {"plan", ROLE_OPTIONAL},
      {"reports", ROLE_OPTIONAL},
      {"perf_results", ROLE_OPTIONAL},
      {"approvals", ROLE_OPTIONAL},
      {"head", ROLE_OPTIONAL}}},
    {"mutants-witness",
     mutants_witness_judge,
     {{"task", ROLE_REQUIRED},
      {"policy", ROLE_REQUIRED},
      {"perf", ROLE_OPTIONAL},
      {"plan", ROLE_OPTIONAL},
      {"reports", ROLE_OPTIONAL},
      {"perf_results", ROLE_OPTIONAL},
      {"approvals", ROLE_OPTIONAL},
      {"head", ROLE_OPTIONAL}}},
    {"oracle",
     oracle_judge,
     {{"task", ROLE_REQUIRED},
      {"plan", ROLE_OPTIONAL},
      {"policy", ROLE_OPTIONAL},
      {"bundle", ROLE_OPTIONAL},
      {"normalise", ROLE_OPTIONAL},
      {"excluded", ROLE_OPTIONAL},
      {"results", ROLE_OPTIONAL}}},
    {"perf",
     perf_targets_judge,
     {{"task", ROLE_REQUIRED}, {"policy", ROLE_REQUIRED}, {"perf", ROLE_OPTIONAL}, {"plan", ROLE_OPTIONAL}, {"results", ROLE_OPTIONAL}}},
    {"semantic-suppressions", semantic_judge, {{"facts", ROLE_REQUIRED}, {"policy", ROLE_REQUIRED}, {"third_party", ROLE_REQUIRED}}},
    {"sim",
     sim_judge,
     {{"task", ROLE_REQUIRED},
      {"plan", ROLE_OPTIONAL},
      {"policy", ROLE_OPTIONAL},
      {"facts", ROLE_OPTIONAL},
      {"results", ROLE_OPTIONAL},
      {"spec", ROLE_OPTIONAL},
      {"regressions", ROLE_OPTIONAL},
      {"salt", ROLE_OPTIONAL},
      {"applicability", ROLE_OPTIONAL}}},
    {"structure",
     structure_judge,
     {{"policy", ROLE_REQUIRED}, {"plan", ROLE_REQUIRED}, {"tree", ROLE_REQUIRED}, {"structure", ROLE_OPTIONAL}}},
    {"suppressions", suppressions_judge, {{"gitfacts", ROLE_REQUIRED}, {"approvals", ROLE_REQUIRED}, {"product", ROLE_REQUIRED}}},
    {"symbols",
     symbols_judge,
     {{"facts", ROLE_REQUIRED},
      {"policy", ROLE_REQUIRED},
      {"libc", ROLE_REQUIRED},
      {"libc_android", ROLE_OPTIONAL},
      {"threads", ROLE_REQUIRED},
      {"third_party", ROLE_REQUIRED},
      {"ram_budget", ROLE_OPTIONAL},
      {"scopes", ROLE_OPTIONAL}}},
    {"tests-msan", sanitizer_tests_judge, {{"task", ROLE_REQUIRED},
      {"plan", ROLE_REQUIRED},
      {"release", ROLE_REQUIRED},
      {"results", ROLE_REQUIRED},
      {"expected", ROLE_REQUIRED},
      {"approvals", ROLE_REQUIRED}}},
    {"tests-release", tests_judge,
     {{"task", ROLE_REQUIRED},
      {"results", ROLE_REQUIRED},
      {"expected", ROLE_REQUIRED},
      {"previous", ROLE_OPTIONAL},
      {"approvals", ROLE_REQUIRED}}},
    {"tests-san", tests_judge,
     {{"task", ROLE_REQUIRED},
      {"results", ROLE_REQUIRED},
      {"expected", ROLE_REQUIRED},
      {"previous", ROLE_OPTIONAL},
      {"approvals", ROLE_REQUIRED}}},
    {"tests-stub",
     tests_stub_judge,
     {{"task", ROLE_REQUIRED},
      {"release", ROLE_OPTIONAL},
      {"san", ROLE_OPTIONAL},
      {"expected", ROLE_REQUIRED},
      {"previous", ROLE_REQUIRED}}},
    {"tests-tsan", sanitizer_tests_judge, {{"task", ROLE_REQUIRED},
      {"plan", ROLE_REQUIRED},
      {"release", ROLE_REQUIRED},
      {"results", ROLE_REQUIRED},
      {"expected", ROLE_REQUIRED},
      {"approvals", ROLE_REQUIRED}}},
    {"witness-tests",
     witness_judge,
     {{"task", ROLE_REQUIRED},
      {"policy", ROLE_REQUIRED},
      {"gitfacts", ROLE_REQUIRED},
      {"witness", ROLE_OPTIONAL},
      {"plan", ROLE_REQUIRED},
      {"status", ROLE_OPTIONAL},
      {"expected", ROLE_OPTIONAL},
      {"approvals", ROLE_OPTIONAL},
      {"release", ROLE_OPTIONAL},
      {"san", ROLE_OPTIONAL}}},
};

size_t gate_count(void)
{
    return sizeof all_gates / sizeof all_gates[0];
}

const struct gate_spec *gate_at(size_t index)
{
    return index < gate_count() ? &all_gates[index] : NULL;
}

const struct gate_spec *gate_find(const char *name)
{
    for (size_t i = 0; i < gate_count(); i++) {
        if (strcmp(all_gates[i].name, name) == 0) {
            return &all_gates[i];
        }
    }
    return NULL;
}

bool gate_is_implemented(const struct gate_spec *gate)
{
    return gate->judge != NULL;
}

size_t gate_role_count(const struct gate_spec *gate)
{
    size_t count = 0;
    while (count < MAX_ROLES && gate->roles[count].name != NULL) {
        count++;
    }
    return count;
}

bool gate_role_is_required(const struct gate_spec *gate, struct text role)
{
    for (size_t i = 0; i < gate_role_count(gate); i++) {
        if (text_is(role, gate->roles[i].name)) {
            return gate->roles[i].kind == ROLE_REQUIRED;
        }
    }
    return false;
}
