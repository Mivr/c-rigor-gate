#include "structure_model.h"

#include "buffer.h"
#include "text_set.h"

static void site_fallbacks(struct structure_model *model, size_t node)
{
    const struct structure_function *origin = model->nodes[node].func;
    for (size_t i = 0; i < model->sites[node].count; i++) {
        const struct structure_site_entry *site = &model->sites[node].items[i];
        if (site->pointer && site->reason != NULL) {
            struct json_value *finding = structure_finding(model, "indirect-untyped-fallback", SEVERITY_INFO);
            structure_put(model, finding, "function", origin->name);
            structure_put(model, finding, "file", site->file);
            structure_put_value(model, finding, "line", site->line);
            structure_put(model, finding, "site", site->kind);
            structure_put(model, finding, "reason", *site->reason);
        }
    }
}

static void opaque_finding(struct structure_model *model, size_t node, const struct structure_vendor *vendor, struct text kind)
{
    const struct structure_function *origin = model->nodes[node].func;
    struct buffer reason;
    buffer_start(&reason, model->arena);
    buffer_add_string(&reason, "a function-pointer argument of a call into a vendored library that the scanner cannot name (library ");
    buffer_add_text(&reason, vendor->lib);
    buffer_add_byte(&reason, ')');
    struct json_value *finding = structure_finding(model, "indirect-untyped-fallback", SEVERITY_INFO);
    structure_put(model, finding, "function", origin->name);
    structure_put(model, finding, "file", origin->file);
    structure_put_value(model, finding, "line", vendor->line);
    structure_put(model, finding, "site", kind);
    structure_put(model, finding, "reason", buffer_text(&reason));
}

static void opaque_fallbacks(struct structure_model *model, size_t node)
{
    const struct structure_function *origin = model->nodes[node].func;
    for (size_t i = 0; i < origin->vendor_count; i++) {
        const struct structure_vendor *vendor = &origin->vendor[i];
        if (!vendor->opaque) {
            continue;
        }
        struct buffer kind;
        buffer_start(&kind, model->arena);
        buffer_add_string(&kind, "callback:");
        buffer_add_text(&kind, vendor->target);
        opaque_finding(model, node, vendor, buffer_text(&kind));
    }
}

void structure_fallback_findings(struct structure_model *model)
{
    for (size_t i = 0; i < model->node_count; i++) {
        if (model->sites[i].count > 0) {
            site_fallbacks(model, i);
            opaque_fallbacks(model, i);
        }
    }
}

static struct json_value *limits(struct arena *arena)
{
    static const char *const names[] = {"function_lines", "file_lines", "params", "nesting", "cyclomatic", "statements", "line_length"};
    static const long long values[] = {20, 500, 4, 3, 10, 20, 160};
    struct json_value *object = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < 7; i++) {
        json_put_literal(arena, object, names[i], json_integer(arena, values[i]));
    }
    return object;
}

static struct json_value *module_counts(struct structure_model *model)
{
    size_t *counts = arena_allocate(model->arena, (model->graded_count + 1) * sizeof *counts);
    for (size_t i = 0; i < model->graded_count; i++) {
        counts[i] = 0;
    }
    for (size_t i = 0; i < model->node_count; i++) {
        for (size_t j = 0; j < model->nodes[i].module_count; j++) {
            counts[model->nodes[i].modules[j]]++;
        }
    }
    struct json_value *modules = json_new(model->arena, JSON_OBJECT);
    for (size_t i = 0; i < model->graded_count; i++) {
        struct json_value *entry = json_new(model->arena, JSON_OBJECT);
        json_put_literal(model->arena, entry, "functions", json_integer(model->arena, (long long)counts[i]));
        json_put(model->arena, modules, model->graded[i]->label, entry);
    }
    return modules;
}

static struct json_value *converted(struct structure_model *model)
{
    const struct structure_typing *typing = &model->typing;
    struct text *texts = arena_allocate(model->arena, (typing->involved_count + 1) * sizeof *texts);
    for (size_t i = 0; i < typing->involved_count; i++) {
        struct buffer text;
        buffer_start(&text, model->arena);
        buffer_add_text(&text, typing->involved[i].type);
        buffer_add_string(&text, " (");
        buffer_add_text(&text, typing->involved[i].where);
        buffer_add_byte(&text, ')');
        texts[i] = buffer_text(&text);
    }
    text_sort(texts, typing->involved_count);
    struct json_value *list = json_new(model->arena, JSON_ARRAY);
    for (size_t i = 0; i < typing->involved_count; i++) {
        if (i == 0 || !text_equal(texts[i], texts[i - 1])) {
            json_append(model->arena, list, json_string(model->arena, texts[i]));
        }
    }
    return list;
}

static struct json_value *typing_metadata(struct structure_model *model)
{
    const struct structure_typing *typing = &model->typing;
    struct json_value *object = json_new(model->arena, JSON_OBJECT);
    json_put_literal(model->arena, object, "enabled", json_boolean(model->arena, typing->enabled));
    json_put_literal(model->arena, object, "untyped",
                     typing->has_reason ? json_string(model->arena, typing->reason) : json_new(model->arena, JSON_NULL));
    json_put_literal(model->arena, object, "converted", converted(model));
    return object;
}

static struct json_value *indirect_sites(struct structure_model *model)
{
    struct json_value *object = json_new(model->arena, JSON_OBJECT);
    for (size_t i = 0; i < model->node_count; i++) {
        if (model->sites[i].count > 0) {
            json_put(model->arena, object, model->nodes[i].handle, structure_site_texts(model, i));
        }
    }
    return object;
}

static struct json_value *address_taken(struct structure_model *model)
{
    struct json_value *list = json_new(model->arena, JSON_ARRAY);
    for (size_t i = 0; i < model->taken_count; i++) {
        struct buffer text;
        buffer_start(&text, model->arena);
        buffer_add_text(&text, model->graded[model->taken[i].module]->label);
        buffer_add_byte(&text, ' ');
        buffer_add_text(&text, model->nodes[model->taken[i].node].handle);
        json_append(model->arena, list, json_string(model->arena, buffer_text(&text)));
    }
    return list;
}

struct json_value *structure_metadata(struct structure_model *model)
{
    struct arena *arena = model->arena;
    struct json_value *metadata = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, metadata, "limits", limits(arena));
    json_put_literal(arena, metadata, "modules", module_counts(model));
    json_put_literal(arena, metadata, "functions", json_integer(arena, (long long)model->node_count));
    json_put_literal(arena, metadata, "typing", typing_metadata(model));
    json_put_literal(arena, metadata, "calls", json_integer(arena, (long long)structure_edge_count(model)));
    json_put_literal(arena, metadata, "indirect_sites", indirect_sites(model));
    json_put_literal(arena, metadata, "address_taken", address_taken(model));
    json_put_literal(arena, metadata, "library_callbacks", structure_library_callbacks(model));
    return metadata;
}
