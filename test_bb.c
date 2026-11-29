/* Power-cut and recovery tests for the black-box log. Host-only; exercises the same layout,
   recovery and parser code the firmware and the PC tool use. Build: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include "bb_writer.h"
#include "bb_recover.h"
#include "bb_parse.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

typedef struct { uint64_t t; uint32_t eth_seq, rng; } gen_t;
static uint32_t rnd(gen_t *g) { g->rng = g->rng * 1664525u + 1013904223u; return g->rng >> 8; }

/* Realistic mix at the brief's rates: IMU 1 kHz x32 B, CAN 1.5 kHz x16 B, ETH 125 x 1 KB/s
   (first 4 B = camera sequence number), GPS 10 Hz, I2C 100 Hz, 1PPS sync record 1 Hz.
   ~1% of Ethernet packets are dropped on purpose to exercise DROP_EVENT accounting. */
static void fill(bb_writer_t *w, gen_t *g, uint32_t nblocks)
{
  uint64_t target = w->seq + nblocks;
  uint8_t imu[32] = {0}, can[16] = {0}, gps[90] = {0}, i2c[16] = {0}, eth[1024] = {0};
  while (w->seq < target) {
    g->t += 1000;
    uint64_t ms = g->t / 1000;
    bbw_add(w, SRC_IMU, 0, g->t, imu, sizeof imu);
    bbw_add(w, SRC_CAN, 0, g->t, can, sizeof can);
    if (ms & 1) bbw_add(w, SRC_CAN, 0, g->t + 300, can, sizeof can);
    if (ms % 100 == 0) bbw_add(w, SRC_GPS, 0, g->t, gps, sizeof gps);
    if (ms % 10 == 0)  bbw_add(w, SRC_I2C, 0, g->t, i2c, sizeof i2c);
    if (ms % 8 == 0) {
      uint32_t s = g->eth_seq++;
      memcpy(eth, &s, 4);
      if (rnd(g) % 100 == 0) bbw_note_drop(w, SRC_ETH, g->t, 1, 1036);
      else bbw_add(w, SRC_ETH, 0, g->t, eth, sizeof eth);
    }
    if (ms % 1000 == 0) {
      bb_sync_rec_t e = { g->t, ms / 1000, 30000, 0, 1, {0} };
      bbw_add(w, SRC_SYS, SYS_SYNC, g->t, &e, sizeof e);
    }
  }
}
static void eth_ok(bb_writer_t *w, gen_t *g)       /* an accepted packet so trailing drops are observable */
{
  uint8_t eth[1024] = {0}; uint32_t s = g->eth_seq++;
  memcpy(eth, &s, 4);
  bbw_add(w, SRC_ETH, 0, g->t + 1, eth, sizeof eth);
}

typedef struct { uint8_t *img; uint32_t n, reads; int fail_blk; } mem_t;
static int mem_read(void *ctx, uint32_t blk, uint8_t *buf)
{
  mem_t *m = ctx; m->reads++;
  if (m->fail_blk >= 0 && blk == (uint32_t)m->fail_blk) return -1;
  memcpy(buf, m->img + (size_t)blk * BB_BLK_BYTES, BB_BLK_BYTES);
  return 0;
}
static uint8_t *new_img(uint32_t n) { uint8_t *p = malloc((size_t)n * BB_BLK_BYTES); CHECK(p); memset(p, 0xFF, (size_t)n * BB_BLK_BYTES); return p; }

static bb_recovery_t do_recover(uint8_t *img, uint32_t n, const bb_fram_hint_t *hint, uint32_t *reads)
{
  static uint8_t scratch[BB_BLK_BYTES];
  mem_t m = { img, n, 0, -1 };
  bb_dev_t d = { mem_read, &m, n };
  bb_recovery_t r;
  CHECK(bb_recover(&d, scratch, hint, &r) == 0);
  if (reads) *reads = m.reads;
  return r;
}

