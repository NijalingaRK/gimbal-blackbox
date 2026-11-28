#include "bb_writer.h"
#include <string.h>

void bbw_init(bb_writer_t *w, uint8_t *img, uint32_t n_blocks, uint32_t session,
              uint64_t next_seq, uint32_t prev_crc)
{
  memset(w, 0, sizeof *w);
  w->img = img; w->n_blocks = n_blocks; w->session = session;
  w->seq = next_seq; w->prev_crc = prev_crc; w->first_block = 1;
}

static void append(bb_writer_t *w, uint8_t src, uint8_t sub, uint64_t ts, const void *body, uint16_t len)
{
  bb_rec_hdr_t rh;
  rh.src = src; rh.flags = sub; rh.len = len; rh.ts_us = ts;
  memcpy(w->payload + w->size, &rh, sizeof rh);
  if (len) memcpy(w->payload + w->size + sizeof rh, body, len);
  w->size += (uint32_t)sizeof rh + len;
  w->nrecs++;
  w->acc[src]++;
  if (!w->have_ts || ts < w->fts) w->fts = ts;
  if (!w->have_ts || ts > w->lts) w->lts = ts;
  w->have_ts = 1;
}

int bbw_add(bb_writer_t *w, uint8_t src, uint8_t sub, uint64_t ts, const void *body, uint16_t len)
{
  if (!w || !w->img || w->n_blocks == 0 || src >= BB_NSRC || (len != 0 && body == NULL)) return -1;
  /* Ordinary records must leave the reserved area available for DROP_EVENT records. */
  if ((uint32_t)len + sizeof(bb_rec_hdr_t) > BB_PAYLOAD_CAP - BB_EVT_RESERVE) return -1;
  if (w->size + sizeof(bb_rec_hdr_t) + (uint32_t)len > BB_PAYLOAD_CAP - BB_EVT_RESERVE) bbw_close(w, 0, 0);
  if (w->size + sizeof(bb_rec_hdr_t) + (uint32_t)len > BB_PAYLOAD_CAP - BB_EVT_RESERVE) return -1;
  append(w, src, sub, ts, body, len);
  return 0;
}

int bbw_note_drop(bb_writer_t *w, uint8_t src, uint64_t ts, uint32_t n, uint32_t nbytes)
{
  if (!w || src >= BB_NSRC) return -1;
  if (UINT32_MAX - w->pend_n[src] < n || UINT32_MAX - w->pend_b[src] < nbytes || UINT32_MAX - w->drop[src] < n) return -1;
  if (!w->pend_n[src]) w->pend_first[src] = ts;
  w->pend_last[src] = ts;
  w->pend_n[src] += n; w->pend_b[src] += nbytes; w->drop[src] += n;
  return 0;
}

void bbw_close(bb_writer_t *w, uint16_t flags, uint32_t torn_bytes)
{
  for (uint8_t s = 0; s < BB_NSRC; s++) {            /* DROP_EVENTs use the reserved space */
    if (!w->pend_n[s]) continue;
    bb_drop_evt_t e;
    memset(&e, 0, sizeof e);
    e.src = s; e.reason = 1; e.dropped_records = w->pend_n[s]; e.dropped_bytes = w->pend_b[s];
    e.first_ts_us = w->pend_first[s]; e.last_ts_us = w->pend_last[s]; e.total_dropped = w->drop[s];
    append(w, SRC_SYS, SYS_DROP, w->pend_last[s], &e, sizeof e);
    w->pend_n[s] = w->pend_b[s] = 0;
    flags |= BF_HAS_DROP;
  }
  if (!w->nrecs) return;
  if (w->first_block) flags |= BF_SESSION_START;

  uint8_t *b = w->stage;
  memset(b, 0, BB_BLK_BYTES);
  bb_blk_hdr_t h;
  memset(&h, 0, sizeof h);
  h.magic = BB_BLK_MAGIC; h.version = BB_FORMAT_VERSION; h.hdr_len = BB_HDR_BYTES;
  h.session_id = w->session; h.block_seq = w->seq;
  h.payload_len = (uint16_t)w->size; h.flags = flags;
  h.first_ts_us = w->fts; h.last_ts_us = w->lts;
  h.rec_count = w->nrecs; h.prev_crc = w->prev_crc;
  memcpy(h.accepted, w->acc, sizeof h.accepted);
  memcpy(h.dropped, w->drop, sizeof h.dropped);
  memcpy(b, &h, sizeof h);
  memcpy(b + BB_HDR_BYTES, w->payload, w->size);
  bb_footer_t f;
  f.commit_magic = BB_COMMIT_MAGIC;
  memcpy(b + BB_BLK_BYTES - BB_FTR_BYTES, &f.commit_magic, 4);
  f.crc32c = bb_crc32c(b, BB_BLK_BYTES - 4);
  memcpy(b + BB_BLK_BYTES - 4, &f.crc32c, 4);

  if (!w->img || w->n_blocks == 0) return;
  uint32_t idx = (uint32_t)(w->seq % w->n_blocks);
  if (torn_bytes) {                                   /* power cut: only a prefix reaches the flash */
    if (torn_bytes > BB_BLK_BYTES) torn_bytes = BB_BLK_BYTES;
    memcpy(w->img + (size_t)idx * BB_BLK_BYTES, b, torn_bytes);
    return;
  }
  memcpy(w->img + (size_t)idx * BB_BLK_BYTES, b, BB_BLK_BYTES);

  memset(&w->hint, 0, sizeof w->hint);                /* FRAM hint, written after completion */
  w->hint.magic = BB_HINT_MAGIC; w->hint.gen = ++w->gen; w->hint.session_id = w->session;
  w->hint.last_seq = w->seq; w->hint.last_blk = idx; w->hint.last_crc = f.crc32c;
  w->hint.crc32c = bb_crc32c(&w->hint, offsetof(bb_fram_hint_t, crc32c));
  w->hint_valid = 1;

  w->prev_crc = f.crc32c; w->seq++; w->first_block = 0;
  w->size = 0; w->nrecs = 0; w->have_ts = 0; w->fts = w->lts = 0;
}
