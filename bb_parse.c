#include "bb_parse.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

typedef struct { uint64_t seq; uint32_t idx; } vk_t;
static int cmp_vk(const void *a, const void *b)
{
  const vk_t *x = a, *y = b;
  return (x->seq > y->seq) - (x->seq < y->seq);
}

int bb_report_add_sync(bb_report_t *r, const bb_sync_pt_t *p)
{
  if (!r || !p) return -1;
  if (r->n_sync == r->cap_sync) {
    if (r->cap_sync > UINT32_MAX / 2u) return -1;
    uint32_t nc = r->cap_sync ? r->cap_sync * 2 : 256;
    if (sizeof *r->sync > SIZE_MAX / (size_t)nc) return -1;
    bb_sync_pt_t *t = realloc(r->sync, nc * sizeof *t);
    if (!t) return -1;
    r->sync = t; r->cap_sync = nc;
  }
  r->sync[r->n_sync++] = *p;
  return 0;
}

void bb_report_free(bb_report_t *r) { free(r->sync); r->sync = NULL; r->n_sync = r->cap_sync = 0; }

void bb_count_records(const uint8_t *blk, uint32_t cnt[BB_NSRC])
{
  const bb_blk_hdr_t *h = (const bb_blk_hdr_t *)blk;
  const uint8_t *p = blk + BB_HDR_BYTES;
  uint32_t off = 0;
  memset(cnt, 0, BB_NSRC * sizeof cnt[0]);
  while (off + sizeof(bb_rec_hdr_t) <= h->payload_len) {
    bb_rec_hdr_t rh;
    memcpy(&rh, p + off, sizeof rh);
    if (rh.src >= BB_NSRC || off + sizeof rh + rh.len > h->payload_len) break;
    cnt[rh.src]++;
    off += (uint32_t)sizeof rh + rh.len;
  }
}

int bb_analyze(const uint8_t *img, uint32_t n, bb_report_t *r)
{
  if (!r) return -1;
  memset(r, 0, sizeof *r);
  if (!img) return -1;
  if (n == 0) return 0;
  if (sizeof(vk_t) > SIZE_MAX / (size_t)n) return -1;
  vk_t *v = malloc((size_t)n * sizeof *v);
  if (!v) return -1;
  uint32_t nv = 0;
  for (uint32_t i = 0; i < n; i++) {
    const uint8_t *b = img + (size_t)i * BB_BLK_BYTES;
    blk_state_t st = bb_blk_check(b);
    if (st == BLK_VALID) { v[nv].seq = ((const bb_blk_hdr_t *)b)->block_seq; v[nv].idx = i; nv++; }
    else if (st != BLK_ERASED) {
      if (r->n_corrupt < BB_MAX_LIST) { r->corrupt[r->n_corrupt].blk = i; r->corrupt[r->n_corrupt].st = st; }
      r->n_corrupt++;
    }
  }
  qsort(v, nv, sizeof *v, cmp_vk);
  r->blocks = nv;

  struct { int have; uint64_t seq; uint32_t session, crc, acc[BB_NSRC], drop[BB_NSRC]; uint16_t flags; } prev;
  memset(&prev, 0, sizeof prev);
  int have_eth = 0;
  uint32_t last_eth = 0;

  for (uint32_t k = 0; k < nv; k++) {
    const uint8_t *b = img + (size_t)v[k].idx * BB_BLK_BYTES;
    const bb_blk_hdr_t *h = (const bb_blk_hdr_t *)b;
    const uint8_t *p = b + BB_HDR_BYTES;
    uint32_t cnt[BB_NSRC] = {0}, dsum[BB_NSRC] = {0}, off = 0;
    int bad = 0;

    while (off + sizeof(bb_rec_hdr_t) <= h->payload_len) {
      bb_rec_hdr_t rh;
      memcpy(&rh, p + off, sizeof rh);
      if (rh.src >= BB_NSRC || off + sizeof rh + rh.len > h->payload_len) { bad = 1; break; }
      const uint8_t *body = p + off + sizeof rh;
      cnt[rh.src]++; r->records[rh.src]++;
      if (rh.src == SRC_SYS && rh.flags == SYS_DROP && rh.len >= sizeof(bb_drop_evt_t)) {
        bb_drop_evt_t e; memcpy(&e, body, sizeof e);
        if (e.src < BB_NSRC) { dsum[e.src] += e.dropped_records; r->drops[e.src] += e.dropped_records; }
      } else if (rh.src == SRC_SYS && rh.flags == SYS_SYNC && rh.len >= sizeof(bb_sync_rec_t)) {
        bb_sync_rec_t e; memcpy(&e, body, sizeof e);
        bb_sync_pt_t pt = { h->session_id, e.local_cap_us, (double)e.utc_sec * 1e6, e.freq_ppb, e.holdover_s, e.state };
        if (bb_report_add_sync(r, &pt) != 0) {
          free(v);
          bb_report_free(r);
          memset(r, 0, sizeof *r);
          return -1;
        }
      } else if (rh.src == SRC_ETH && rh.len >= 4) {
        uint32_t s; memcpy(&s, body, 4);
        if (have_eth && s != last_eth + 1u) { r->eth_seq_jumps++; if (s > last_eth) r->eth_seq_missing += s - last_eth - 1u; }
        have_eth = 1; last_eth = s;
      }
      off += (uint32_t)sizeof rh + rh.len;
    }
    if (!bad && off != h->payload_len) bad = 1;
    if (bad) r->framing_errors++;

    int same = prev.have && prev.session == h->session_id;
    if (!prev.have || !same) {
      r->sessions++;
      if (prev.have && !(prev.flags & BF_PF_FINAL)) r->unclean_ends++;
    }
    uint32_t base_a[BB_NSRC], base_d[BB_NSRC];
    if (same) {
      memcpy(base_a, prev.acc, sizeof base_a); memcpy(base_d, prev.drop, sizeof base_d);
    } else if (h->flags & BF_SESSION_START) {
      memset(base_a, 0, sizeof base_a); memset(base_d, 0, sizeof base_d);
    } else {                                     /* oldest retained block: no baseline in the image */
      for (int s = 0; s < BB_NSRC; s++) { base_a[s] = h->accepted[s] - cnt[s]; base_d[s] = h->dropped[s] - dsum[s]; }
    }
    int contiguous = prev.have && h->block_seq == prev.seq + 1u;
    if (prev.have && !contiguous) {
      if (r->n_gaps < BB_MAX_LIST) { r->gaps[r->n_gaps].first = prev.seq + 1u; r->gaps[r->n_gaps].last = h->block_seq - 1u; }
      r->n_gaps++;
    } else if (contiguous && h->prev_crc != prev.crc) r->chain_breaks++;
    for (int s = 0; s < BB_NSRC; s++) {
      int32_t miss = (int32_t)((h->accepted[s] - base_a[s]) - cnt[s]);
      if (miss > 0) r->missing[s] += (uint32_t)miss;
    }
    if (contiguous) {
      for (int s = 0; s < BB_NSRC; s++)
        if (h->dropped[s] - base_d[s] != dsum[s]) { r->drop_mismatch++; break; }
    }
    prev.have = 1; prev.seq = h->block_seq; prev.session = h->session_id; prev.flags = h->flags;
    prev.crc = ((const bb_footer_t *)(b + BB_BLK_BYTES - BB_FTR_BYTES))->crc32c;
    memcpy(prev.acc, h->accepted, sizeof prev.acc); memcpy(prev.drop, h->dropped, sizeof prev.drop);
  }
  free(v);
  return 0;
}

