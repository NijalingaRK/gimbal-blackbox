/* bbdump <image.bin> [n_blocks]  - PC-side reader: prints data, gaps, resets and drop accounting. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "bb_parse.h"
#include "bb_recover.h"

static int file_read(void *ctx, uint32_t blk, uint8_t *buf)
{
  const uint8_t *img = ctx;
  memcpy(buf, img + (size_t)blk * BB_BLK_BYTES, BB_BLK_BYTES);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc < 2) { fprintf(stderr, "usage: %s image.bin [n_blocks]\n", argv[0]); return 2; }
  FILE *f = fopen(argv[1], "rb");
  if (!f) { perror("open"); return 1; }
  fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
  uint32_t n = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 10) : (uint32_t)(sz / BB_BLK_BYTES);
  uint8_t *img = malloc((size_t)n * BB_BLK_BYTES);
  if (!img || fread(img, BB_BLK_BYTES, n, f) != n) { fprintf(stderr, "short read\n"); return 1; }
  fclose(f);

  bb_report_t r;
  if (bb_analyze(img, n, &r)) return 1;
  bb_report_print(&r, stdout);

  bb_dev_t dev = { file_read, img, n };
  static uint8_t scratch[BB_BLK_BYTES];
  bb_recovery_t rec;
  if (bb_recover(&dev, scratch, NULL, &rec) != 0) {
    fprintf(stderr, "recovery failed: invalid device or block-read error\n");
    bb_report_free(&r);
    free(img);
    return 1;
  }
  if (!rec.empty)
    printf("log head: block #%u seq %llu (session %u); next slot #%u is %s\n",
           rec.head.blk, (unsigned long long)rec.head.seq, rec.head.session, rec.tail_blk, bb_tail_name(rec.tail_state));
  bb_report_free(&r);
  free(img);
  return 0;
}
