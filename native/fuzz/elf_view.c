#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

#include "file_io.h"

#include <string.h>

enum { page_bytes = 4096 };

static const char entry_symbol[] = "LLVMFuzzerTestOneInput";
static const char caller_symbol[] = "_ZN6fuzzer6Fuzzer15ExecuteCallbackEPKhm";
static const char finish_symbol[] = "_ZN6fuzzer6Fuzzer18StaticExitCallbackEv";
static const char fuzzer_symbol[] = "_ZN6fuzzerL1FE";
static const char leak_check_symbol[] = "__lsan_do_recoverable_leak_check";

bool fuzz_elf_copy(const struct fuzz_elf *elf, size_t offset, size_t size, void *into)
{
    if (offset > elf->file.length || size > elf->file.length - offset) {
        return false;
    }
    memcpy(into, elf->file.bytes + offset, size);
    return true;
}

bool fuzz_elf_open(struct arena *arena, const char *path, struct fuzz_elf *elf)
{
    if (file_try_read(arena, path, &elf->file) != 0 || !fuzz_elf_copy(elf, 0, sizeof elf->header, &elf->header)) {
        return false;
    }
    const unsigned char *ident = elf->header.e_ident;
    bool native = memcmp(ident, ELFMAG, SELFMAG) == 0 && ident[EI_CLASS] == ELFCLASS64 && ident[EI_DATA] == ELFDATA2LSB;
    return native && elf->header.e_shentsize == sizeof(Elf64_Shdr);
}

bool fuzz_elf_section(const struct fuzz_elf *elf, size_t index, Elf64_Shdr *section)
{
    size_t offset = (size_t)elf->header.e_shoff + index * sizeof *section;
    return index < elf->header.e_shnum && fuzz_elf_copy(elf, offset, sizeof *section, section);
}

static bool name_is(const struct fuzz_elf *elf, const Elf64_Shdr *names, size_t name, const char *wanted)
{
    size_t length = strlen(wanted) + 1;
    size_t offset = (size_t)names->sh_offset + name;
    bool inside = name < names->sh_size && length <= names->sh_size - name && offset <= elf->file.length &&
                  length <= elf->file.length - offset;
    return inside && memcmp(elf->file.bytes + offset, wanted, length) == 0;
}

bool fuzz_elf_named(const struct fuzz_elf *elf, const char *name, Elf64_Shdr *section)
{
    Elf64_Shdr names;
    if (!fuzz_elf_section(elf, elf->header.e_shstrndx, &names)) {
        return false;
    }
    size_t found = 0;
    for (size_t i = 0; i < elf->header.e_shnum; i++) {
        Elf64_Shdr candidate;
        if (fuzz_elf_section(elf, i, &candidate) && name_is(elf, &names, candidate.sh_name, name)) {
            *section = candidate;
            found++;
        }
    }
    return found == 1;
}

struct symbol_wanted {
    const char *name;
    unsigned type;
};

static bool symbols_scan(const struct fuzz_elf *elf, const Elf64_Shdr *table, struct symbol_wanted wanted, struct fuzz_span *span)
{
    Elf64_Shdr names;
    if (table->sh_entsize != sizeof(Elf64_Sym) || !fuzz_elf_section(elf, table->sh_link, &names)) {
        return false;
    }
    size_t found = 0;
    for (size_t i = 0; i < (size_t)(table->sh_size / sizeof(Elf64_Sym)); i++) {
        Elf64_Sym symbol;
        if (!fuzz_elf_copy(elf, (size_t)table->sh_offset + i * sizeof symbol, sizeof symbol, &symbol)) {
            return false;
        }
        if (ELF64_ST_TYPE(symbol.st_info) == wanted.type && name_is(elf, &names, symbol.st_name, wanted.name)) {
            *span = (struct fuzz_span){(unsigned long)symbol.st_value, (unsigned long)symbol.st_size};
            found++;
        }
    }
    return found == 1 && span->size > 0;
}

bool fuzz_elf_object(const struct fuzz_elf *elf, const char *name, unsigned type, struct fuzz_span *span)
{
    size_t tables = 0;
    bool found = false;
    for (size_t i = 0; i < elf->header.e_shnum; i++) {
        Elf64_Shdr section;
        if (fuzz_elf_section(elf, i, &section) && section.sh_type == SHT_SYMTAB) {
            tables++;
            found = symbols_scan(elf, &section, (struct symbol_wanted){name, type}, span);
        }
    }
    return tables == 1 && found;
}

bool fuzz_elf_symbol(const struct fuzz_elf *elf, const char *name, struct fuzz_span *span)
{
    return fuzz_elf_object(elf, name, STT_FUNC, span);
}

unsigned long fuzz_elf_load_floor(const struct fuzz_elf *elf)
{
    unsigned long floor = ~0UL;
    for (size_t i = 0; i < elf->header.e_phnum; i++) {
        Elf64_Phdr segment;
        bool read = fuzz_elf_copy(elf, (size_t)elf->header.e_phoff + i * sizeof segment, sizeof segment, &segment);
        if (read && segment.p_type == PT_LOAD && segment.p_vaddr < floor) {
            floor = (unsigned long)segment.p_vaddr;
        }
    }
    return floor == ~0UL ? 0 : floor & ~(unsigned long)(page_bytes - 1);
}

bool fuzz_code_find(struct arena *arena, const char *binary, struct fuzz_code *code)
{
    struct fuzz_elf elf;
    if (!fuzz_elf_open(arena, binary, &elf)) {
        return false;
    }
    code->floor = fuzz_elf_load_floor(&elf);
    code->ceiling = fuzz_elf_load_ceiling(&elf);
    code->elf = elf;
    fuzz_controls_find(&elf, code);
    bool found = fuzz_functions_read(arena, &elf, code) && fuzz_elf_symbol(&elf, entry_symbol, &code->entry);
    found = found && fuzz_elf_symbol(&elf, caller_symbol, &code->caller) && fuzz_lsan_find(&elf, code);
    found = found && fuzz_elf_object(&elf, fuzzer_symbol, STT_OBJECT, &code->fuzzer);
    return found && fuzz_elf_symbol(&elf, finish_symbol, &code->finish) && fuzz_elf_symbol(&elf, leak_check_symbol, &code->leak_check);
}