int bb_sync_to_utc(const bb_report_t *r, uint32_t session, uint64_t t, double *utc, double *unc)
{
  uint32_t lo = UINT32_MAX, hi = 0;
  for (uint32_t i = 0; i < r->n_sync; i++)
    if (r->sync[i].session == session) { if (lo == UINT32_MAX) lo = i; hi = i; }
  if (lo == UINT32_MAX) return BB_SYNC_NONE;
  const bb_sync_pt_t *a = &r->sync[lo], *z = &r->sync[hi];
  if (t < a->local || t > z->local) {
    const bb_sync_pt_t *e = (t < a->local) ? a : z;
    double dt = (double)t - (double)e->local;
    *utc = e->utc_us + dt * (1.0 - e->ppb * 1e-9);
    *unc = fabs(dt) / 1e6 * BB_RESID_PPM;
    return BB_SYNC_EXTRAP;
  }
  uint32_t l = lo, h = hi;
  while (h - l > 1) { uint32_t m = (l + h) / 2; if (r->sync[m].local <= t) l = m; else h = m; }
  a = &r->sync[l]; z = &r->sync[h];
  if (l == h || z->local == a->local) { *utc = a->utc_us; *unc = 5.0; return BB_SYNC_LOCKED; }
  double f = ((double)t - (double)a->local) / ((double)z->local - (double)a->local);
  *utc = a->utc_us + f * (z->utc_us - a->utc_us);
  if (a->state == 1 && z->state == 1) { *unc = 5.0; return BB_SYNC_LOCKED; }   /* PPS quantisation + jitter */
  *unc = (double)(a->holdover > z->holdover ? a->holdover : z->holdover) * BB_RESID_PPM;
  return BB_SYNC_DEGRADED;
}

void bb_report_print(const bb_report_t *r, FILE *f)
{
  static const char *src[] = { "IMU", "CAN", "GPS", "I2C", "ETH", "SYS" };
  static const char *st[] = { "valid", "erased", "bad-magic", "bad-crc" };
  fprintf(f, "blocks readable: %u   sessions(boots): %u   unclean session ends: %u\n", r->blocks, r->sessions, r->unclean_ends);
  fprintf(f, "%-4s %10s %10s %10s\n", "src", "records", "lost(blk)", "dropped");
  for (int s = 0; s < BB_NSRC; s++) fprintf(f, "%-4s %10u %10u %10u\n", src[s], r->records[s], r->missing[s], r->drops[s]);
  fprintf(f, "corrupt blocks: %u", r->n_corrupt);
  for (uint32_t i = 0; i < r->n_corrupt && i < BB_MAX_LIST; i++) fprintf(f, "  [#%u %s]", r->corrupt[i].blk, st[r->corrupt[i].st]);
  fprintf(f, "\nsequence gaps: %u", r->n_gaps);
  for (uint32_t i = 0; i < r->n_gaps && i < BB_MAX_LIST; i++) fprintf(f, "  [seq %llu..%llu]", (unsigned long long)r->gaps[i].first, (unsigned long long)r->gaps[i].last);
  fprintf(f, "\nchain breaks: %u   drop-accounting mismatches: %u   framing errors: %u\n", r->chain_breaks, r->drop_mismatch, r->framing_errors);
  fprintf(f, "camera UDP seq: %u missing in %u jumps (independent of logger drop accounting)\n", r->eth_seq_missing, r->eth_seq_jumps);
}
