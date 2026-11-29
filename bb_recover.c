#include "bb_recover.h"
#include <string.h>

typedef struct { blk_state_t st; bb_head_t h; int io_error; } rd_t;

static rd_t rd(const bb_dev_t *d, uint8_t *buf, uint32_t idx)
{
  rd_t r;
  memset(&r, 0, sizeof r);
  if (d->read(d->ctx, idx, buf) != 0) { r.io_error = 1; return r; }
  r.st = bb_blk_check(buf);
  if (r.st == BLK_VALID) {
    const bb_blk_hdr_t *h = (const bb_blk_hdr_t *)buf;
    const bb_footer_t  *f = (const bb_footer_t *)(buf + BB_BLK_BYTES - BB_FTR_BYTES);
    r.h.blk = idx; r.h.seq = h->block_seq; r.h.crc = f->crc32c;
    r.h.session = h->session_id; r.h.last_ts_us = h->last_ts_us;
  }
  return r;
}

int bb_hint_ok(const bb_fram_hint_t *h)
{
  return h && h->magic == BB_HINT_MAGIC &&
         h->crc32c == bb_crc32c(h, offsetof(bb_fram_hint_t, crc32c));
}

const char *bb_tail_name(bb_tail_t t)
{
  static const char *n[] = { "ERASED", "BAD_MAGIC", "BAD_CRC(torn)", "STALE_SEQ(prev lap)" };
  return n[t];
}

static bb_tail_t tail_of(blk_state_t s)
{
  switch (s) {
    case BLK_ERASED:    return BB_TAIL_ERASED;
    case BLK_BAD_MAGIC: return BB_TAIL_BAD_MAGIC;
    case BLK_BAD_CRC:   return BB_TAIL_BAD_CRC;
    default:            return BB_TAIL_STALE_SEQ;
  }
}

int bb_recover(const bb_dev_t *d, uint8_t *buf, const bb_fram_hint_t *hint, bb_recovery_t *o)
{
  if (!d || !d->read || !buf || !o) return -1;
  const uint32_t n = d->n_blocks;
  bb_head_t head;
  int have = 0;
  memset(o, 0, sizeof *o);
  if (n < 2) return -1;

  /* 1) FRAM hint, trusted only after the block it names verifies (seq and CRC). */
  if (bb_hint_ok(hint) && hint->last_blk < n) {
    rd_t r = rd(d, buf, hint->last_blk);
    if (r.io_error) return -2;
    if (r.st == BLK_VALID && r.h.seq == hint->last_seq && r.h.crc == hint->last_crc) {
      head = r.h; have = 1; o->hint_valid = 1;
    }
  }

  /* 2) Binary search: P(i) = valid && seq >= seq(block 0) is true for 0..head, false after. */
  if (!have) {
    o->used_search = 1;
    rd_t r0 = rd(d, buf, 0);
    if (r0.io_error) return -2;
    if (r0.st == BLK_VALID) {
      uint32_t lo = 0, hi = n - 1;
      while (lo < hi) {
        uint32_t mid = lo + (hi - lo + 1) / 2;
        rd_t r = rd(d, buf, mid);
        if (r.io_error) return -2;
        if (r.st == BLK_VALID && r.h.seq >= r0.h.seq) lo = mid; else hi = mid - 1;
      }
      rd_t r = rd(d, buf, lo);
      if (r.io_error) return -2;
      if (r.st == BLK_VALID) { head = r.h; have = 1; }
    }
    /* 3) Last resort (double fault): read every header, keep the highest valid seq. */
    if (!have) {
      o->full_scan = 1;
      for (uint32_t i = 0; i < n; i++) {
        rd_t r = rd(d, buf, i);
        if (r.io_error) return -2;
        if (r.st == BLK_VALID && (!have || r.h.seq > head.seq)) { head = r.h; have = 1; }
      }
    }
  }
  if (!have) { o->empty = 1; o->tail_blk = 0; o->tail_state = BB_TAIL_ERASED; return 0; }

  /* Forward scan. A failure is the tail only if nothing newer exists within BB_LOOKAHEAD blocks;
     otherwise it is an isolated hole (bit rot) in the middle of the log. */
  for (uint32_t guard = 0; guard < 2u * n; guard++) {
    uint32_t nxt = (head.blk + 1u) % n;
    rd_t r = rd(d, buf, nxt);
    if (r.io_error) return -2;
    if (r.st == BLK_VALID && r.h.seq == head.seq + 1u) { head = r.h; o->scanned++; continue; }
    int jumped = 0;
    for (uint32_t k = 1; k <= BB_LOOKAHEAD && !jumped; k++) {
      rd_t r2 = rd(d, buf, (head.blk + k) % n);
      if (r2.io_error) return -2;
      if (r2.st == BLK_VALID && r2.h.seq > head.seq) { head = r2.h; o->holes++; jumped = 1; }
    }
    if (jumped) continue;
    o->tail_blk = nxt;
    o->tail_state = tail_of(r.st);
    break;
  }
  o->head = head;
  return 0;
}