/* ---- virtual 64 GB device: 3,906,250 blocks synthesised on demand ---- */
typedef struct { uint32_t n; uint64_t total; uint32_t reads; } vdev_t;
static void make_block(uint8_t *b, uint64_t seq)
{
  memset(b, 0, BB_BLK_BYTES);
  bb_blk_hdr_t h; memset(&h, 0, sizeof h);
  h.magic = BB_BLK_MAGIC; h.version = BB_FORMAT_VERSION; h.hdr_len = BB_HDR_BYTES; h.session_id = 1; h.block_seq = seq;
  memcpy(b, &h, sizeof h);
  uint32_t cm = BB_COMMIT_MAGIC; memcpy(b + BB_BLK_BYTES - 8, &cm, 4);
  uint32_t crc = bb_crc32c(b, BB_BLK_BYTES - 4); memcpy(b + BB_BLK_BYTES - 4, &crc, 4);
}
static int vread(void *ctx, uint32_t idx, uint8_t *buf)
{
  vdev_t *v = ctx; v->reads++;
  uint64_t head_seq = v->total - 1;
  uint32_t head_idx = (uint32_t)(head_seq % v->n);
  uint64_t base = head_seq - head_idx;
  uint64_t seq;
  if (idx <= head_idx) seq = base + idx;
  else if (base >= v->n) seq = base - v->n + idx;
  else { memset(buf, 0xFF, BB_BLK_BYTES); return 0; }
  make_block(buf, seq);
  if (idx == (head_idx + 1) % v->n && base >= v->n) buf[9000] ^= 0x40;   /* torn slot over stale data */
  return 0;
}

