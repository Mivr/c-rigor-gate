#include "catalog_package.h"

#include "buffer.h"
#include "catalog_run.h"
#include "json_write.h"
#include "packages.h"
#include "product_files.h"

static bool add_value(const struct grading *grading, struct buffer *out, const char *name, struct text value)
{
    buffer_add_string(out, "    ");
    buffer_add_string(out, name);
    buffer_add_string(out, " = ");
    bool written = json_write_canonical(out, json_string(grading->arena, value), grading->failure);
    buffer_add_string(out, ",\n");
    return written;
}

static bool add_unit(const struct grading *grading, struct buffer *out, const struct catalog_item *item)
{
    buffer_add_string(out, "\nc_catalog_unit(\n");
    bool written = add_value(grading, out, "name", item->name) && add_value(grading, out, "catalog", item->name) &&
                   add_value(grading, out, "source", item->source) && add_value(grading, out, "target", item->target);
    buffer_add_string(out, ")\n");
    return written;
}

bool catalog_package_write(const struct grading *grading)
{
    const struct package_files package = {grading, "tree", "gate-catalogs"};
    const char *listed = product_files_find(grading, "catalogs.toml");
    struct judge_context *context = arena_allocate(grading->arena, sizeof *context);
    struct catalog_list list;
    struct buffer out;
    if (listed == NULL) {
        return true;
    }
    *context = (struct judge_context){.arena = grading->arena, .failure = grading->failure};
    buffer_start(&out, grading->arena);
    buffer_add_string(&out, "load(\"@gate//rules:catalog_lock.bzl\", \"c_catalog_unit\")\n");
    bool written = catalog_list_read(context, listed, &list);
    for (size_t i = 0; written && i < list.count; i++) {
        written = add_unit(grading, &out, &list.items[i]);
    }
    return written && packages_require_free(&package) && packages_write_file(&package, "BUCK", buffer_text(&out));
}
