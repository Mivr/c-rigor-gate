typedef struct {
    uint16_t count;
    uint16_t reserved;
    uint8_t text[];
} bytes_tail;

typedef struct {
    uint32_t count;
    uint32_t items[];
} wide_tail;

typedef struct {
    uint32_t left;
    uint32_t right;
} pair;

typedef struct {
    uint32_t count;
    uint32_t more[];
} tailed_record;

typedef struct {
    uint32_t count;
    tailed_record items[];
} tailed_listing;

typedef struct {
    uint32_t count;
    uint32_t reserved;
    pair first[2];
    pair items[];
} array_listing;

typedef struct {
    uint16_t counts[2];
    int16_t signed_count;
    uint8_t small_count;
    uint8_t reserved;
    uint8_t text[];
} counts;

typedef struct {
    uint32_t value;
} fixed;

static const struct catalog_entry catalog[] = {
    {.name = "t.kind_missing", .layout = "bytes_tail", .external = 0, .tail_max = 4, .tail_count = "count"},
    {.name = "t.kind_unknown", .layout = "bytes_tail", .external = 0, .tail_max = 4, .tail = "list", .tail_count = "count"},
    {.name = "t.text_wide", .layout = "wide_tail", .external = 0, .tail_max = 4, .tail = "text", .tail_count = "count"},
    {.name = "t.records_bytes", .layout = "bytes_tail", .external = 0, .tail_max = 4, .tail = "records", .tail_count = "count"},
    {.name = "t.record_not_records", .layout = "wide_tail", .external = 0, .tail_max = 4, .tail = "bytes", .tail_record = "pair", .tail_count = "count"},
    {.name = "t.record_not_used", .layout = "wide_tail", .external = 0, .tail_max = 4, .tail = "records", .tail_record = "pair", .tail_count = "count"},
    {.name = "t.record_with_tail", .layout = "tailed_listing", .external = 0, .tail_max = 4, .tail = "records", .tail_record = "tailed_record", .tail_count = "count"},
    {.name = "t.record_array", .layout = "array_listing", .external = 0, .tail_max = 4, .tail = "records", .tail_record = "pair", .tail_count = "count"},
    {.name = "t.count_missing", .layout = "bytes_tail", .external = 0, .tail_max = 4, .tail = "text"},
    {.name = "t.count_none", .layout = "bytes_tail", .external = 0, .tail_max = 4, .tail = "text", .tail_count = "length"},
    {.name = "t.count_array", .layout = "counts", .external = 0, .tail_max = 4, .tail = "text", .tail_count = "counts"},
    {.name = "t.count_signed", .layout = "counts", .external = 0, .tail_max = 4, .tail = "text", .tail_count = "signed_count"},
    {.name = "t.count_small", .layout = "counts", .external = 0, .tail_max = 300, .tail = "text", .tail_count = "small_count"},
    {.name = "t.keys_without_tail", .layout = "fixed", .external = 0, .tail = "text", .tail_record = "pair", .tail_count = "value"},
};
