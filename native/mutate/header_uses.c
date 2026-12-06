#include "header_uses.h"

#include "file_io.h"
#include "pytext.h"

static const char paste_key[] = "##";

void header_files_open(struct work work, struct header_files *files)
{
    *files = (struct header_files){work, json_new(work.arena, JSON_OBJECT), json_new(work.arena, JSON_OBJECT)};
}

bool header_file_text(struct header_files *files, struct text path, struct text *contents)
{
    const struct json_value *known = json_get(files->texts, path);
    if (known != NULL) {
        *contents = known->string;
        return true;
    }
    const char *name = arena_copy(files->work.arena, path.bytes, path.length);
    if (!file_read(files->work.arena, name, contents, files->work.failure)) {
        return false;
    }
    json_put(files->work.arena, files->texts, path, json_string(files->work.arena, *contents));
    return true;
}

static bool is_word_start(char byte)
{
    return byte == '_' || (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
}

static bool is_word_part(char byte)
{
    return is_word_start(byte) || (byte >= '0' && byte <= '9');
}

static void count_word(struct arena *arena, struct json_value *words, struct text word)
{
    struct json_value *count = json_get(words, word);
    if (count == NULL) {
        json_put(arena, words, word, json_integer(arena, 1));
        return;
    }
    count->integer++;
}

static struct json_value *index_words(struct arena *arena, struct text contents)
{
    struct json_value *words = json_new(arena, JSON_OBJECT);
    size_t place = 0;
    while (place < contents.length) {
        size_t start = place;
        bool word = is_word_start(contents.bytes[place]);
        while (place < contents.length && is_word_part(contents.bytes[place])) {
            place++;
        }
        if (word) {
            count_word(arena, words, text_slice(contents, start, place));
        }
        place += place == start ? 1 : 0;
    }
    if (text_contains(contents, paste_key)) {
        count_word(arena, words, text_of(paste_key));
    }
    return words;
}

bool header_file_words(struct header_files *files, struct text path, const struct json_value **words)
{
    const struct json_value *known = json_get(files->words, path);
    struct text contents;
    if (known != NULL) {
        *words = known;
        return true;
    }
    if (!header_file_text(files, path, &contents)) {
        return false;
    }
    struct json_value *made = index_words(files->work.arena, contents);
    json_put(files->work.arena, files->words, path, made);
    *words = made;
    return true;
}

size_t header_word_count(const struct json_value *words, struct text name)
{
    const struct json_value *count = json_get(words, name);
    return count == NULL ? 0 : (size_t)count->integer;
}
