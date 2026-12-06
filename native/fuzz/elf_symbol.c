#define _POSIX_C_SOURCE 200809L

#include "supervise.h"

#include "file_io.h"

#include <elf.h>
#include <string.h>

static const char runner_symbol[] = "_ZN6fuzzerL1FE";

struct elf_view {
    struct text file;
    Elf64_Ehdr header;
};

struct symbol_found {
    size_t count;
    unsigned long address;
    unsigned long size;
};

static bool view_at(struct text file, size_t offset, size_t size, void *into)
{
    if (offset > file.length || size > file.length - offset) {
        return false;
    }
    memcpy(into, file.bytes + offset, size);
    return true;
}

static bool section_at(const struct elf_view *view, size_t index, Elf64_Shdr *section)
{
    size_t offset = (size_t)view->header.e_shoff + index * sizeof *section;
    return index < view->header.e_shnum && view_at(view->file, offset, sizeof *section, section);
}

static bool name_matches(struct text file, const Elf64_Shdr *names, size_t name)
{
    size_t length = sizeof runner_symbol;
    size_t offset = (size_t)names->sh_offset + name;
    bool inside = name < names->sh_size && length <= names->sh_size - name && offset <= file.length && length <= file.length - offset;
    return inside && memcmp(file.bytes + offset, runner_symbol, length) == 0;
}

static bool scan_symbols(const struct elf_view *view, const Elf64_Shdr *table, struct symbol_found *found)
{
    Elf64_Shdr names;
    if (table->sh_entsize != sizeof(Elf64_Sym) || !section_at(view, table->sh_link, &names)) {
        return false;
    }
    size_t count = (size_t)(table->sh_size / sizeof(Elf64_Sym));
    for (size_t i = 0; i < count; i++) {
        Elf64_Sym symbol;
        if (!view_at(view->file, (size_t)table->sh_offset + i * sizeof symbol, sizeof symbol, &symbol)) {
            return false;
        }
        if (name_matches(view->file, &names, symbol.st_name)) {
            found->count++;
            found->address = (unsigned long)symbol.st_value;
            found->size = (unsigned long)symbol.st_size;
        }
    }
    return true;
}

static bool header_fits(const struct elf_view *view)
{
    const unsigned char *ident = view->header.e_ident;
    bool elf = memcmp(ident, ELFMAG, SELFMAG) == 0 && ident[EI_CLASS] == ELFCLASS64 && ident[EI_DATA] == ELFDATA2LSB;
    return elf && view->header.e_shentsize == sizeof(Elf64_Shdr);
}

bool fuzz_symbol_find(struct arena *arena, const char *binary, unsigned long *address)
{
    struct elf_view view;
    struct symbol_found found = {0, 0, 0};
    if (file_try_read(arena, binary, &view.file) != 0 || !view_at(view.file, 0, sizeof view.header, &view.header) || !header_fits(&view)) {
        return false;
    }
    for (size_t i = 0; i < view.header.e_shnum; i++) {
        Elf64_Shdr section;
        if (!section_at(&view, i, &section) || (section.sh_type == SHT_SYMTAB && !scan_symbols(&view, &section, &found))) {
            return false;
        }
    }
    *address = found.address;
    return found.count == 1 && found.size == sizeof(void *);
}
