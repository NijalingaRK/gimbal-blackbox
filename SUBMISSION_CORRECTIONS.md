# Submission corrections to apply to the 8-page architecture PDF

These are wording/calculation corrections for the PDF. The repository code is updated separately. Keep the document at 8 pages; replace existing sentences/paragraphs rather than adding a page.

## Page 1 — scope and evidence

Replace the statement that the 1,000 power-cut tests run under ASan/UBSan with:

> The host-side test suite includes 1,000 randomized torn-write simulations. `make test` and the demo pass on the host; UBSan was also run separately. These tests validate the software model, not physical eMMC power-loss behaviour. AddressSanitizer should be rerun in a supported Linux/WSL environment before claiming an ASan pass.

## Page 2 — input protection and CAN

For the SMBJ33A, use:

> SMBJ33A has a 33 V reverse standoff rating; its breakdown and clamping voltages are higher (datasheet-dependent). It must not be described as clamping at 36 V. Verify the TVS surge rating, actual clamp voltage at the expected pulse current, upstream fuse/current limit, and downstream component absolute maximum ratings. A dedicated surge-stopper/regulator is required if the rail must be actively limited to a lower voltage.

For FlexCAN listen-only mode, add:

> The logger does not ACK frames in listen-only mode. The existing CAN network must contain other active nodes that provide ACK; otherwise transmitters may report ACK errors and retry.

For USB, state explicitly:

> PC extraction is a custom USB bulk-transfer design (not USB Mass Storage). The current host demo reads a saved image file. Concurrent readout during logging is not implemented in this reference repository; the firmware design must either provide a consistent snapshot/read-only window or defer extraction until logging stops.

## Page 3 — eMMC cache and hold-up assumptions

Replace the eMMC shutdown description with:

> The shutdown path waits for the outstanding write to complete and checks the selected eMMC's EXT_CSD configuration. If the eMMC write cache is enabled, the firmware issues the required cache flush and waits for completion before power-off notification, where supported. CMD6 power-off notification is used only after confirming device support and timing requirements. The 338 ms shutdown budget is a design estimate, not a measured guarantee; validate maximum write-stall/cache-flush time on the selected eMMC across voltage and temperature.

Add:

> The 11 mF value depends on effective capacitance at −20 °C and end of life, ESR, inrush, converter dropout, and the real shutdown load. Measure the hold-up waveform and eMMC completion time on the assembled board.

## Page 4 — timestamps, DMA/cache and NVIC

Replace the 155 µs claim with:

> The common 1 MHz counter provides a common time base, but does not by itself guarantee capture-time alignment. The 1 ms requirement is met only if each source is timestamped at a defined acquisition point and the worst-case source-specific delay is bounded. IMU trigger/sample skew, CAN receive timestamp latency, UART idle/DMA completion delay, I2C transaction timing and Ethernet RX latency must be measured or bounded. Where hardware timestamps are unavailable, record the timestamp semantics and uncertainty per source. Treat 155 µs as a preliminary budget pending measurement, not a proven worst-case bound.

Add to DMA/cache section:

> Cortex-M7 D-cache coherency is required for DMA buffers. Either place DMA buffers in an MPU-configured non-cacheable region, or perform correctly aligned cache clean/invalidate operations at ownership transitions. Confirm that the chosen OCRAM/FlexRAM region is DMA-accessible and that buffers/descriptors meet alignment requirements.

Clarify priority wording:

> Lower numerical NVIC priority values represent higher urgency. With `configMAX_SYSCALL_INTERRUPT_PRIORITY = 5`, interrupts at priority 5 or numerically greater (less urgent) may call FreeRTOS `FromISR` APIs; more urgent interrupts (numerically below 5) must not. Verify priority-bit count and FreeRTOS configuration against the actual RT1176 project.

## Page 5 — RAM calculation

Replace `≈298 KiB` with:

> RAM estimate: rings 236 KiB + two staging buffers 32 KiB + event reserve 2 KiB + DMA/Ethernet buffers 24 KiB + miscellaneous allocation 28 KiB = **322 KiB**. This is a budget estimate; verify the actual RT1176 OCRAM/FlexRAM allocation and account separately for task stacks, RTOS objects, DMA descriptors, network buffers and any duplicated staging memory. Ensure the categories do not double-count memory.

Also clarify the CAN rate:

> The 22.8 GB/day storage estimate uses the stated nominal workload plus the selected conservative traffic assumptions. Full CAN bus saturation is a separate temporary burst-sizing case, not a continuous 24-hour storage-rate assumption.

## Page 6 — format version and sequence width

The repository is now format version 2. Update the block-header snippet and description to:

> `block_seq` is a 64-bit global monotonic sequence number. Format version 2 widens the field while keeping the block header at 96 bytes by consuming the former four reserved bytes. The FRAM hint and recovery event also store the sequence as 64-bit. Version-1 images are not binary-compatible with version 2 and are rejected by the version-2 validator unless converted explicitly.

Use `uint64_t block_seq;` in the code excerpt. Update any other sequence fields that refer to global block sequence (`last_seq`, `last_good_seq`) to `uint64_t`.

## Page 7 — what the tests prove

Replace any statement implying physical power-cut validation with:

> The 1,000 randomized tests simulate torn writes by copying only a prefix of a block into a host RAM image, then exercise recovery and resume. They do not model eMMC internal NAND programming, flash translation-layer reordering, enabled write-cache behaviour, or physical power removal. Hardware validation remains a required next step using the selected eMMC and board, with cuts injected during writes and cache flushes over voltage and temperature.

Also add endurance qualification:

> At approximately 23 GB/day, host writes are about 42 TB over five years before eMMC write amplification. Confirm the selected part's endurance/TBW rating, workload assumptions and required lifetime margin.

## Page 8 — assumptions / scope

Add or ensure this statement is present:

> This repository is a host-side reference implementation of the block format, writer, recovery, parser and PC demo. It is not a complete RT1176 firmware image: the NXP SDK peripheral drivers, eDMA/ISR integration, FreeRTOS task implementation, physical eMMC/FRAM drivers and USB device stack remain to be implemented and validated on target hardware.

Keep the tools/AI disclosure truthful and list only tools actually used.