int main(void)
{
  const uint32_t N = 64;
  gen_t g;

  CHECK(bb_crc32c("123456789", 9) == 0xE3069283u);
  printf("T0  CRC-32C check value 0xE3069283 ............ ok\n");

  { /* T0b API validation and 64-bit sequence regression */
    uint8_t *img = new_img(8);
    bb_writer_t *w = calloc(1, sizeof *w); CHECK(w);
    bbw_init(w, img, 8, 1, UINT64_C(0x100000005), 0);
    uint8_t one = 1;
    CHECK(bbw_add(w, BB_NSRC, 0, 1, &one, 1) == -1); /* invalid source */
    CHECK(bbw_add(w, SRC_IMU, 0, 1, NULL, 1) == -1); /* NULL body with length */
    CHECK(bbw_add(w, SRC_IMU, 0, 1, &one, UINT16_MAX) == -1); /* oversized record */
    CHECK(bbw_note_drop(w, BB_NSRC, 1, 1, 1) == -1); /* invalid source */
    CHECK(bbw_add(w, SRC_IMU, 0, 1, &one, 1) == 0);
    bbw_close(w, 0, 0);
    bb_recovery_t rr = do_recover(img, 8, &w->hint, NULL);
    CHECK(rr.head.seq == UINT64_C(0x100000005));
    printf("T0b API validation + 64-bit sequence ......... invalid inputs rejected; high sequence preserved\n");
    free(img); free(w);
  }
  { /* T0c storage read errors must not be reported as an ordinary tail */
    uint8_t *img = new_img(8);
    bb_writer_t *w = calloc(1, sizeof *w); CHECK(w);
    bbw_init(w, img, 8, 1, 0, 0);
    CHECK(bbw_add(w, SRC_IMU, 0, 1, "x", 1) == 0);
    bbw_close(w, 0, 0);
    mem_t m = { img, 8, 0, 1 };
    bb_dev_t d = { mem_read, &m, 8 };
    uint8_t scratch[BB_BLK_BYTES];
    bb_recovery_t r;
    CHECK(bb_recover(&d, scratch, &w->hint, &r) == -2);
    CHECK(bb_recover(NULL, scratch, NULL, &r) == -1);
    printf("T0c storage read error ....................... propagated to caller\n");
    free(img); free(w);
  }

  { /* T1 clean, wrapped, valid hint */
    memset(&g, 0, sizeof g); g.rng = 1;
    bb_writer_t *w = calloc(1, sizeof *w); uint8_t *img = new_img(N); bbw_init(w, img, N, 1, 0, 0);
    fill(w, &g, 150); bbw_close(w, 0, 0);
    uint32_t rd; bb_recovery_t r = do_recover(img, N, &w->hint, &rd);
    CHECK(r.head.seq == w->seq - 1 && r.hint_valid && r.tail_state == BB_TAIL_STALE_SEQ);
    printf("T1  clean log, hint ok ........................ head seq %llu, %u block reads\n", (unsigned long long)r.head.seq, rd);
    free(img); free(w);
  }
  { /* T2 hint two blocks behind (cut between eMMC done and FRAM update) */
    memset(&g, 0, sizeof g); g.rng = 2;
    bb_writer_t *w = calloc(1, sizeof *w); uint8_t *img = new_img(N); bbw_init(w, img, N, 1, 0, 0);
    fill(w, &g, 100); bb_fram_hint_t old = w->hint; fill(w, &g, 1); bbw_close(w, 0, 0);
    bb_recovery_t r = do_recover(img, N, &old, NULL);
    CHECK(r.head.seq == w->seq - 1 && r.hint_valid && r.scanned >= 1);
    printf("T2  FRAM hint behind .......................... caught up by forward scan (+%u blocks)\n", r.scanned);
    free(img); free(w);
  }
  { /* T3 torn write at 5/45/99%, with hint and without */
    static const uint32_t cut[3] = { 819, 7372, 16220 };
    for (int i = 0; i < 3; i++) {
      memset(&g, 0, sizeof g); g.rng = 3;
      bb_writer_t *w = calloc(1, sizeof *w); uint8_t *img = new_img(N); bbw_init(w, img, N, 1, 0, 0);
      fill(w, &g, 150); fill(w, &g, 1);
      uint64_t last = w->seq;
      bbw_add(w, SRC_IMU, 0, 999, "x", 1); bbw_close(w, 0, cut[i]);
      bb_recovery_t a = do_recover(img, N, &w->hint, NULL);
      uint32_t rd; bb_recovery_t b = do_recover(img, N, NULL, &rd);
      CHECK(a.head.seq == last - 1 && a.tail_state == BB_TAIL_BAD_CRC);
      CHECK(b.head.seq == last - 1 && b.used_search && b.tail_state == BB_TAIL_BAD_CRC);
      free(img); free(w);
    }
    printf("T3  torn tail at 5%%/45%%/99%% ................... BAD_CRC detected; hint path and search path agree\n");
  }
  { /* T4 torn over erased media (first lap) */
    memset(&g, 0, sizeof g); g.rng = 4;
    bb_writer_t *w = calloc(1, sizeof *w); uint8_t *img = new_img(N); bbw_init(w, img, N, 1, 0, 0);
    fill(w, &g, 20); bbw_add(w, SRC_IMU, 0, 5, "x", 1); bbw_close(w, 0, 5000);
    bb_recovery_t r = do_recover(img, N, NULL, NULL);
    CHECK(r.head.seq == 19);
    printf("T4  torn over erased media .................... head seq %llu, tail %s\n", (unsigned long long)r.head.seq, bb_tail_name(r.tail_state));
    free(img); free(w);
  }
  { /* T5 FRAM lost AND bit rot on a block the search probes */
    memset(&g, 0, sizeof g); g.rng = 5;
    bb_writer_t *w = calloc(1, sizeof *w); uint8_t *img = new_img(N); bbw_init(w, img, N, 1, 0, 0);
    fill(w, &g, 150); fill(w, &g, 1);
    img[(size_t)16 * BB_BLK_BYTES + 5000] ^= 0x10;
    bb_recovery_t r = do_recover(img, N, NULL, NULL);
    CHECK(r.head.seq == w->seq - 1 && r.holes >= 1);
    printf("T5  no FRAM + bit rot at a probe point ........ true head recovered via lookahead (holes=%u)\n", r.holes);
    free(img); free(w);
  }
  { /* T6 corrupted hint */
    memset(&g, 0, sizeof g); g.rng = 6;
    bb_writer_t *w = calloc(1, sizeof *w); uint8_t *img = new_img(N); bbw_init(w, img, N, 1, 0, 0);
    fill(w, &g, 90); bbw_close(w, 0, 0);
    bb_fram_hint_t bad = w->hint; bad.last_crc ^= 1;
    bb_recovery_t r1 = do_recover(img, N, &bad, NULL);
    bad = w->hint; bad.crc32c ^= 1;
    bb_recovery_t r2 = do_recover(img, N, &bad, NULL);
    CHECK(r1.head.seq == w->seq - 1 && !r1.hint_valid && r1.used_search);
    CHECK(r2.head.seq == w->seq - 1 && !r2.hint_valid && r2.used_search);
    printf("T6  bad FRAM hint (content / own CRC) ......... falls back to search\n");
    free(img); free(w);
  }
  { /* T7 reboot after tear, then parse */
    memset(&g, 0, sizeof g); g.rng = 7;
    bb_writer_t *w = calloc(1, sizeof *w); uint8_t *img = new_img(N); bbw_init(w, img, N, 1, 0, 0);
    fill(w, &g, 100); bbw_add(w, SRC_IMU, 0, 7, "x", 1); bbw_close(w, 0, 6000);
    bb_recovery_t r = do_recover(img, N, &w->hint, NULL);
    bb_writer_t *w2 = calloc(1, sizeof *w2); bbw_init(w2, img, N, 2, r.head.seq + 1, r.head.crc);
    bb_boot_evt_t be = { 2, 2, 0, 1 };
    bb_recovery_evt_t re = { r.tail_blk, r.head.seq, r.scanned, r.head.last_ts_us, (uint8_t)r.tail_state, (uint8_t)r.hint_valid, (uint8_t)r.used_search, 0 };
    bbw_add(w2, SRC_SYS, SYS_BOOT, 1, &be, sizeof be); bbw_add(w2, SRC_SYS, SYS_RECOVERY, 1, &re, sizeof re);
    g.t += 10000000; fill(w2, &g, 10); bbw_close(w2, 0, 0);
    bb_report_t rep; CHECK(bb_analyze(img, N, &rep) == 0);
    CHECK(rep.n_gaps == 0 && rep.n_corrupt == 0 && rep.chain_breaks == 0 && rep.sessions == 2 && rep.unclean_ends == 1);
    for (int s = 0; s < BB_NSRC; s++) CHECK(rep.missing[s] == 0);
    printf("T7  reboot after tear ......................... seq continues at %llu; parser: 0 gaps, 0 corrupt, 1 unclean session end\n", (unsigned long long)(w2->seq - 1));
    bb_report_free(&rep); free(img); free(w); free(w2);
  }
  { /* T8 destroyed blocks: exact loss accounting; camera seq cross-check */
    memset(&g, 0, sizeof g); g.rng = 8;
    const uint32_t M = 128;
    bb_writer_t *w = calloc(1, sizeof *w); uint8_t *img = new_img(M); bbw_init(w, img, M, 1, 0, 0);
    fill(w, &g, 60); eth_ok(w, &g); bbw_close(w, 0, 0);
    bb_report_t clean; CHECK(bb_analyze(img, M, &clean) == 0);
    CHECK(clean.n_gaps == 0 && clean.drop_mismatch == 0 && clean.drops[SRC_ETH] > 0);
    CHECK(clean.eth_seq_missing == clean.drops[SRC_ETH]);          /* two independent counters agree */
    uint32_t lost[BB_NSRC] = {0}, c[BB_NSRC];
    const uint32_t victims[2] = { 12, 40 };
    for (int i = 0; i < 2; i++) { bb_count_records(img + (size_t)victims[i] * BB_BLK_BYTES, c); for (int s = 0; s < BB_NSRC; s++) lost[s] += c[s]; }
    img[(size_t)12 * BB_BLK_BYTES + 100] ^= 0x01;
    memset(img + (size_t)40 * BB_BLK_BYTES, 0xFF, BB_BLK_BYTES);
    bb_report_t rep; CHECK(bb_analyze(img, M, &rep) == 0);
    CHECK(rep.n_gaps == 2 && rep.gaps[0].first == 12 && rep.gaps[1].first == 40);
    for (int s = 0; s < BB_NSRC; s++) CHECK(rep.missing[s] == lost[s]);
    printf("T8  bit flip + erased block ................... 2 gaps found; lost IMU=%u CAN=%u ETH=%u == ground truth\n", rep.missing[SRC_IMU], rep.missing[SRC_CAN], rep.missing[SRC_ETH]);
    printf("    camera UDP seq gaps (%u) == logger DROP_EVENT total (%u) ... two independent counters agree\n", clean.eth_seq_missing, clean.drops[SRC_ETH]);
    bb_report_free(&clean); bb_report_free(&rep); free(img); free(w);
  }
  { /* T9 time mapping */
    bb_report_t r; memset(&r, 0, sizeof r);
    bb_sync_pt_t p = { 1, 0, 0, 30000, 0, 1 };
    CHECK(bb_report_add_sync(NULL, &p) == -1);
    for (uint32_t k = 0; k < 100; k++) {
      p = (bb_sync_pt_t){ 1, 1000000ull * k + 30ull * k, k * 1e6, 30000, 0, 1 };
      CHECK(bb_report_add_sync(&r, &p) == 0);
    }
    double u, unc;
    int st = bb_sync_to_utc(&r, 1, 50000000ull + 1500 + 250000, &u, &unc);
    CHECK(st == BB_SYNC_LOCKED);
    CHECK(fabs(u - (50e6 + 250000.0 * (1e6 / 1000030.0))) < 1.0);
    st = bb_sync_to_utc(&r, 1, r.sync[99].local + 300000000ull, &u, &unc);
    CHECK(st == BB_SYNC_EXTRAP && fabs(unc - 600.0) < 1e-6);
    printf("T9  local->UTC mapping ........................ interpolation exact; 300 s holdover reports +/-%.0f us\n", unc);
    bb_report_free(&r);
  }
  { /* T10 full-size 64 GB ring, no hint: how many reads does boot need? */
    vdev_t v = { 3906250u, 3ull * 3906250u + 12345u, 0 };
    static uint8_t scratch[BB_BLK_BYTES];
    bb_dev_t d = { vread, &v, v.n };
    bb_recovery_t r; clock_t t0 = clock();
    CHECK(bb_recover(&d, scratch, NULL, &r) == 0);
    double ms = 1000.0 * (clock() - t0) / CLOCKS_PER_SEC;
    CHECK(r.head.seq == (v.total - 1) && r.tail_state == BB_TAIL_BAD_CRC && !r.full_scan);
    printf("T10 64 GB ring (3.9 M blocks), no FRAM ........ head found with %u block reads (%.0f ms of host CPU incl. CRC)\n", v.reads, ms);
  }
  { /* T11 Monte-Carlo power cuts: 1000 cuts at random byte offsets, 4 hint states, then resume + parse */
    uint32_t trials = 1000, hist[4] = {0};
    gen_t gg; memset(&gg, 0, sizeof gg); gg.rng = 99;
    for (uint32_t tr = 0; tr < trials; tr++) {
      const uint32_t M = 32;
      memset(&g, 0, sizeof g); g.rng = 1000 + tr;
      bb_writer_t *w = calloc(1, sizeof *w); uint8_t *img = new_img(M); bbw_init(w, img, M, 1, 0, 0);
      uint32_t nb = 2 + rnd(&gg) % 80;
      fill(w, &g, nb - 1); bb_fram_hint_t prev = w->hint; fill(w, &g, 1);
      uint64_t last = w->seq - 1;
      bbw_add(w, SRC_IMU, 0, g.t + 1, "x", 1);
      uint32_t cut = rnd(&gg) % BB_BLK_BYTES;          /* 0 = nothing landed */
      bbw_close(w, 0, cut ? cut : 1);
      if (cut == 0) { /* nothing landed: restore the slot */ }
      const bb_fram_hint_t *h = NULL; bb_fram_hint_t bad;
      uint32_t variant = rnd(&gg) % 4;
      if (variant == 0) h = &w->hint; else if (variant == 1) h = &prev;
      else if (variant == 2) { bad = w->hint; bad.last_crc ^= 1; h = &bad; }
      hist[variant]++;
      bb_recovery_t r = do_recover(img, M, h, NULL);
      CHECK(!r.empty && r.head.seq == last);
      bb_writer_t *w2 = calloc(1, sizeof *w2); bbw_init(w2, img, M, 2, r.head.seq + 1, r.head.crc);
      fill(w2, &g, 3); bbw_close(w2, 0, 0);
      bb_report_t rep; CHECK(bb_analyze(img, M, &rep) == 0);
      CHECK(rep.n_gaps == 0 && rep.n_corrupt == 0 && rep.chain_breaks == 0 && rep.framing_errors == 0 && rep.drop_mismatch == 0);
      for (int s = 0; s < BB_NSRC; s++) CHECK(rep.missing[s] == 0);
      bb_report_free(&rep); free(img); free(w); free(w2);
    }
    printf("T11 %u random power cuts (hint: current %u / behind %u / corrupt %u / none %u)\n", trials, hist[0], hist[1], hist[2], hist[3]);
    printf("    every cut: head == last committed block, log resumes, 0 gaps, 0 corrupt, 0 lost records\n");
  }
  printf("ALL TESTS PASSED\n");
  return 0;
}
