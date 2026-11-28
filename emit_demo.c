/* Generates a demo log image: 3 boots, one clean power-fail end, one torn tail, one bit-rot block. */
#define main test_main
#include "test_bb.c"
#undef main
int main(int argc, char **argv)
{
  if (argc < 2) return 2;
  const uint32_t N = 400;
  gen_t g; memset(&g, 0, sizeof g); g.rng = 42;
  uint8_t *img = new_img(N);
  bb_writer_t *w = calloc(1, sizeof *w); bbw_init(w, img, N, 1, 0, 0);
  fill(w, &g, 150); eth_ok(w, &g); bbw_close(w, BF_PF_FINAL, 0);          /* boot 1: clean power-fail flush */
  bb_recovery_t r = do_recover(img, N, &w->hint, NULL);
  bb_writer_t *w2 = calloc(1, sizeof *w2); bbw_init(w2, img, N, 2, r.head.seq + 1, r.head.crc);
  g.t += 5000000; fill(w2, &g, 100);
  bbw_add(w2, SRC_IMU, 0, g.t + 1, "x", 1); bbw_close(w2, 0, 7000);       /* boot 2: power cut mid-write */
  r = do_recover(img, N, &w2->hint, NULL);
  bb_writer_t *w3 = calloc(1, sizeof *w3); bbw_init(w3, img, N, 3, r.head.seq + 1, r.head.crc);
  bb_recovery_evt_t re = { r.tail_blk, r.head.seq, r.scanned, r.head.last_ts_us, (uint8_t)r.tail_state, (uint8_t)r.hint_valid, (uint8_t)r.used_search, 0 };
  bbw_add(w3, SRC_SYS, SYS_RECOVERY, 1, &re, sizeof re);
  g.t += 5000000; fill(w3, &g, 80); eth_ok(w3, &g); bbw_close(w3, 0, 0);  /* boot 3 */
  img[(size_t)120 * BB_BLK_BYTES + 4000] ^= 0x08;                          /* bit rot in block 120 */
  FILE *f = fopen(argv[1], "wb"); fwrite(img, BB_BLK_BYTES, N, f); fclose(f);
  return 0;
}
