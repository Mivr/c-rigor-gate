#define _POSIX_C_SOURCE 200809L

#include "growth.h"

#include <stdlib.h>
#include <string.h>

enum { entry_bytes = 16, range_capacity = 16 };

static const unsigned long page_bytes = 4096;

struct code_ranges {
    unsigned long first[range_capacity];
    unsigned long end[range_capacity];
    size_t count;
};

static void code_ranges_read(const struct fuzz_elf *elf, struct code_ranges *ranges)
{
    ranges->count = 0;
    for (size_t i = 0; i < elf->header.e_shnum && ranges->count < range_capacity; i++) {
        Elf64_Shdr section;
        if (fuzz_elf_section(elf, i, &section) && section.sh_type == SHT_PROGBITS && (section.sh_flags & SHF_EXECINSTR) != 0) {
            ranges->first[ranges->count] = (unsigned long)section.sh_addr;
            ranges->end[ranges->count++] = (unsigned long)(section.sh_addr + section.sh_size);
        }
    }
}

static bool in_code(const struct code_ranges *ranges, unsigned long address)
{
    for (size_t i = 0; i < ranges->count; i++) {
        if (address >= ranges->first[i] && address < ranges->end[i]) {
            return true;
        }
    }
    return false;
}

static void relocated(const struct fuzz_elf *elf, const Elf64_Shdr *table, const Elf64_Shdr *relocations, unsigned long *values)
{
    size_t count = relocations->sh_entsize == sizeof(Elf64_Rela) ? (size_t)(relocations->sh_size / sizeof(Elf64_Rela)) : 0;
    for (size_t i = 0; i < count; i++) {
        Elf64_Rela entry;
        if (!fuzz_elf_copy(elf, (size_t)relocations->sh_offset + i * sizeof entry, sizeof entry, &entry)) {
            return;
        }
        unsigned long place = (unsigned long)entry.r_offset - (unsigned long)table->sh_addr;
        bool ours = ELF64_R_TYPE(entry.r_info) == R_X86_64_RELATIVE && entry.r_offset >= table->sh_addr && place < table->sh_size;
        if (ours && place % entry_bytes == 0) {
            values[place / entry_bytes] = (unsigned long)entry.r_addend;
        }
    }
}

static bool table_values(const struct fuzz_elf *elf, const Elf64_Shdr *table, unsigned long *values, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (!fuzz_elf_copy(elf, (size_t)table->sh_offset + i * entry_bytes, sizeof values[i], &values[i])) {
            return false;
        }
    }
    for (size_t i = 0; i < elf->header.e_shnum; i++) {
        Elf64_Shdr section;
        if (fuzz_elf_section(elf, i, &section) && section.sh_type == SHT_RELA) {
            relocated(elf, table, &section, values);
        }
    }
    return true;
}

static unsigned long load_floor(const struct fuzz_elf *elf)
{
    unsigned long floor = ~0UL;
    for (size_t i = 0; i < elf->header.e_phnum; i++) {
        Elf64_Phdr segment;
        bool read = fuzz_elf_copy(elf, (size_t)elf->header.e_phoff + i * sizeof segment, sizeof segment, &segment);
        if (read && segment.p_type == PT_LOAD && segment.p_vaddr < floor) {
            floor = (unsigned long)segment.p_vaddr;
        }
    }
    return floor == ~0UL ? 0 : floor & ~(page_bytes - 1);
}

static int address_order(const void *left, const void *right)
{
    unsigned long first = *(const unsigned long *)left;
    unsigned long second = *(const unsigned long *)right;
    return first < second ? -1 : first > second;
}

static void kept_in_code(const struct code_ranges *ranges, struct fuzz_blocks *blocks)
{
    size_t kept = 0;
    for (size_t i = 0; i < blocks->count; i++) {
        if (in_code(ranges, blocks->addresses[i])) {
            blocks->addresses[kept++] = blocks->addresses[i];
        }
    }
    qsort(blocks->addresses, kept, sizeof *blocks->addresses, address_order);
    size_t unique = 0;
    for (size_t i = 0; i < kept; i++) {
        if (unique == 0 || blocks->addresses[unique - 1] != blocks->addresses[i]) {
            blocks->addresses[unique++] = blocks->addresses[i];
        }
    }
    blocks->count = unique;
}

struct table_view {
    struct fuzz_elf elf;
    Elf64_Shdr table;
    struct code_ranges ranges;
};

bool fuzz_blocks_read(struct arena *arena, const char *binary, struct fuzz_blocks *blocks)
{
    struct table_view *view = arena_allocate(arena, sizeof *view);
    struct fuzz_elf *elf = &view->elf;
    Elf64_Shdr *table = &view->table;
    if (!fuzz_elf_open(arena, binary, elf) || !fuzz_elf_named(elf, "__sancov_pcs", table) || table->sh_size % entry_bytes != 0) {
        return false;
    }
    blocks->count = (size_t)(table->sh_size / entry_bytes);
    blocks->addresses = arena_allocate(arena, (blocks->count + 1) * sizeof *blocks->addresses);
    if (!table_values(elf, table, blocks->addresses, blocks->count)) {
        return false;
    }
    blocks->load_floor = load_floor(elf);
    code_ranges_read(elf, &view->ranges);
    kept_in_code(&view->ranges, blocks);
    return blocks->count > 0;
}

size_t fuzz_blocks_index(const struct fuzz_blocks *blocks, unsigned long address)
{
    size_t low = 0;
    size_t high = blocks->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (blocks->addresses[middle] < address) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low < blocks->count && blocks->addresses[low] == address ? low : blocks->count;
}
