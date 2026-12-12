#ifndef RIGOR_HEADER_USES_H
#define RIGOR_HEADER_USES_H

#include "json.h"
#include "work.h"

struct header_files {
    struct work work;
    struct json_value *words;
    struct json_value *texts;
};

void header_files_open(struct work work, struct header_files *files);
bool header_file_text(struct header_files *files, struct text path, struct text *contents);
bool header_file_words(struct header_files *files, struct text path, const struct json_value **words);
size_t header_word_count(const struct json_value *words, struct text name);

#endif
