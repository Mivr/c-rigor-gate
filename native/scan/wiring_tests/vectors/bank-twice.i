# 1 "bank.c"
static const ev_entry ledger_charge_entry = {"ledger.charge", EV_EXTERNAL, EV_CONSUMED, 8, ((void*)0), 0, EV_TAIL_NONE, 0, 0, ((void*)0), 0};
static const ev_entry ledger_charged_entry = {"ledger.charged", EV_EXTERNAL, EV_CONSUMED, 8, ((void*)0), 0, EV_TAIL_NONE, 0, 0, ((void*)0), 0};
static const ev_entry *const ledger_entries[] = {&ledger_charge_entry, &ledger_charged_entry};
static const ev_catalog bank_ledger_catalog = {"bank.ledger", 1, ledger_entries, sizeof ledger_entries / sizeof ledger_entries[0], ((void*)0), 0};
static const ev_module till_module = {"ledger.ledger", ((void*)0), 0, ((void*)0), 0, ((void*)0), 0, ((void*)0), 0, 0, 0};
static const ev_instance ledger_instances[] = {{&till_module, ((void*)0), ((void*)0), 0, ((void*)0), 0}};
static const ev_subsystem bank_subsystems[] = {{"ledger", &bank_ledger_catalog, ledger_instances, 1}};
const ev_system bank_system = {"bank", bank_subsystems, 1, ((void*)0), ((void*)0), 0, ((void*)0), 0, ((void*)0), 0, 4096, 4096, 16};
