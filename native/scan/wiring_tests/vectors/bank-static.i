# 1 "bank.c"
typedef struct {
    uint32_t item;
    int32_t cents;
} ledger_charge;
static const ev_field ledger_charge_fields[] = {
    {"item", EV_U32, EV_PLAIN, __builtin_offsetof(ledger_charge, item), 1, 0, 0, 0},
    {"cents", EV_I32, EV_PLAIN, __builtin_offsetof(ledger_charge, cents), 1, 0, 0, 0},
};
static const ev_entry ledger_charge_entry = {
    "ledger.charge", EV_EXTERNAL, EV_CONSUMED, sizeof(ledger_charge), ledger_charge_fields,
    sizeof ledger_charge_fields / sizeof ledger_charge_fields[0], EV_TAIL_NONE, 0, 0, ((void*)0), 0};
static const ev_entry ledger_charged_entry = {
    "ledger.charged", EV_EXTERNAL, EV_CONSUMED, sizeof(ledger_charge), ledger_charge_fields,
    sizeof ledger_charge_fields / sizeof ledger_charge_fields[0], EV_TAIL_NONE, 0, 0, ((void*)0), 0};
static const ev_entry *const ledger_entries[] = {&ledger_charge_entry, &ledger_charged_entry};
static const ev_catalog bank_ledger_catalog = {"bank.ledger", 1, ledger_entries, sizeof ledger_entries / sizeof ledger_entries[0], ((void*)0), 0};
static void ledger_handle(const void *view, const void *payload, void *out)
{
    (void)view;
    (void)payload;
    (void)out;
}
static const ev_emit ledger_charge_emits[] = {{LEDGER_CHARGED, 1, &ledger_charged_entry}};
static const ev_handler ledger_handlers[] = {
    {LEDGER_CHARGE, sizeof(ledger_charge), &ledger_charge_entry, ledger_handle, ledger_charge_emits, 1},
};
const ev_module ledger_module = {"ledger.ledger", ledger_handlers, 1, ((void*)0), 0, ((void*)0), 0, ((void*)0), 0, 0, 0};
static const ev_instance ledger_instances[] = {{&ledger_module, ((void*)0), ((void*)0), 0, ((void*)0), 0}};
static const ev_subsystem bank_subsystems[] = {{"ledger", &bank_ledger_catalog, ledger_instances, 1}};
static const ev_system bank_system = {"bank", bank_subsystems, 1, ((void*)0), ((void*)0), 0, ((void*)0), 0, ((void*)0), 0, 4096, 4096, 16};
