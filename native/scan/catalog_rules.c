#include "catalog.h"

struct role_tally {
    size_t parts;
    size_t counts;
};

static struct role_tally tally_roles(const struct catalog_entry *entry)
{
    struct role_tally tally = {0, 0};
    for (size_t i = 0; i < entry->fixed.count; i++) {
        tally.parts += entry->fixed.rows[i].role == ROLE_PART ? 1 : 0;
        tally.counts += entry->fixed.rows[i].role == ROLE_COUNT ? 1 : 0;
    }
    return tally;
}

static bool records_hold(const struct catalog_entry *entry, struct role_tally tally)
{
    bool records = tally.counts == 1 && tally.parts == 0 && entry->record_bytes > 0;
    return records && entry->tail_max % entry->record_bytes == 0;
}

static bool plain_holds(const struct catalog_entry *entry, struct role_tally tally)
{
    bool no_records = entry->record_bytes == 0 && entry->record.count == 0 && tally.counts == 0;
    if (entry->tail == TAIL_TEXT) {
        return no_records && entry->tail_max > 0 && tally.parts > 0;
    }
    return no_records && entry->tail_max == 0 && tally.parts == 0;
}

static bool tail_holds(const struct catalog_entry *entry)
{
    struct role_tally tally = tally_roles(entry);
    return entry->tail == TAIL_RECORDS ? records_hold(entry, tally) : plain_holds(entry, tally);
}

static void entry_rule(struct catalog_scan *scan, const char *rule, const char *detail)
{
    catalog_finding(scan, rule, text_of(""), text_of(detail));
}

static void check_bytes(struct catalog_scan *scan, const struct catalog_entry *entry)
{
    bool fixed_known = entry->fixed.count == 0 || entry->fixed.shape != NULL;
    unsigned long long fixed = entry->fixed.shape == NULL ? 0 : entry->fixed.shape->size;
    if (fixed_known && entry->fixed_bytes != fixed) {
        entry_rule(scan, "fixed-bytes", "fixed_bytes is not the size of the struct of the rows");
    }
    bool record_known = entry->tail == TAIL_RECORDS && entry->record.shape != NULL;
    if (record_known && entry->record_bytes != entry->record.shape->size) {
        entry_rule(scan, "record-bytes", "tail_record_bytes is not the size of the struct of the record rows");
    }
}

static void name_rules(struct catalog_scan *scan, const struct catalog_entry *entry)
{
    size_t words = 0;
    if (!catalog_name_form(entry->name, &words) || words < 2) {
        entry_rule(scan, "entry-name", "");
    }
    if (entry->border < 1 || entry->border > 2 || entry->use < 1 || entry->use > 2) {
        entry_rule(scan, "border", "");
    }
}

void catalog_entry_rules(struct catalog_scan *scan, struct catalog_entry *entry)
{
    name_rules(scan, entry);
    check_bytes(scan, entry);
    if (entry->fixed_bytes > CATALOG_FIXED_LIMIT) {
        entry_rule(scan, "fixed-too-large", "");
    }
    if (!tail_holds(entry) || (entry->tail != TAIL_NONE && entry->fixed_bytes % CATALOG_ALIGN != 0)) {
        entry_rule(scan, "tail", "");
    }
    if (CATALOG_HEADER_BYTES + entry->fixed_bytes + entry->tail_max > CATALOG_EVENT_LIMIT) {
        entry_rule(scan, "too-large", "");
    }
}
