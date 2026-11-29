# gimbal-blackbox

Crash-safe binary log for a camera-gimbal black box (NXP i.MX RT1176, eMMC + FRAM).
Plain C11, no dependencies. On-disk format version 2 uses a 64-bit global block sequence (the 96-byte block header remains 96 bytes). Version 1 images are intentionally rejected by the v2 validator and need an explicit migration/conversion tool if compatibility is required. The recovery and format code is the same code that runs on the MCU
and in the PC tool; only the block-read callback differs.

| File | Role |
|---|---|
| `bb_format.h` | On-disk format: structs, magic numbers, `_Static_assert` size checks, block validator |
| `bb_crc32c.c` | CRC-32C (Castagnoli) |
| `bb_recover.c/.h` | Boot-time torn-write recovery (FRAM hint, binary search, forward scan with lookahead); propagates block-read failures |
| `bb_writer.c/.h` | Reference commit path (block assembly, CRC, FRAM hint) with power-cut injection and input bounds checks |
| `bb_parse.c/.h` | Offline reader: gaps, per-source loss, drops, resets, camera-seq cross-check, time mapping; reports allocation failures |
| `bbdump.c` | PC tool: `./bbdump image.bin [n_blocks]` |
| `test_bb.c` | 12 original test groups plus API-validation / 64-bit-sequence regression checks; includes 1000 random power cuts |
| `emit_demo.c` | Builds a demo image with 3 boots, a torn tail and a bit-rot block |

    make test       # portable test run
    make test-asan  # test run with AddressSanitizer and UBSan (Linux/macOS)
    make bbdump     # PC reader
    make emit_demo  # demo-image generator
    make demo       # generate demo.bin and print its report

The sanitizer target requires a compiler with AddressSanitizer and UBSan runtimes.
The MinGW GCC setup on Windows typically lacks these runtimes; use Linux, macOS, or WSL
for `make test-asan`. The GitHub Actions workflow runs both test targets and the demo.

Host-only verification: `make test` and `make demo` pass on the host. The tests verify sequence values above 32 bits, reject invalid writer inputs, and check that block-read errors are returned rather than treated as an ordinary tail. No hardware was used. Per-ISR costs, eMMC stall length, and eMMC read/write
speeds in the design document are assumptions to be measured on the target.
