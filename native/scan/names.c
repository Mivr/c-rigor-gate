#include "names.h"

#include "pytext.h"

#include <string.h>

enum { FIRST_SLOT_COUNT = 1024 };

static const uint64_t hash_multiplier = 0x9E3779B97F4A7C15u;

static const char *const fixed_spellings[FIXED_NAME_COUNT] = {
    "",       "(",      ")",       "[",    "]",    "{",      "}",      "{}",   ";",  ",",   "=",     "*",       "&",
    "->",     ".",      "static",  "extern", "typedef", "enum", "void", "return", "sizeof", "else", "do", "asm", "__asm", "__asm__",
    "__extension__", "rigor_require", "[static", "&&",
};

struct word_class {
    unsigned classes;
    const char *words;
};

static const struct word_class word_classes[] = {
    {NAME_KEYWORD | NAME_RESERVED,
     "auto break case char const continue default do double else enum extern float for goto if inline int long register restrict "
     "return short signed sizeof static struct switch typedef union unsigned void volatile while"},
    {NAME_LABEL, "__attribute__ __attribute __asm__ __asm asm"},
    {NAME_ATTRIBUTE, "__attribute__ __attribute"},
    {NAME_WATCHED,
     "asm __asm __asm__ goto _Pragma __pragma alloca __alloca _alloca __arithmetic_fence __rdtsc __xray_customevent "
     "__xray_typedevent _mm_clflush _mm_getcsr _mm_lfence _mm_mfence _mm_pause _mm_prefetch _mm_setcsr _mm_sfence"},
    {NAME_EXTENSION, "register restrict __restrict __restrict__ _Noreturn typeof __typeof __typeof__ __auto_type"},
    {NAME_AGGREGATE, "struct union enum"},
    {NAME_NOT_DECLARATOR,
     "sizeof _Alignof _Alignas _Static_assert _Generic __alignof__ __attribute__ __attribute __asm__ __asm asm typeof "
     "__typeof __typeof__ __declspec"},
    {NAME_CALL_PREVIOUS, "; { } ) : else do"},
    {NAME_DECLARATOR_END, ", ; [ = : )"},
    {NAME_SIZEOF_LIKE, "sizeof _Alignof __alignof__ _Alignas typeof __typeof__ __typeof _Atomic"},
    {NAME_OPERATOR_PAIR, "-> == != <= >= && || ++ -- << >> += -= *= /= %= &= |= ^= <<= >>="},
    {NAME_TYPE_WORD,
     "char short int long signed unsigned float double void _Bool struct union enum const volatile static extern register auto "
     "typedef inline _Atomic"},
    {NAME_STATEMENT_HEAD | NAME_NOT_A_DECLARATION, "if while for switch"},
    {NAME_NOT_A_DECLARATION, "return goto case default break continue * ("},
    {NAME_BEFORE_VALUE, "( , ? : = return + - * / | ^ ! ~ < > == != <= >= && || << >> {"},
    {NAME_AFTER_VALUE, ") + - ? : ,"},
    {NAME_NOT_BEFORE_ARRAY, "* ! ~ < > == != <= >= && || = / {"},
    {NAME_NOT_IN_A_MACRO, "# ## { } ;"},
    {NAME_OPERAND_START, "( - ! ~"},
    {NAME_STATEMENT_WORD, "if else for while do switch case default goto return break continue defined"},
    {NAME_NOT_A_CALL,
     "_Alignas _Alignof _Atomic _Generic _Noreturn _Static_assert __attribute __attribute__ typeof __typeof__ __typeof"},
};

static const char *const watched_prefixes[] = {
    "__builtin_", "__sync_", "__atomic_", "__c11_atomic_", "__opencl_atomic_", "__hip_atomic_", "__scoped_atomic_",
};

static struct name *entry(const struct names *names, unsigned name)
{
    struct name *entries = names->entries.items;
    return &entries[name];
}

static uint64_t hash_of(const struct names *names, struct text spelling)
{
    uint64_t hash = names->seed ^ spelling.length;
    for (size_t i = 0; i < spelling.length; i++) {
        hash = (hash ^ (unsigned char)spelling.bytes[i]) * hash_multiplier;
        hash ^= hash >> 32;
    }
    return hash;
}

static void place_in_slots(struct names *names, unsigned name)
{
    size_t slot = entry(names, name)->hash & (names->slot_count - 1);
    while (names->slots[slot] != 0) {
        slot = (slot + 1) & (names->slot_count - 1);
    }
    names->slots[slot] = name + 1;
}

static void grow_slots(struct names *names)
{
    names->slot_count = names->slot_count == 0 ? FIRST_SLOT_COUNT : names->slot_count * 2;
    names->slots = arena_allocate(names->arena, names->slot_count * sizeof *names->slots);
    memset(names->slots, 0, names->slot_count * sizeof *names->slots);
    for (size_t i = 0; i < names->entries.count; i++) {
        place_in_slots(names, (unsigned)i);
    }
}

