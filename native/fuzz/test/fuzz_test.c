#define _POSIX_C_SOURCE 200809L

#include "supervise.h"

#include "arena.h"
#include "buffer.h"
#include "file_io.h"

#include <elf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

char *mkdtemp(char *pattern);

enum { path_bytes = 512, long_input = 1000000, symbol_value = 0x1234, symbol_slots = 4, plain_size = 8 };

struct digest_case {
    const char *input;
    size_t repeat;
    const char *expected;
};

struct elf_plan {
    const char *name;
    size_t matching;
    unsigned long size;
    size_t entry_size;
    size_t cut;
    size_t overrun;
    bool broken_magic;
    bool found;
};

struct test_place {
    struct arena *arena;
    char directory[path_bytes];
    int failures;
};

static const char quick_brown[] = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
static const char symbol_names[] = "\0_ZN6fuzzerL1FE\0_ZN6fuzzerL1FEx\0";

static const struct digest_case digests[] = {
    {"", 0, "da39a3ee5e6b4b0d3255bfef95601890afd80709"},
    {"abc", 0, "a9993e364706816aba3e25717850c26c9cd0d89d"},
    {quick_brown, 0, "84983e441c3bd26ebaae4aa1f95129e5e54670f1"},
    {"a", 55, "c1c8bbdc22796e28c0e15163d20899b65621d65a"},
    {"a", 56, "c2db330f6083854c99d4b5bfb6e8f29f201be699"},
    {"a", 63, "03f09f5b158a7a8cdad920bddc29b81c18a551f5"},
    {"a", 64, "0098ba824b5c16427bd7a1122a5a442a25ec644d"},
    {"a", 65, "11655326c708d70319be2610e8a57d9a5b959d3b"},
    {"a", long_input, "34aa973cd4c4daa4f61eeb2bdbad27316534016f"},
};

static const struct elf_plan elf_plans[] = {
    {"one symbol of a pointer's size", 1, plain_size, sizeof(Elf64_Sym), 0, 0, false, true},
    {"no symbol", 0, plain_size, sizeof(Elf64_Sym), 0, 0, false, false},
    {"two symbols", 2, plain_size, sizeof(Elf64_Sym), 0, 0, false, false},
    {"a symbol of another size", 1, 4, sizeof(Elf64_Sym), 0, 0, false, false},
    {"a symbol table of another entry size", 1, plain_size, sizeof(Elf64_Sym) + 8, 0, 0, false, false},
    {"a file cut inside the symbol table", 1, plain_size, sizeof(Elf64_Sym), 40, 0, false, false},
    {"no ELF magic", 1, plain_size, sizeof(Elf64_Sym), 0, 0, true, false},
    {"a symbol table that runs past the end of the file", 1, plain_size, sizeof(Elf64_Sym), 0, 64, false, false},
};

static char description[path_bytes];

static void report(struct test_place *place, bool passed, const char *what)
{
    printf("%s - %s\n", passed ? "ok" : "not ok", what);
    place->failures += !passed;
}

static struct text repeated(struct arena *arena, const struct digest_case *digest)
{
    if (digest->repeat == 0) {
        return text_of(digest->input);
    }
    char *bytes = arena_allocate(arena, digest->repeat);
    memset(bytes, digest->input[0], digest->repeat);
    return (struct text){bytes, digest->repeat};
}

static void digests_hold(struct test_place *place)
{
    for (size_t i = 0; i < sizeof digests / sizeof digests[0]; i++) {
        char hex[fuzz_sha1_bytes];
        memset(hex, 0, sizeof hex);
        struct text input = repeated(place->arena, &digests[i]);
        fuzz_sha1_hex(input, hex);
        snprintf(description, sizeof description, "SHA-1 of %zu bytes is %s", input.length, digests[i].expected);
        report(place, strcmp(hex, digests[i].expected) == 0, description);
    }
}

