# Feedback 23 · Brightness Super Island

## Image and method

Checked both local copies of the stock REDMI Watch 5 eSIM 3.110.078 AP
(`3.110.078/vela_ap.bin` and `fwbins/unpacked/vela_ap.bin` under
`/Users/vvvv/redmiwatch5esim`). Both have SHA-256
`5854008a0df5e2d2a04e0dc1187403bcbf56c7b0254d6c5d589cbb311457f400`.
The existing analysis files contained QuickApp brightness names but no
setter proof. The evidence below comes from the binary, decoded as
little-endian Cortex-M55 Thumb using LLVM. Subtract `0x605c0000` from an
even instruction or literal address to get the file offset. Only function
pointers used in the module have bit 0 set.

## Display settings call sites

- At `0x60a6818c` Settings calls `0x60f0b324` (returns 31), moves
  the result to r1 and sets r2 to 255 for the range call at `0x60a68196`.
  The callback literal at `0x60a681a4` is `0x60a67f7d`. The callback
  moves r1 to r0 at `0x60a67f82`, calls `0x60f0b334` at `0x60a67f86`
  and logs the same argument with `lvx_slider_progress_changed_cb`,
  `page_display` and `slider: %d` at `0x60a67f8c..94`.
- `0x60a6800e` calls `0x60f0b30c` and tests r0. The nonzero path
  reads the saved level at `0x60a68018` and current level at
  `0x60a6801e`, retaining them in r6 and r5. The log formats loaded at
  `0x60a68030` and `0x60a6803e` label these “setting” and “current”.
  `0x60a68056..58` passes 0 to `0x60f0b2c0`. If positive and different,
  r5 is copied to r0 at `0x60a68066` and passed to `0x60f0b334`.
  The zero path selects `brightness_auto_title.settings` at
  `0x60a68236` and passes 1 to `0x60f0b2c0` at `0x60a68246..48`.

## Screen service entry points

The first four rows are the only new allowlist entries. The final row
is the existing status detector. The byte column gives the first eight
bytes at the even entry point.

| Purpose | Entry | Thumb pointer | Bytes |
| --- | --- | --- | --- |
| Set saved level | `60f0b334` | `60f0b335` | `ff 28 a8 bf ff 20 b0 b5` |
| Get Auto | `60f0b30c` | `60f0b30d` | `80 b4 04 4b 00 af 93 f8` |
| Set Auto | `60f0b2c0` | `60f0b2c1` | `b0 b5 8a b0 0d 4c 02 af` |
| Get current level | `60f08bb0` | `60f08bb1` | `80 b5 00 af 3f f4 56 fb` |
| Get saved level | `60f0b38c` | `60f0b38d` | `80 b4 04 4b 00 af d3 f8` |

- **Saved level.** `60f0b334..342` clamps signed r0 to 31–255.
  `60f0b344` loads r4 = `61bd5d08`. `60f0b348..34e` skips unchanged
  values. `60f0b358` executes `str.w r0, [r4, #196]`. The getter loads
  the same base at `60f0b38e` and uses `ldr.w r0, [r3, #196]` at
  `60f0b392`. The setter formats the value at `60f0b35e`, loads r1
  from `60f0b388` at `60f0b366` (`618fe5c0`, `persist.screen.brightness_value`),
  calls `608cf954` at `60f0b36c` and calls `60f090e0` with 1 at `60f0b372`.
- **Auto mode.** `60f0b30e..312` loads the same base then
  `ldrb.w r0, [r3, #193]`. The setter checks that byte against r0
  at `60f0b2c8..2ce`, skips equal values and executes
  `strb.w r0, [r4, #193]` at `60f0b2d8`. After formatting at
  `60f0b2de`, `60f0b2e6` loads r1 from `60f0b308` (`618fe5a0`,
  `persist.screen.auto_brightness`). Calls at `60f0b2ec` and
  `60f0b2f2` go to the same persistence and apply functions.
  `60f09116..11a` reads both fields and `60f09172` references
  `apply_brightness_settings`. The module uses no direct property,
  backlight, RAM or uORB writes. It reads the settings back because
  neither setter supplies a success code.
- **Current level.** `60f08bb4` calls `60b48264`, then `60f08bb8`
  loads `61bd5b80`. Both branches load `[r3, #20]` at `60f08bbc`
  or `60f08bc0`. The latter calls `60b48618` before returning.
  The island uses this getter only while Auto is on. If the sample
  is outside 31–255, it keeps the saved setting. The stock page also
  has a secondary estimate at `60a682a4..2b4` which the module does
  not need to call.

## Input and lifetime

The banner uses the existing LVGL objects and adds a thumb owned by the
track. It uses the existing foreground detector and timed banner animation.
Auto reads stop with the banner. The manual slider selects manual mode,
previews moves, spaces continuous writes by 80 ms and commits the release
position. A lost press discards an uncommitted preview. Dragging over the
other control cannot activate it. Touch resets the four-second countdown.

- `60a0a532..536` reads the active input device at `61b8d9b8 + 0x50`.
  `60a0a920` writes two 32-bit coordinates from offsets 44 and 48
  (`60a0a942..948`), or -1 for a non-pointer device. `60a5d930..936`
  reads the event code at offset 8 and masks it to 15 bits.
- `60a0aca0..aae` tests flag 8192 via `609ae48c` and skips the
  hit-test at `60a0ade0` when locked. Press and release use codes 1
  and 8 at `60a0af0c` and `60a0a36a`. Pressing and lost press use 2
  and 3 at `60a0ae64` and `60a0acc2` before calling `609af268`.
  The subsequent click (7 at `60a0a3b0`) cannot expand this banner.
- `609af390..3b4` registers object callbacks. `609b6d84..d8c` and
  `609b6a14..a1c` dispatch delete (35) for direct and recursive deletion.
  Module dismissal clears the root before deleting it. External deletion
  drops the timer and references without deleting the root again.

These are static firmware checks and host simulations. Physical display
response, appearance, and persistence after reboot still need a watch.
