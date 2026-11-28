/* Reference implementation of the commit path (block assembly + CRC + hint), writing to a RAM
   image. The firmware's staging-buffer version uses the same layout code. Used by the tests to
   inject power cuts at arbitrary byte offsets. */
#ifndef BB_WRITER_H
#define BB_WRITER_H
#include "bb_format.h"

typedef struct {
  uint8_t  *img;
  uint32_t  n_blocks, session, prev_crc, gen;
  uint64_t  seq;
  uint32_t  acc[BB_NSRC], drop[BB_NSRC], pend_n[BB_NSRC], pend_b[BB_NSRC];
  uint64_t  pend_first[BB_NSRC], pend_last[BB_NSRC];
  uint8_t   payload[BB_PAYLOAD_CAP];
  uint32_t  size, nrecs;
  uint64_t  fts, lts;
  int       have_ts, first_block;
  bb_fram_hint_t hint;           /* what the FRAM would hold after the last completed write */
  int       hint_valid;
  uint8_t   stage[BB_BLK_BYTES];
} bb_writer_t;

void bbw_init(bb_writer_t *w, uint8_t *img, uint32_t n_blocks, uint32_t session,
              uint64_t next_seq, uint32_t prev_crc);
int bbw_add(bb_writer_t *w, uint8_t src, uint8_t sub, uint64_t ts, const void *body, uint16_t len);
int bbw_note_drop(bb_writer_t *w, uint8_t src, uint64_t ts, uint32_t n, uint32_t nbytes);
/* torn_bytes == 0: complete write. Otherwise only that many bytes land (power cut) and the
   writer's state does not advance. */
void bbw_close(bb_writer_t *w, uint16_t flags, uint32_t torn_bytes);
#endif
