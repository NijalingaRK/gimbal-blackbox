/* CRC-32C (Castagnoli), reflected 0x82F63B78, init/xorout 0xFFFFFFFF.
   Host build builds the table lazily; the firmware build should place it in flash (const). */
#include "bb_format.h"

static uint32_t g_tab[256];
static int g_init;

uint32_t bb_crc32c(const void *p, size_t n)
{
  if (!g_init) {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++) c = (c >> 1) ^ ((c & 1u) ? 0x82F63B78u : 0u);
      g_tab[i] = c;
    }
    g_init = 1;
  }
  const uint8_t *b = (const uint8_t *)p;
  uint32_t c = 0xFFFFFFFFu;
  while (n--) c = g_tab[(c ^ *b++) & 0xFFu] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}
