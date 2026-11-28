/* Black-box log on-disk format. Little-endian, packed. Block = 16 KiB, 16 KiB aligned. */
#ifndef BB_FORMAT_H
#define BB_FORMAT_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define BB_BLK_BYTES     16384u
#define BB_HDR_BYTES     96u
#define BB_FTR_BYTES     8u
#define BB_PAYLOAD_CAP   (BB_BLK_BYTES - BB_HDR_BYTES - BB_FTR_BYTES)   /* 16280 */
#define BB_EVT_RESERVE   (6u * (12u + 32u))      /* room for 6 DROP_EVENTs per block */
#define BB_FORMAT_VERSION  2u             /* v2 widens global block sequence to 64 bits */
#define BB_BLK_MAGIC     0x4B4C4242u             /* 'BBLK' */
#define BB_COMMIT_MAGIC  0x544D4F43u             /* 'COMT' */
#define BB_NSRC          6
#define BB_LOOKAHEAD     8u                      /* recovery: holes tolerated while looking for the tail */
#define BB_HINT_MAGIC    0x544E4948u             /* 'HINT' */
#define BB_RESID_PPM     2.0                     /* assumed residual crystal error after trim */

typedef enum { SRC_IMU, SRC_CAN, SRC_GPS, SRC_I2C, SRC_ETH, SRC_SYS } bb_src_t;
typedef enum { SYS_SYNC = 1, SYS_DROP, SYS_BOOT, SYS_RECOVERY, SYS_PF, SYS_HEALTH } bb_sys_t;
enum { BF_SESSION_START = 1, BF_PF_FINAL = 2, BF_TIMEOUT = 4, BF_HAS_DROP = 8, BF_SYNC_DEGRADED = 16 };

typedef struct __attribute__((packed)) {      /* record header, 12 B (Section 1) */
  uint8_t  src;
  uint8_t  flags;        /* SRC_SYS: bb_sys_t subtype. Others: bit0 = SYNC_DEGRADED */
  uint16_t len;          /* payload bytes that follow */
  uint64_t ts_us;        /* 64-bit extended GPT, local time */
} bb_rec_hdr_t;

typedef struct __attribute__((packed)) {      /* block header, 96 B */
  uint32_t magic;
  uint16_t version;
  uint16_t hdr_len;
  uint32_t session_id;
  uint64_t block_seq;    /* global, monotonic across sessions, never reused */
  uint16_t payload_len;
  uint16_t flags;
  uint64_t first_ts_us, last_ts_us;
  uint32_t rec_count;
  uint32_t prev_crc;     /* CRC32C of previous block: chain */
  uint32_t accepted[BB_NSRC];   /* cumulative per session */
  uint32_t dropped[BB_NSRC];    /* cumulative per session */
} bb_blk_hdr_t;

typedef struct __attribute__((packed)) {      /* block footer, 8 B */
  uint32_t commit_magic;
  uint32_t crc32c;       /* over bytes [0, BB_BLK_BYTES-4), i.e. header+payload+pad+commit_magic */
} bb_footer_t;

/* Superblock: written at format time only (static geometry). boot_count here is a mirror;
   the authoritative counter lives in FRAM so power chatter never wears the eMMC. */
typedef struct __attribute__((packed)) {      /* one 512 B sector, copies A/B */
  uint32_t magic;
  uint16_t version, blk_shift;
  uint32_t gen;                 /* higher gen wins */
  uint32_t boot_count;
  uint32_t log_first_blk, log_n_blocks;
  uint32_t last_session_id; uint64_t last_clean_seq;
  uint8_t  uid[16];
  uint32_t crc32c;
} bb_super_t;

typedef struct __attribute__((packed)) {      /* FRAM head hint, two slots, gen parity picks slot */
  uint32_t magic, gen, session_id; uint64_t last_seq; uint32_t last_blk, last_crc, crc32c;
} bb_fram_hint_t;

typedef struct __attribute__((packed)) { uint8_t src, reason; uint16_t rsvd;
  uint32_t dropped_records, dropped_bytes; uint64_t first_ts_us, last_ts_us; uint32_t total_dropped; } bb_drop_evt_t;
typedef struct __attribute__((packed)) { uint64_t local_cap_us, utc_sec; int32_t freq_ppb;
  uint32_t holdover_s; uint8_t state, rsvd[3]; } bb_sync_rec_t;
typedef struct __attribute__((packed)) { uint32_t torn_blk; uint64_t last_good_seq; uint32_t scanned; uint64_t last_good_ts_us;
  uint8_t tail_state, hint_valid, used_search, rsvd; } bb_recovery_evt_t;
typedef struct __attribute__((packed)) { uint32_t session_id, boot_count, reset_reason, fw_version; } bb_boot_evt_t;

_Static_assert(sizeof(bb_rec_hdr_t) == 12, "rec hdr");
_Static_assert(sizeof(bb_blk_hdr_t) == BB_HDR_BYTES, "blk hdr");
_Static_assert(sizeof(bb_footer_t) == BB_FTR_BYTES, "footer");
_Static_assert(sizeof(bb_drop_evt_t) == 32, "drop evt");
_Static_assert(sizeof(bb_sync_rec_t) == 28, "sync rec");
_Static_assert(sizeof(bb_recovery_evt_t) == 28, "recovery evt");
_Static_assert(sizeof(bb_fram_hint_t) == 32, "fram hint");
_Static_assert(sizeof(bb_super_t) <= 512, "superblock fits one sector");
_Static_assert(offsetof(bb_footer_t, crc32c) == 4, "footer crc");

extern uint32_t bb_crc32c(const void *p, size_t n);   /* poly 0x1EDC6F41, reflected 0x82F63B78 */

typedef enum { BLK_VALID, BLK_ERASED, BLK_BAD_MAGIC, BLK_BAD_CRC } blk_state_t;

static inline blk_state_t bb_blk_check(const uint8_t *raw) {
  const bb_blk_hdr_t *h = (const bb_blk_hdr_t *)raw;
  const bb_footer_t  *f = (const bb_footer_t *)(raw + BB_BLK_BYTES - BB_FTR_BYTES);
  if (h->magic != BB_BLK_MAGIC)
    return (h->magic == 0xFFFFFFFFu || h->magic == 0u) ? BLK_ERASED : BLK_BAD_MAGIC;
  if (f->commit_magic != BB_COMMIT_MAGIC || h->version != BB_FORMAT_VERSION || h->hdr_len != BB_HDR_BYTES ||
      h->payload_len > BB_PAYLOAD_CAP)               return BLK_BAD_CRC;
  return bb_crc32c(raw, BB_BLK_BYTES - 4) == f->crc32c ? BLK_VALID : BLK_BAD_CRC;
}
#endif
