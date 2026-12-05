# 1 "people.h"
# 1 "<built-in>" 1
# 30 "people.h" 2
#pragma once
struct catalog_range { const char *field; long long low; long long high; };
struct catalog_entry { const char *name; const char *layout; int external; uint32_t tail_max; struct catalog_range ranges[4]; };
struct people_removed
{
        uint64_t   when ;   /* the time */
        uint32_t   person ,
                   reserved;
} ;
typedef struct { uint32_t person; uint16_t name_length; uint8_t kind , reserved ; // two bytes
    uint8_t name [ ] ; } people_added ;
static const struct catalog_entry people_catalog [ ] =
{
    { .tail_count = "name_length" , .tail_max = (200) , .tail = "text" , .ranges = { { "kind" , 0x1 , 4u } , } , .external = 1 , .layout = "people_added" , .name = "people.added" } ,
    { .external = 0 , .name = "people.removed" , .layout = "people_removed" }
} ;
