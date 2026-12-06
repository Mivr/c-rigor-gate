#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

#include "arena.h"
#include "file_io.h"

#include <elf.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int elf_case_failures(struct arena *arena, const char *directory);

enum { symbol_value = 0x1234, symbol_slots = 4, plain_size = 8 };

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

static const char symbol_names[] = "\0LLVMFuzzerTestOneInput\0LLVMFuzzerTestOneInputx\0";
static const struct elf_plan elf_plans[] = {
    {"one function symbol", 1, plain_size, sizeof(Elf64_Sym), 0, 0, false, true},
    {"no symbol", 0, plain_size, sizeof(Elf64_Sym), 0, 0, false, false},
    {"two symbols", 2, plain_size, sizeof(Elf64_Sym), 0, 0, false, false},
    {"a function symbol of size 0", 1, 0, sizeof(Elf64_Sym), 0, 0, false, false},
    {"a symbol table of another entry size", 1, plain_size, sizeof(Elf64_Sym) + 8, 0, 0, false, false},
    {"a file cut inside the symbol table", 1, plain_size, sizeof(Elf64_Sym), 40, 0, false, false},
    {"no ELF magic", 1, plain_size, sizeof(Elf64_Sym), 0, 0, true, false},
    {"a symbol table that runs past the end of the file", 1, plain_size, sizeof(Elf64_Sym), 0, 64, false, false},
};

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
        symbols[count].st_info = ELF64_ST_INFO(STB_GLOBAL, STT_FUNC);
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

int elf_case_failures(struct arena *arena, const char *directory)
{
    int failures = 0;
    char *path = fuzz_path(arena, directory, "image.elf");
    for (size_t i = 0; i < sizeof elf_plans / sizeof elf_plans[0]; i++) {
        const struct elf_plan *plan = &elf_plans[i];
        struct fuzz_elf elf;
        struct fuzz_span span = {0, 0};
        bool written = fuzz_write(path, elf_image(arena, plan)) && fuzz_elf_open(arena, path, &elf);
        bool found = written && fuzz_elf_symbol(&elf, "LLVMFuzzerTestOneInput", &span);
        bool right = found == plan->found && (!found || span.address == symbol_value);
        printf("%s - the entry symbol in an ELF file with %s is %s\n", right ? "ok" : "not ok", plan->name, plan->found ? "found" : "refused");
        failures += !right;
    }
    unlink(path);
    return failures;
}
