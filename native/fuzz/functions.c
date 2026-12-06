#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

#include <stdlib.h>
#include <string.h>

static const char *const fuzzer_prefixes[] = {"_ZN6fuzzer", "_ZNK6fuzzer", "_ZZN6fuzzer", "_ZZNK6fuzzer"};
static const char *const runtime_prefixes[] = {
    "_ZN11__sanitizer", "_ZNK11__sanitizer", "_ZN6__asan", "_ZNK6__asan", "_ZN6__lsan", "_ZNK6__lsan", "_ZN7__ubsan",
    "_ZNK7__ubsan", "__interceptor_", "___interceptor_", "__asan_", "__lsan_", "__sanitizer_", "__ubsan_",
};
static const char program_entry[] = "main";

static bool prefixed(const char *name, const char *const *prefixes, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (strncmp(name, prefixes[i], strlen(prefixes[i])) == 0) {
            return true;
        }
    }
    return false;
}

static unsigned owner_of(const char *name)
{
    unsigned owners = prefixed(name, fuzzer_prefixes, sizeof fuzzer_prefixes / sizeof fuzzer_prefixes[0]) ? fuzz_owner_fuzzer : 0;
    owners |= prefixed(name, runtime_prefixes, sizeof runtime_prefixes / sizeof runtime_prefixes[0]) ? fuzz_owner_runtime : 0;
    return owners | (strcmp(name, program_entry) == 0 ? fuzz_owner_main : 0);
}

static void owners_joined(struct fuzz_code *code)
{
    size_t start = 0;
    for (size_t i = 1; i <= code->function_count; i++) {
        if (i < code->function_count && code->functions[i].address == code->functions[start].address) {
            continue;
        }
        unsigned owners = 0;
        for (size_t j = start; j < i; j++) {
            owners |= code->functions[j].owners;
        }
        for (size_t j = start; j < i; j++) {
            code->functions[j].owners = owners;
        }
        start = i;
    }
}

static int by_address(const void *left, const void *right)
{
    const struct fuzz_function *first = left;
    const struct fuzz_function *second = right;
    return (first->address > second->address) - (first->address < second->address);
}

static const char *symbol_name(const struct fuzz_elf *elf, const Elf64_Shdr *names, size_t name)
{
    size_t offset = (size_t)names->sh_offset + name;
    if (name >= names->sh_size || offset >= elf->file.length) {
        return NULL;
    }
    size_t room = (size_t)names->sh_size - name;
    room = room < elf->file.length - offset ? room : elf->file.length - offset;
    return memchr(elf->file.bytes + offset, '\0', room) != NULL ? elf->file.bytes + offset : NULL;
}

static bool function_taken(const struct fuzz_elf *elf, const Elf64_Shdr *names, const Elf64_Sym *symbol, struct fuzz_function *function)
{
    if (ELF64_ST_TYPE(symbol->st_info) != STT_FUNC || symbol->st_size == 0 || symbol->st_shndx == SHN_UNDEF) {
        return false;
    }
    function->name = symbol_name(elf, names, symbol->st_name);
    function->address = (unsigned long)symbol->st_value;
    function->size = (unsigned long)symbol->st_size;
    function->owners = function->name != NULL ? owner_of(function->name) : 0;
    return function->name != NULL;
}

struct table_fill {
    struct fuzz_code *code;
    const char *group;
};

static bool c_group(const char *group)
{
    size_t length = group != NULL ? strlen(group) : 0;
    return length >= 2 && strcmp(group + length - 2, ".c") == 0;
}

static void symbol_taken(const struct fuzz_elf *elf, const Elf64_Shdr *names, const Elf64_Sym *symbol, struct table_fill *fill)
{
    if (ELF64_ST_TYPE(symbol->st_info) == STT_FILE) {
        fill->group = symbol_name(elf, names, symbol->st_name);
        return;
    }
    struct fuzz_function *slot = &fill->code->functions[fill->code->function_count];
    if (!function_taken(elf, names, symbol, slot)) {
        return;
    }
    bool local = ELF64_ST_BIND(symbol->st_info) == STB_LOCAL;
    slot->owners = local && c_group(fill->group) ? 0 : slot->owners;
    fill->code->function_count++;
}

static bool table_read(struct arena *arena, const struct fuzz_elf *elf, const Elf64_Shdr *table, struct fuzz_code *code)
{
    Elf64_Shdr names;
    size_t total = (size_t)(table->sh_size / sizeof(Elf64_Sym));
    if (table->sh_entsize != sizeof(Elf64_Sym) || !fuzz_elf_section(elf, table->sh_link, &names)) {
        return false;
    }
    code->functions = arena_allocate(arena, (total + 1) * sizeof *code->functions);
    code->function_count = 0;
    struct table_fill fill = {code, NULL};
    for (size_t i = 0; i < total; i++) {
        Elf64_Sym symbol;
        if (!fuzz_elf_copy(elf, (size_t)table->sh_offset + i * sizeof symbol, sizeof symbol, &symbol)) {
            return false;
        }
        symbol_taken(elf, &names, &symbol, &fill);
    }
    qsort(code->functions, code->function_count, sizeof *code->functions, by_address);
    owners_joined(code);
    return code->function_count > 0;
}

bool fuzz_functions_read(struct arena *arena, const struct fuzz_elf *elf, struct fuzz_code *code)
{
    for (size_t i = 0; i < elf->header.e_shnum; i++) {
        Elf64_Shdr section;
        if (fuzz_elf_section(elf, i, &section) && section.sh_type == SHT_SYMTAB) {
            return table_read(arena, elf, &section, code);
        }
    }
    return false;
}

const struct fuzz_function *fuzz_function_at(const struct fuzz_code *code, unsigned long address)
{
    size_t low = 0;
    size_t high = code->function_count;
    while (high - low > 1) {
        size_t middle = low + (high - low) / 2;
        low = code->functions[middle].address <= address ? middle : low;
        high = code->functions[middle].address <= address ? high : middle;
    }
    const struct fuzz_function *found = code->function_count > 0 ? &code->functions[low] : NULL;
    return found != NULL && address >= found->address && address - found->address < found->size ? found : NULL;
}

bool fuzz_elf_code(const struct fuzz_elf *elf, unsigned long address, size_t size, void *into)
{
    for (size_t i = 0; i < elf->header.e_phnum; i++) {
        Elf64_Phdr part;
        bool read = fuzz_elf_copy(elf, (size_t)elf->header.e_phoff + i * sizeof part, sizeof part, &part);
        bool code = read && part.p_type == PT_LOAD && (part.p_flags & PF_X) != 0;
        if (code && address >= part.p_vaddr && size <= part.p_filesz && address - part.p_vaddr <= part.p_filesz - size) {
            return fuzz_elf_copy(elf, (size_t)(part.p_offset + (address - part.p_vaddr)), size, into);
        }
    }
    return false;
}

unsigned long fuzz_elf_load_ceiling(const struct fuzz_elf *elf)
{
    unsigned long ceiling = 0;
    for (size_t i = 0; i < elf->header.e_phnum; i++) {
        Elf64_Phdr part;
        bool read = fuzz_elf_copy(elf, (size_t)elf->header.e_phoff + i * sizeof part, sizeof part, &part);
        if (read && part.p_type == PT_LOAD && part.p_vaddr + part.p_memsz > ceiling) {
            ceiling = (unsigned long)(part.p_vaddr + part.p_memsz);
        }
    }
    return ceiling;
}
