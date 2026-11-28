# gimbal-blackbox

Crash-safe binary log for a camera-gimbal black box (NXP i.MX RT1176, eMMC + FRAM).
Plain C11, no dependencies. The recovery and format code is the same code that runs on the MCU
and in the PC tool; only the block-read callback differs.

| File | Role |
|---|---|
| `bb_format.h` | On-disk format: structs, magic numbers, `_Static_assert` size checks, block validator |
| `bb_crc32c.c` | CRC-32C (Castagnoli) |
| `bb_recover.c/.h` | Boot-time torn-write recovery (FRAM hint, binary search, forward scan with lookahead) |
| `bb_writer.c/.h` | Reference commit path (block assembly, CRC, FRAM hint) with power-cut injection |
| `bb_parse.c/.h` | Offline reader: gaps, per-source loss, drops, resets, camera-seq cross-check, time mapping |
| `bbdump.c` | PC tool: `./bbdump image.bin [n_blocks]` |
| `test_bb.c` | 12 test groups incl. 1000 random power cuts |
| `emit_demo.c` | Builds a demo image with 3 boots, a torn tail and a bit-rot block |

    make test       # portable test run
    make test-asan  # test run with AddressSanitizer and UBSan (Linux/macOS)
    make bbdump     # PC reader
    make emit_demo  # demo-image generator
    make demo       # generate demo.bin and print its report

The sanitizer target requires a compiler with AddressSanitizer and UBSan runtimes.
The MinGW GCC setup on Windows typically lacks these runtimes; use Linux, macOS, or WSL
for `make test-asan`. The GitHub Actions workflow runs both test targets and the demo.

Host-only verification: no hardware was used. Per-ISR costs, eMMC stall length, and eMMC read/write
speeds in the design document are assumptions to be measured on the target.
