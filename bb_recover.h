/* Boot-time torn-write recovery. Portable: the same code runs on the RT1176 (read = eMMC driver)
   and on a PC (read = file/image). It never writes. */
#ifndef BB_RECOVER_H
#define BB_RECOVER_H
#include "bb_format.h"

typedef int (*bb_read_fn)(void *ctx, uint32_t blk, uint8_t *buf16k);   /* 0 = ok */

typedef struct { bb_read_fn read; void *ctx; uint32_t n_blocks; } bb_dev_t;

typedef enum { BB_TAIL_ERASED, BB_TAIL_BAD_MAGIC, BB_TAIL_BAD_CRC, BB_TAIL_STALE_SEQ } bb_tail_t;

typedef struct { uint32_t blk, crc, session; uint64_t seq; uint64_t last_ts_us; } bb_head_t;

typedef struct {
  int       empty;            /* no valid block anywhere: fresh media */
  int       hint_valid;       /* FRAM hint verified against the block it names */
  int       used_search;      /* binary search was needed */
  int       full_scan;        /* last resort: every header read */
  uint32_t  scanned;          /* blocks accepted by the forward scan */
  uint32_t  holes;            /* mid-log corrupt blocks stepped over */
  uint32_t  tail_blk;         /* slot where the next block goes (torn / stale / erased) */
  bb_tail_t tail_state;
  bb_head_t head;             /* last good committed block */
} bb_recovery_t;

/* scratch: one 16 KiB buffer owned by the caller. hint may be NULL.
   Returns 0 on success, -1 for invalid arguments, or -2 on a block-read error. */
int bb_recover(const bb_dev_t *dev, uint8_t *scratch, const bb_fram_hint_t *hint, bb_recovery_t *out);
int bb_hint_ok(const bb_fram_hint_t *h);
const char *bb_tail_name(bb_tail_t t);
#endif
