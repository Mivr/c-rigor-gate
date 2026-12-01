/* The recordings of selftest/sim/data (sha256 below) as C data. Do not edit; selftest/files.sh compares the sha256. Records of kind "fr": `dir` 0 is a request, 1 a response. */
#ifndef SIM_INV_TESTS_FIXTURES_DATA_H
#define SIM_INV_TESTS_FIXTURES_DATA_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t t_ms;
    uint8_t dir;
    uint8_t len;
    uint8_t bytes[16];
} fx_rec_t;

typedef struct {
    const fx_rec_t *recs;
    size_t n;
} fx_trace_t;


/* real: real-board-2026-10-07.json (sha256 4eedbd6e93a72f8ae06e9c7efb8a2722c69fc7d7a3646ea342ec49a897e69651), 77 exchanges, 3 flights */
#define FX_REAL_NSEGS 3
extern const fx_trace_t FX_REAL_SEGS[FX_REAL_NSEGS];
extern const fx_trace_t FX_REAL_WHOLE;

/* sim: sim-docker-2026-10-07.json (sha256 35e0426186ff1448a980c7b1c6e1eb7fa8c475bdef56b1e0408e36edffaddb16), 87 exchanges, 3 flights */
#define FX_SIM_NSEGS 3
extern const fx_trace_t FX_SIM_SEGS[FX_SIM_NSEGS];
extern const fx_trace_t FX_SIM_WHOLE;

#endif
