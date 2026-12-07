# 1 "shop.c"
typedef struct {
    uint32_t item;
    uint32_t reserved;
} till_scan;
typedef struct {
    uint32_t item;
    int32_t cents;
} till_priced;
typedef struct {
    uint32_t count;
} audit_view;
static const ev_field till_scan_fields[] = {
    {.name = "item", .scalar = EV_U32, .offset = __builtin_offsetof(till_scan, item), .count = 1},
    {.name = "reserved", .scalar = EV_U32, .role = EV_RESERVED, .offset = __builtin_offsetof(till_scan, reserved), .count = 1},
};
static const ev_field till_priced_fields[] = {
    {.name = "item", .scalar = EV_U32, .offset = __builtin_offsetof(till_priced, item), .count = 1},
    {.name = "cents", .scalar = EV_I32, .offset = __builtin_offsetof(till_priced, cents), .count = 1},
};
static const ev_entry till_scan_entry = {
    .name = "till.scan", .border = EV_EXTERNAL, .use = EV_CONSUMED, .fixed_bytes = sizeof(till_scan), .fields = till_scan_fields,
    .field_count = sizeof till_scan_fields / sizeof till_scan_fields[0]};
static const ev_entry till_priced_entry = {
    .name = "till.priced", .border = EV_INTERNAL, .use = EV_CONSUMED, .fixed_bytes = sizeof(till_priced), .fields = till_priced_fields,
    .field_count = sizeof till_priced_fields / sizeof till_priced_fields[0]};
static const ev_entry *const till_entries[] = {&till_scan_entry, &till_priced_entry};
static const ev_catalog shop_till_catalog = {
    .name = "shop.till", .scope = 1, .entries = till_entries, .entry_count = sizeof till_entries / sizeof till_entries[0]};
static const ev_entry shop_charge_entry = {
    .name = "ledger.charge", .border = EV_EXTERNAL, .use = EV_CONSUMED, .fixed_bytes = sizeof(till_priced), .fields = till_priced_fields,
    .field_count = sizeof till_priced_fields / sizeof till_priced_fields[0]};
static const ev_entry shop_charged_entry = {
    .name = "ledger.charged", .border = EV_EXTERNAL, .use = EV_CONSUMED, .fixed_bytes = sizeof(till_priced), .fields = till_priced_fields,
    .field_count = sizeof till_priced_fields / sizeof till_priced_fields[0]};
static const ev_entry *const shop_foreign_entries[] = {&shop_charge_entry, &shop_charged_entry};
static const ev_catalog shop_foreign_catalog = {
    .name = "shop.foreign", .scope = EV_SCOPE_FOREIGN, .entries = shop_foreign_entries,
    .entry_count = sizeof shop_foreign_entries / sizeof shop_foreign_entries[0]};
extern const ev_application shop_application;
typedef struct {
    const ev_application *application;
    uint32_t runs;
} shop_runner;
struct shop_start {
    const ev_application *const first;
};
static uint32_t shop_runs(const ev_application *application, const ev_application *const other)
{
    return application == other ? 1u : 0u;
}
static void till_handle(const void *view, const void *payload, void *out)
{
    (void)view;
    (void)payload;
    (void)out;
}
static void audit_fold(void *state, const void *payload)
{
    (void)state;
    (void)payload;
}
static const ev_emit till_scan_emits[] = {
    {.kind = TILL_PRICED, .most = 2, .entry = &till_priced_entry},
};
static const ev_emit till_priced_emits[] = {
    {SHOP_FOREIGN_CHARGE, 1, &shop_charge_entry},
};
static const ev_handler till_handlers[] = {
    {.kind = TILL_SCAN, .least = sizeof(till_scan), .entry = &till_scan_entry, .handle = till_handle, .emits = till_scan_emits,
     .emit_count = sizeof till_scan_emits / sizeof till_scan_emits[0]},
    {.kind = TILL_PRICED, .least = sizeof(till_priced), .entry = &till_priced_entry, .handle = till_handle, .emits = till_priced_emits,
     .emit_count = 1},
    {.kind = SHOP_FOREIGN_CHARGED, .least = sizeof(till_priced), .entry = &shop_charged_entry, .handle = till_handle},
};
static const ev_read till_reads[] = {{.selector = "audit.count", .bytes = sizeof(audit_view)}};
const ev_module till_module = {
    .name = "till.till",
    .handlers = till_handlers,
    .handler_count = sizeof till_handlers / sizeof till_handlers[0],
    .reads = till_reads,
    .read_count = sizeof till_reads / sizeof till_reads[0],
    .scratch_bytes = 64,
};
static const ev_fold audit_folds[] = {{AUDIT_SLOT_PRICED, sizeof(till_priced), ((void*)0), audit_fold}};
static const ev_selector audit_selectors[] = {
    {.name = "audit.count", .offset = 0, .bytes = sizeof(audit_view), .folds = audit_folds, .fold_count = sizeof audit_folds / sizeof audit_folds[0]},
};
static const ev_entry *const audit_slots[] = {&till_priced_entry, ((void*)0)};
const ev_module audit_module = {
    "audit.audit", ((void*)0), 0, ((void*)0), 0, audit_selectors, 1, audit_slots, sizeof audit_slots / sizeof audit_slots[0],
    sizeof(audit_view), 0,
};
static audit_view audit_state;
static const ev_instance till_instances[] = {
    {.module = &till_module},
    {.module = &audit_module, .state = &audit_state, .state_bytes = sizeof audit_state},
};
static const ev_subsystem shop_subsystems[] = {
    {.name = "till", .catalog = &shop_till_catalog, .instances = till_instances, .instance_count = sizeof till_instances / sizeof till_instances[0]},
};
static const ev_kind_ref shop_inputs[] = {{TILL_SCAN, &till_scan_entry}};
const ev_system shop_system = {
    .name = "shop",
    .subsystems = shop_subsystems,
    .subsystem_count = sizeof shop_subsystems / sizeof shop_subsystems[0],
    .foreign = &shop_foreign_catalog,
    .inputs = shop_inputs,
    .input_count = sizeof shop_inputs / sizeof shop_inputs[0],
    .step_bytes = 3 * 128,
    .inbox_bytes = 4096,
    .inbox_inputs = 16,
};
static const ev_system *const shop_systems[] = {&shop_system, &bank_system};
static const ev_route shop_routes[] = {
    {.from = 0, .from_kind = SHOP_FOREIGN_CHARGE, .into = 1, .into_kind = LEDGER_CHARGE, .entry = &shop_charge_entry},
    {.from = 1, .from_kind = LEDGER_CHARGED, .into = 0, .into_kind = SHOP_FOREIGN_CHARGED, .entry = &shop_charged_entry},
};
const ev_application shop_application = {
    .name = "shop",
    .systems = shop_systems,
    .system_count = sizeof shop_systems / sizeof shop_systems[0],
    .routes = shop_routes,
    .route_count = sizeof shop_routes / sizeof shop_routes[0],
};
