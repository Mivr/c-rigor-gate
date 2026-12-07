#include <stdint.h>

extern const uint32_t linked_blob_len;

uint32_t hand_size(void);

uint32_t hand_size(void)
{
    return linked_blob_len;
}
