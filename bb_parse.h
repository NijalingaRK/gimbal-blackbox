/* Offline log reader: validates every block, orders by sequence number, and reports gaps, losses,
   drops, resets and the time mapping. Pure C, no dependencies beyond libc. */
#ifndef BB_PARSE_H
#define BB_PARSE_H
#include <stdio.h>
#include "bb_format.h"

#define BB_MAX_LIST 256

typedef struct { uint32_t session; uint64_t local; double utc_us; int32_t ppb; uint32_t holdover; uint8_t state; } bb_sync_pt_t;

typedef struct {
  uint32_t blocks, sessions, unclean_ends;
  uint32_t n_corrupt;  struct { uint32_t blk; blk_state_t st; } corrupt[BB_MAX_LIST];
  uint32_t n_gaps;     struct { uint32_t first, last; } gaps[BB_MAX_LIST];
  uint32_t records[BB_NSRC];   /* parsed */
  uint32_t missing[BB_NSRC];   /* accepted by firmware but not in any readable block */
  uint32_t drops[BB_NSRC];     /* sum of DROP_EVENT records */
  uint32_t chain_breaks, drop_mismatch, framing_errors;
  uint32_t eth_seq_missing, eth_seq_jumps;   /* camera's own sequence numbers, independent check */
  bb_sync_pt_t *sync; uint32_t n_sync, cap_sync;
} bb_report_t;

enum { BB_SYNC_LOCKED, BB_SYNC_DEGRADED, BB_SYNC_EXTRAP, BB_SYNC_NONE };

int  bb_analyze(const uint8_t *img, uint32_t n_blocks, bb_report_t *r);
void bb_report_free(bb_report_t *r);
void bb_report_print(const bb_report_t *r, FILE *f);
void bb_report_add_sync(bb_report_t *r, const bb_sync_pt_t *p);
void bb_count_records(const uint8_t *blk, uint32_t cnt[BB_NSRC]);
/* Local microseconds (per session) -> UTC microseconds, with an uncertainty in microseconds. */
int  bb_sync_to_utc(const bb_report_t *r, uint32_t session, uint64_t local_us, double *utc_us, double *unc_us);
#endif