static Elf64_Ehdr elf_header(const struct elf_plan *plan, size_t sections_at)
{
    Elf64_Ehdr header;
    memset(&header, 0, sizeof header);
    memcpy(header.e_ident, ELFMAG, SELFMAG);
    header.e_ident[EI_CLASS] = ELFCLASS64;
    header.e_ident[EI_DATA] = ELFDATA2LSB;
    header.e_ident[EI_MAG1] = plan->broken_magic ? 'X' : ELFMAG1;
    header.e_shoff = sections_at;
    header.e_shentsize = sizeof(Elf64_Shdr);
    header.e_shnum = 3;
    return header;
}

static Elf64_Shdr elf_section(unsigned type, size_t offset, size_t size, size_t entry_size)
{
    Elf64_Shdr section;
    memset(&section, 0, sizeof section);
    section.sh_type = type;
    section.sh_offset = offset;
    section.sh_size = size;
    section.sh_entsize = entry_size;
    section.sh_link = type == SHT_SYMTAB ? 2 : 0;
    return section;
}

static size_t elf_symbols(const struct elf_plan *plan, Elf64_Sym *symbols)
{
    memset(symbols, 0, symbol_slots * sizeof *symbols);
    size_t count = 1;
    for (size_t i = 0; i < plan->matching; i++) {
        symbols[count].st_name = 1;
        symbols[count].st_value = symbol_value;
        symbols[count++].st_size = plan->size;
    }
    symbols[count++].st_name = (uint32_t)strlen(symbol_names + 1) + 2;
    return count;
}

static struct text elf_image(struct arena *arena, const struct elf_plan *plan)
{
    Elf64_Sym symbols[symbol_slots];
    size_t table_size = elf_symbols(plan, symbols) * plan->entry_size;
    size_t names_at = sizeof(Elf64_Ehdr) + table_size;
    size_t sections_at = names_at + sizeof symbol_names;
    Elf64_Ehdr header = elf_header(plan, sections_at);
    size_t claimed = table_size + plan->overrun * plan->entry_size;
    Elf64_Shdr sections[3] = {elf_section(SHT_NULL, 0, 0, 0), elf_section(SHT_SYMTAB, sizeof header, claimed, plan->entry_size),
                              elf_section(SHT_STRTAB, names_at, sizeof symbol_names, 0)};
    char *image = arena_allocate(arena, sections_at + sizeof sections);
    memset(image, 0, sections_at + sizeof sections);
    memcpy(image, &header, sizeof header);
    for (size_t i = 0; i * plan->entry_size < table_size; i++) {
        memcpy(image + sizeof header + i * plan->entry_size, &symbols[i], sizeof symbols[i]);
    }
    memcpy(image + names_at, symbol_names, sizeof symbol_names);
    memcpy(image + sections_at, sections, sizeof sections);
    size_t length = plan->cut > 0 ? sizeof header + plan->cut : sections_at + sizeof sections;
    return (struct text){image, length};
}

static void elf_plans_hold(struct test_place *place)
{
    char *path = fuzz_path(place->arena, place->directory, "image.elf");
    for (size_t i = 0; i < sizeof elf_plans / sizeof elf_plans[0]; i++) {
        const struct elf_plan *plan = &elf_plans[i];
        unsigned long address = 0;
        bool written = fuzz_write(path, elf_image(place->arena, plan));
        bool found = written && fuzz_symbol_find(place->arena, path, &address);
        bool right = written && found == plan->found && (!found || address == symbol_value);
        snprintf(description, sizeof description, "the runner's symbol in an ELF file with %s is %s", plan->name, plan->found ? "found" : "refused");
        report(place, right, description);
    }
    unlink(path);
}

