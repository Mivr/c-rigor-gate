#include "generator.h"

#include "latin1.h"

void generator_add(struct generator *generator, const struct function_scope *function, struct change change)
{
    struct span span = change.span;
    struct text bytes;
    struct text original = source_slice(&generator->source, span);
    if (!latin1_encode(generator->work, change.replacement, &bytes) || text_equal(original, bytes)) {
        return;
    }
    if (span.begin > span.end || span.end > generator->source.data.length) {
        return;
    }
    struct mutant *mutant = list_add(generator->work.arena, &generator->mutants, sizeof *mutant);
    *mutant = (struct mutant){.span = span, .replacement = change.replacement, .mutation = change.mutation, .function = function->name};
    mutant->original = latin1_decode(generator->work.arena, original);
    mutant->body_hash = function->body_hash;
    mutant->line = source_line_at(&generator->source, span.begin);
    mutant->order = generator->mutants.count;
}
