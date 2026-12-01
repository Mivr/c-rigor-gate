#ifndef RIGOR_JSON_READER_H
#define RIGOR_JSON_READER_H

#include "failure.h"
#include "json.h"

enum { JSON_MAX_DEPTH = 9997 };
enum read_outcome { READ_DONE, READ_NOTHING, READ_FAILED };

struct json_reader {
    struct arena *arena;
    struct text input;
    size_t offset;
    size_t depth;
    struct failure *failure;
    bool loose;
    struct json_value **recent;
    size_t hook_depth;
};

bool json_reader_at_end(const struct json_reader *reader);
bool json_reader_looking_at(const struct json_reader *reader, char wanted);
bool json_reader_has_word(const struct json_reader *reader, const char *word);
void json_reader_skip_space(struct json_reader *reader);
bool json_reader_error(struct json_reader *reader, const char *message, size_t byte_offset);

#endif