static const char stand_in_text[] =
    "#!/bin/sh\n"
    "while read -r kind module offset; do\n"
    "  case \"$offset\" in\n"
    "  0x10) printf 'inner\\n./src/a.c:12:31\\nouter\\n./src/a.c:40:0\\n\\n' ;;\n"
    "  0x20) printf 'main\\n%s/src/b.c:7:5\\n\\n' \"$(pwd -P)\" ;;\n"
    "  0x40) printf 'allocate\\nsrc/c.c:0:0\\n\\n' ;;\n"
    "  *) printf '??\\n??:0:0\\n\\n' ;;\n"
    "  esac\n"
    "done\n";

static const char raw_report[] = "==1==ERROR: AddressSanitizer: heap-buffer-overflow\n"
                                 "    #0 0x5555 (/bin/fz+0x10)\n"
                                 "    #1 0x5556 (/bin/fz+0x20)\n"
                                 "    #2 0x5557 (/bin/fz+0x30) (BuildId: ab)\n"
                                 "allocated by thread T0 here:\n"
                                 "    #0 0x6000 (/bin/fz+0x40)\n"
                                 "SUMMARY: AddressSanitizer: heap-buffer-overflow (/bin/fz+0x10) \n"
                                 "a line that is no frame\n";

static const char rendered_report[] = "==1==ERROR: AddressSanitizer: heap-buffer-overflow\n"
                                      "    #0 0x5555 in inner src/a.c:12:31\n"
                                      "    #1 0x5555 in outer src/a.c:40\n"
                                      "    #2 0x5556 in main src/b.c:7:5\n"
                                      "    #3 0x5557 (/bin/fz+0x30) (BuildId: ab)\n"
                                      "allocated by thread T0 here:\n"
                                      "    #0 0x6000 in allocate src/c.c\n"
                                      "SUMMARY: AddressSanitizer: heap-buffer-overflow src/a.c:12:31 in inner\n"
                                      "a line that is no frame\n";

static bool stand_in_written(const char *path)
{
    return fuzz_write(path, text_of(stand_in_text)) && chmod(path, 0700) == 0;
}

static void rendering_holds(struct test_place *place)
{
    struct fuzz_setup setup;
    memset(&setup, 0, sizeof setup);
    setup.arena = place->arena;
    setup.work = place->directory;
    setup.symbolizer = fuzz_path(place->arena, place->directory, "symbolizer");
    char *raw = fuzz_path(place->arena, place->directory, "raw.txt");
    char *out = fuzz_path(place->arena, place->directory, "report.txt");
    struct text rendered = {"", 0};
    bool made = stand_in_written(setup.symbolizer) && fuzz_write(raw, text_of(raw_report));
    bool done = made && fuzz_symbolize(&setup, raw, out) && file_try_read(place->arena, out, &rendered) == 0;
    bool same = done && rendered.length == strlen(rendered_report) && memcmp(rendered.bytes, rendered_report, rendered.length) == 0;
    if (done && !same) {
        printf("# rendered:\n%.*s", (int)rendered.length, rendered.bytes);
    }
    report(place, same, "a report is rendered in the sanitizer's format: inlined frames numbered on, line and column 0 left out");
    const char *names[] = {"symbolizer", "raw.txt", "report.txt", "queries.txt", "answers.txt"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        unlink(fuzz_path(place->arena, place->directory, names[i]));
    }
}

static bool place_open(struct test_place *place)
{
    const char *base = getenv("TMPDIR");
    snprintf(place->directory, sizeof place->directory, "%s/fuzz_test.XXXXXX", base != NULL && base[0] != '\0' ? base : "/tmp");
    return mkdtemp(place->directory) != NULL && chdir(place->directory) == 0;
}

int main(void)
{
    struct arena arena;
    arena_open(&arena);
    static struct test_place place;
    place.arena = &arena;
    if (!place_open(&place)) {
        fprintf(stderr, "fuzz_test: no temporary directory\n");
        return 2;
    }
    digests_hold(&place);
    elf_plans_hold(&place);
    rendering_holds(&place);
    rmdir(place.directory);
    printf("Result: %s\n", place.failures == 0 ? "PASS" : "FAIL");
    arena_close(&arena);
    return place.failures == 0 ? 0 : 1;
}
