/* CRC-32C (Castagnoli), reflected 0x82F63B78, init/xorout 0xFFFFFFFF. */
#include "bb_format.h"

static const uint32_t g_tab[16] = {
  0x00000000u, 0x105EC76Fu, 0x20BD8EDEu, 0x30E349B1u,
  0x417B1DBCu, 0x5125DAD3u, 0x61C69362u, 0x7198540Du,
  0x82F63B78u, 0x92A8FC17u, 0xA24BB5A6u, 0xB21572C9u,
  0xC38D26C4u, 0xD3D3E1ABu, 0xE330A81Au, 0xF36E6F75u
};

uint32_t bb_crc32c(const void *p, size_t n)
{
  const uint8_t *b = (const uint8_t *)p;
  uint32_t c = 0xFFFFFFFFu;
  while (n--) {
    c ^= *b++;
    c = g_tab[c & 0x0Fu] ^ (c >> 4);
    c = g_tab[c & 0x0Fu] ^ (c >> 4);
  }
  return c ^ 0xFFFFFFFFu;
}