static bool is_identifier(struct text spelling)
{
    for (size_t i = 0; i < spelling.length; i++) {
        char lower = (char)(spelling.bytes[i] | 0x20);
        bool letter = (lower >= 'a' && lower <= 'z') || spelling.bytes[i] == '_';
        bool digit = spelling.bytes[i] >= '0' && spelling.bytes[i] <= '9';
        if (!letter && (!digit || i == 0)) {
            return false;
        }
    }
    return spelling.length > 0;
}

static bool is_reserved(struct text spelling)
{
    bool underscore = spelling.length >= 2 && spelling.bytes[0] == '_';
    return underscore && (spelling.bytes[1] == '_' || (spelling.bytes[1] >= 'A' && spelling.bytes[1] <= 'Z'));
}

static unsigned computed_classes(struct text spelling)
{
    if (!is_identifier(spelling)) {
        return 0;
    }
    unsigned classes = NAME_IDENTIFIER | (is_reserved(spelling) ? NAME_RESERVED : 0);
    for (size_t i = 0; i < sizeof watched_prefixes / sizeof watched_prefixes[0]; i++) {
        if (text_starts_with(spelling, text_of(watched_prefixes[i]))) {
            return classes | NAME_WATCHED;
        }
    }
    return classes;
}

static unsigned append(struct names *names, struct text spelling, uint64_t hash)
{
    if ((names->entries.count + 1) * 2 > names->slot_count) {
        grow_slots(names);
    }
    struct name *fresh = list_add(names->arena, &names->entries, sizeof *fresh);
    fresh->spelling.bytes = arena_copy(names->arena, spelling.bytes, spelling.length);
    fresh->spelling.length = spelling.length;
    fresh->hash = hash;
    fresh->classes = computed_classes(spelling);
    unsigned name = (unsigned)(names->entries.count - 1);
    place_in_slots(names, name);
    return name;
}

static bool find(const struct names *names, struct text spelling, uint64_t hash, unsigned *name)
{
    size_t slot = hash & (names->slot_count - 1);
    while (names->slot_count > 0 && names->slots[slot] != 0) {
        const struct name *known = entry(names, names->slots[slot] - 1);
        if (known->hash == hash && text_equal(known->spelling, spelling)) {
            *name = names->slots[slot] - 1;
            return true;
        }
        slot = (slot + 1) & (names->slot_count - 1);
    }
    return false;
}

unsigned names_add(struct names *names, struct text spelling)
{
    uint64_t hash = hash_of(names, spelling);
    unsigned name = NAME_NONE;
    return find(names, spelling, hash, &name) ? name : append(names, spelling, hash);
}

unsigned names_find(const struct names *names, struct text spelling)
{
    unsigned name = NAME_NONE;
    find(names, spelling, hash_of(names, spelling), &name);
    return name;
}

static void add_words(struct names *names, const struct word_class *words)
{
    struct list parts = pytext_split_on(names->arena, text_of(words->words), ' ');
    for (size_t i = 0; i < parts.count; i++) {
        unsigned name = names_add(names, list_text(&parts, i));
        entry(names, name)->classes |= words->classes;
    }
}

void names_open(struct names *names, struct arena *arena)
{
    memset(names, 0, sizeof *names);
    names->arena = arena;
    names->seed = (uint64_t)(uintptr_t)names * hash_multiplier;
    for (size_t i = 0; i < FIXED_NAME_COUNT; i++) {
        names_add(names, text_of(fixed_spellings[i]));
    }
    for (size_t i = 0; i < sizeof word_classes / sizeof word_classes[0]; i++) {
        add_words(names, &word_classes[i]);
    }
    entry(names, NAME_NONE)->classes = NAME_BEFORE_VALUE | NAME_AFTER_VALUE;
}

void names_copy(struct names *copy, const struct names *names, struct arena *arena)
{
    size_t entry_bytes = names->entries.count * sizeof(struct name);
    *copy = *names;
    copy->arena = arena;
    copy->entries.items = arena_allocate(arena, entry_bytes);
    copy->entries.capacity = copy->entries.count;
    copy->slots = arena_allocate(arena, names->slot_count * sizeof *copy->slots);
    memcpy(copy->entries.items, names->entries.items, entry_bytes);
    memcpy(copy->slots, names->slots, names->slot_count * sizeof *copy->slots);
}

unsigned names_add_joined(struct names *names, const char *prefix, struct text spelling)
{
    return names_add(names, text_concat(names->arena, text_of(prefix), spelling));
}

struct text names_spelling(const struct names *names, unsigned name)
{
    return entry(names, name)->spelling;
}

unsigned names_classes(const struct names *names, unsigned name)
{
    return entry(names, name)->classes;
}

bool names_is(const struct names *names, unsigned name, unsigned classes)
{
    return (entry(names, name)->classes & classes) != 0;
}

bool names_is_plain_identifier(const struct names *names, unsigned name)
{
    return (entry(names, name)->classes & (NAME_IDENTIFIER | NAME_KEYWORD)) == NAME_IDENTIFIER;
}

bool names_is_declarable(const struct names *names, unsigned name)
{
    return (entry(names, name)->classes & (NAME_IDENTIFIER | NAME_KEYWORD | NAME_LABEL)) == NAME_IDENTIFIER;
}
