# Feedback #35 · VibMusic 1.2.0 installation reboot

**Verdict — high confidence from the actual package and firmware.** The prebuilt ships an ARM `ET_REL` with **`e_entry = 0` and no `module_initialize`**. After successful relocation, o65m's stock `insmod` executes `BLX (textalloc + e_entry)` without setting bit 0. The allocated text base is aligned. Branching to that even address on Cortex-M55 causes an invalid instruction state fault before registration, player activation, library scanning or media playback. This explains why pressing Install can immediately reset the watch. The report contains no fault dump or package hash, so the exact reset on the reporting unit remains unconfirmed. No watch was loaded with the suspect image.

**Recommendation.** Keep the archived package for diagnosis, suspend distribution of `vib_player`, and use `music_player` for local playback. A new upstream build is required. The changes here prevent installation through updated distribution and bridge paths. They do not repair the archived player.

## Artifact identity

The complete [module directory](../canopus/modules/vib-player-o65m/) contains only `Canopus.toml` and `vib_player-1.2.0.canopus`. There is no README, Cargo workspace, Rust source or original build script. The manifest points at a finished package. CI formerly copied it and ran `package verify`. The archive names Canopus 0.2.1 and SDK `e621ca15b7855d269a371e82835460049c535df0`. The read-only local Canopus checkout is `feat/o65m` at `55e4a77b`, a different revision. Separate local VibMusic source fragments lack the crate manifests and entry implementation. They cannot reproduce this build.

| Evidence | Bytes | SHA-256 |
| --- | ---: | --- |
| Original tar | 426,496 | `75e9e6b41612a5f54ba7cf5d5ba27a28af36fe79dc63be8e1d7b2b9214516c13` |
| Extracted `module.elf` | 422,272 | `f0a8f20438d5bdddf24c7fe60c13aca573176d4b9249640da2c9f8ac1f532403` |
| CMI2 receipt | 176 | `4911c42445191712c2869adafea0ddf6b487e440c79550d72d65919b45a842ef` |
| Stock `3.110.078/vela_ap.bin` | 21,979,136 | `5854008a0df5e2d2a04e0dc1187403bcbf56c7b0254d6c5d589cbb311457f400` |
| Repository `canopus/canopus_supervisor.elf` | 119,384 | `c7aa2219595d0f9c77f7175baec38dcb17f8911e75338261c89f60367565870a` |

The third tar member is the 1,006-byte `manifest.json`. Target `redmi-watch-5-esim-3.110.078`, firmware digest, artifact length and digest, module ID, generation/version code 27 and lifecycle 1 agree where represented. The package declares ABI 2 and `resident-after-activation`. Its `reboot_required` field describes lifecycle semantics. There is no reset command in this installation sequence.

## Decisive call path

1. [Store](../canopus_store/src/common/store_io.js) downloads, checks length and SHA-256, moves the file to `internal://files/stage/vib_player.canopus` and writes the install command. [Bridge](../debug_bridge/canopus_store_bridge.c) checks SHA-256 again, streams the target ELF and CMI to `/data/canopus/inbox/vib_player.{ko,cmi}.next`, then calls `finish_install_cpc2`. INSTALL (2) carries the NUL-terminated ID, ENABLE (3) records boot intent, and ACTIVATE (11) normally loads immediately. An update already requiring reboot can defer that load. Native stages (13) follow completion.
2. In the SDK, `manager/service/canopus_supervisor_platform.c` routes device writes through `sup_control_write`. `sup_stage_verify` and `sup_verify_kind` validate the receipt, target, firmware, ID, size and digest. `sup_load_module` rechecks generation and lifecycle, sets the loading slot, and calls stock `insmod(path, name)`. The repository Supervisor independently confirms this at `.text+0x7cde`, with literal `0x605c36a9` at `+0x7d10`. The alternate Canopus loader in `runtime/loader/` does iterate constructors, but this target uses stock modlib.
3. In the SHA-matched AP at base `0x605c0000`, `0x605f91ec` reads the ELF32 header into load info at +0x20. The header checks at `0x605f95e8` and `0x605f7998` accept the type, ARM machine, class and byte order without checking Thumb entry parity. `insmod` calls load at `0x605c36f2` and bind at `0x605c3700`. The next instructions establish the failure.

| AP address | Observed operation |
| --- | --- |
| `0x605c370a–10` | Load text base from `[r7]`, entry from `[r7,#0x38]` (0x20 + ELF offset 24), add into r3 |
| `0x605c371a–28` | Read type from `[r7,#0x30]`, branch on type 1 to `0x605c37a2` |
| `0x605c372a–60` | Type 3 (`ET_DYN`) array loops, skipped for type 1 |
| `0x605c37a2–aa` | Pass modinfo in r0, **`blx r3` at `0x605c37a6`**, test signed return value |

4. A valid initializer writes the 40-byte CMR1 frame to `/dev/canopus`. `canopus_supervisor_register_descriptor` checks the loading slot, ID, target and descriptor. Only READY proceeds to `descriptor->activate(ctx)` in `manager/service/canopus_supervisor.c`. `prepare` must be present but is not called here. A missing descriptor after a normal return would produce a load error. The invalid-state branch precedes that recovery path. See also [bring-up §2](CANOPUS-O65M-BRINGUP.md).

## ELF and memory comparison

The reference is a fresh warning-free [music_player 1.3.4](../canopus/modules/music-player-o65m/) build with the local CLI. Both images are little-endian ELF32 ARM EABI5 relocatables with no program headers. Sizes below are bytes. Section counts include the null section.

| Field | VibMusic 1.2.0 | Music Player 1.3.4 |
| --- | ---: | ---: |
| Tar / ELF | 426,496 / 422,272 | 80,384 / 76,284 |
| ELF flags | `0x05000200` soft float | `0x05000400` hard float |
| Entry / initializer symbol | **0 / absent** | **0x115 / 0x115** |
| Sections / alignment of allocated sections | 16 / 4 or 8 | 195 / 4 or 8 |
| AX PROGBITS text | 117,012 | 32,898 |
| RO PROGBITS | 135,262 | 3,860 |
| Writable PROGBITS / NOBITS BSS | 1,228 / 1,420 | 0 / 53,896 |
| INIT_ARRAY / FINI_ARRAY / ARM_EXIDX | 8 / 4 / 0 | 4 / 0 / 720 |
| Verifier resident total | **254,934** | **91,378** |
| Modlib non-writable / writable after padding | 252,280 / 2,660 | 37,480 / 53,900 |
| Undefined symbols / REL entries | 0 / 4,104 | 0 / 1,403 |
| Descriptor bytes / ABI / flags | 152 / 2.0 / 0x3d | 152 / 2.0 / 0 |

**Allocation.** For these images the loop at `0x605f92de–9336` partitions SHF_ALLOC by SHF_WRITE, aligns each cursor to `sh_addralign`, then adds the section size rounded to four bytes. ET_REL allocates the two regions separately via `0x6060df2c` at `0x605f94b2` and `0x605f93ea`. NOBITS is zeroed. VibMusic therefore needs 254,940 bytes plus allocator, binder and runtime costs. Binding uses a 2,048-byte REL window and a symbol cache. The 422,272-byte file size includes nonresident relocation, symbol and string tables.

The SDK allows 16 module slots and a 4 MiB artifact transport bound. The target profile has `max_size = 0`. There is no demonstrated fixed per-module resident cap here. A separate local `o65m_core` 1.5.23 artifact totals 547,462 allocated bytes with entry 0x1b9. This cannot establish contiguous free heap on the reporter's watch. The [firmware patch](../scripts/patch_o65m_3110078.py) covers executable heap in Region 1 (`0x61a5f8c0–0x63d73fff`, XN/PXN cleared on patched builds). That span is not a free-memory measurement. There is no fixed virtual text placement or evidence of an overlap. Allocation failure branches to cleanup at `0x605f93f8`. Memory pressure remains possible but is unnecessary to explain this failure.

**Relocations.** Counts in VibMusic / Music Player are ABS32 886 / 22, TARGET1 2 / 1, THM_CALL 2,518 / 257, THM_JUMP24 376 / 36, THM_MOVW_ABS_NC 161 / 499, THM_MOVT_ABS 161 / 498 and PREL31 0 / 90. Firmware dispatch at `0x605f79d8` maps VibMusic's types 2/38 to `0x605f7b70`, 10/30 to `0x605f7b7c`, and 47/48 to `0x605f7b10`. Python checked relocation write bounds and defined symbols. All 2,894 branch relocations target odd function symbols in the same text section, with maximum site-to-symbol distance 114,612 bytes. All 858 function symbols are odd. No long-branch veneer or external import is needed. ELF header offset 24 has no such relocation.

**Constructors and ABI.** VibMusic's array points at `canopus_module_entry` (0x1) and `lyra_mod_ctor` (0x4fbd). Both contain or reach CMR1 registration. Fini points at `canopus_mod_dtor` (0x119). The first entry is a void constructor, and the second initializes Rust state. Setting the header to 1 would neither implement the signed initializer contract nor run both paths. Patching bytes would also invalidate artifact and receipt hashes.

The descriptor at `.rodata+0x1dc88` (file 0x3a5d8) says **1.1.0 / vibmusic-1.1.0** despite the 1.2.0 package. This is a separate provenance defect. The loader checks the numeric receipt version and NUL termination, without comparing that display version to the package. ARM-target `sizeof` probes gave descriptor 152, context 96, services 64, UI entry 40, launcher entry 20, CMR1 40 and CMI2 176. The repository Supervisor at `+0x11594` requires 152, ABI 2.0 and flags within 0x7f. The five required callbacks relocate to 0xd4fd, 0xd235, 0xd4dd, 0xd4dd and 0xd785. Staged publication is 0xd525. ID and target match. The aligned descriptor scan found only the known `i-wa` word 0x61772d69 at +0x60 in each descriptor. VibMusic .data has no range hits. Its merged .rodata has SHF_STRINGS, so a verifier pass alone cannot audit its contents.

**Firmware references.** Both guard reads (`0x616ef049`, `0x616ef222`) match the generated configuration and actual `3.110.078` bytes. The CMR1 calls use o65m open/write/close at `0x60b75ffd`, `0x60b77a05` and `0x60b728b5`. Of 44 distinct 0x60/0x61 text literal values, 43 match local target or module JSON, including heap malloc `0x6060df05` and aligned RAM style `0x61ba52c0`. The remaining `0x609b21b5` points to a real function prologue at `0x609b21b4` following a return in this AP. Its exact semantics are unproved. No evidence of a foreign target or unmapped early call surfaced. Computed addresses and all later UI paths cannot be certified statically. The two observed volume calls explicitly move the argument to s0 before calling `0x60d8f929` at +0x9cfc and +0xcbb8, so the soft-float flag alone does not establish an FFI failure.

**Secondary hazards for upstream.** The Supervisor load frame is 272 bytes and stock insmod saves 168 bytes including registers. The player activation prologue saves 56 bytes, allocates 320 and 280 bytes dynamically and calls audio start at +0xd3ac. Audio start calls LVGL timer creation directly at +0x8e3a with a 50 ms period. The bridge path supplies no UI-thread guarantee. Its tick callback (+0x8e58) consumes 4,408 bytes before callees, including 0x1100 + 0x14 locals and 36 bytes saved. Two sort routines (+0xbd8, +0xe384) exceed 4 KiB each and staged publication uses 584 bytes. These exceed the project's 512-byte frame rule. The shell's 4 KiB stack and the SDK boot constructor's 7.9 KiB comment do not measure the live bridge or miwear stack. Music Player uses managed UI and on-demand service timers. The large frames are downstream of the invalid branch.

## Store replay and containment

The 10-byte ID, 24-byte filename and 124-byte command (request ID `audit-35`) fit the bridge's 32/96/512-byte buffers. The JS cap is 2 MiB. The JS hash operation holds a 426,496-byte input and a 426,560-byte padded copy, so constrained QuickJS memory is a separate consideration. The bridge uses a static 8,192-byte streaming buffer. WAMR's 16 KiB heap setting is not a package or native module size limit.

I ran the actual Store JS verification and command builder with the two packages, then instantiated the WASM binaries under Node with in-memory files and a mock `/dev/canopus` returning completed responses. No ARM payload ran. The original tracked WASM and a fresh pre-change source build both sent requests 2, 3, 11, 13, 13. VibMusic frames measured 47, 46, 46, 40, 40 bytes, well inside the 164-byte request buffer. The pre-change source build produced byte-identical ELF and CMI. The guarded bridge returned `unpack_failed / -35` with **zero CPC2 requests** for VibMusic and preserved all five requests for Music Player. This isolates a reproducible loader defect without relying on a guessed filename, tar limit or reboot command.

| Change awaiting review | Coverage and tradeoff |
| --- | --- |
| Hold `vib_player` by ID, omit release asset and release notes, skip prior catalog entry on fresh selective publication | Prevents a rename or version bump from silently relisting an unreviewed build. Requires explicit reinstatement. Replaying a catalog containing the hold fails closed to avoid reintroducing it. |
| Check every newly built CI package with `check_o65m_entry` | Fails the build on missing/duplicate target ELF, wrong basic header or even entry, including other modules sharing a faulty toolchain. This check cannot certify that an odd offset actually points to a correct initializer. |
| Check the same header while extracting normal, preinstalled and MASS modules | Updated bridge stops before INSTALL. MASS checks during validation before writing resources. The Store explains -35. The rebuilt tracked WASM is 40,289 bytes, versus 39,832 from prior C and 9,760 for the stale tracked binary. CI already compiles the C source. |
| Retain the original tar unmodified | No recall of prior GitHub assets, cached catalogs or already enabled modules. Old bridge builds, direct pushes and boot restore can bypass these protections. An updated catalog alone cannot protect every path. |

**Coordinator decision.** An ID hold plus bridge validation is safer than a warning that still permits a one-tap fault. Publish a clean catalog when authorized and withdraw old links where possible. If the hold is narrowed to the exact digest, repacked equivalents may reach older watches. A durable upstream fix belongs in the SDK verifier and Supervisor before every stock load, including restore. No release, deployment or device action was performed here.

**Reinstatement criteria.** Obtain the original crate and build inputs. Ensure the o65m C shim defines `CANOPUS_SUP_ET_REL_ENTRY`, root `module_initialize` through section GC, and use the final text symbol's Thumb value as `e_entry`. Consolidate initialization and CMR1 registration, fix the stale descriptor, reduce stack frames, and dispatch LVGL work on miwear. In the inspected SDK, `cli/canopus/src/project.rs` calls `patch_et_rel_entry` in the C path. Its Rust link path returns without that call, and roots only the descriptor and stop symbol explicitly. This is a plausible build mechanism, not proof of the separate upstream SDK revision. Verify a new version and code greater than 27, receipt and ABI, then exercise cold install, activation, audio callback stack headroom, update, disable and restore on a recoverable test watch. Restore the release build, required asset, published module list and catalog only after review.

For confirmation from an existing incident, collect the exact package hash, Supervisor version, boot log, `store_status.json`, and any `/data/canopus/load.vib_player.dirty` or -28 isolation result. A fault record with INVSTATE (CFSR bit 17), possibly escalated to HardFault, an even destination near the allocated text base and return LR near `0x605c37a9` would corroborate this diagnosis. A breadcrumb alone covers more than the entry call. Do not retry the bad package to obtain evidence.

## Reproduction and validation

From the repository root with the local Canopus SDK and Homebrew LLVM on PATH, the following checks use the original package without modifying it.

```sh
export CANOPUS_ROOT=/Users/vvvv/redmiwatch5esim/Canopus
export PATH=/opt/homebrew/opt/llvm/bin:$PATH
bin="$CANOPUS_ROOT/target/release/canopus"
target=redmi-watch-5-esim-3.110.078
pkg=canopus/modules/vib-player-o65m/vib_player-1.2.0.canopus
out=/tmp/vib_audit
mkdir -p "$out"
tar xf "$pkg" -C "$out"
elf="$out/artifacts/$target/module.elf"
"$bin" package verify "$pkg"
"$bin" verify --target "$target" "$elf"
llvm-readelf -hSWsr "$elf"
llvm-objdump -dr --mcpu=cortex-m55 "$elf"
llvm-objdump -dr --mcpu=cortex-m55 canopus/canopus_supervisor.elf
ap=/Users/vvvv/redmiwatch5esim/3.110.078/vela_ap.bin
shasum -a 256 "$ap" "$pkg" "$elf"
llvm-objcopy -I binary -O elf32-littlearm -B arm \
  --rename-section .data=.text,alloc,load,readonly,code,contents "$ap" "$out/ap.elf"
llvm-objdump -D -j .text --triple=thumbv8.1m.main-none-eabi --mcpu=cortex-m55 \
  --adjust-vma=0x605c0000 --start-address=0x36a8 --stop-address=0x37e0 "$out/ap.elf"
ref=canopus/modules/music-player-o65m/Canopus.toml
CANOPUS_WERROR=1 "$bin" build --manifest "$ref"
"$bin" package --manifest "$ref" --output "$out/music_player-1.3.4.canopus"
"$bin" package verify "$out/music_player-1.3.4.canopus"
```

- Both original VibMusic verification commands passed, including 0 undefined and no CAN-P1-011 error. The original manifest cannot build or repackage from source here. The CLI requires Cargo.toml for Rust and packaging needs a built ELF. The reference build, package and verification passed. Local archival Music Player 1.3.4, Core 1.5.23, Sleep 2.2.2 and Astrolink 0.1.4 packages also passed the new entry check. A separate scratch build of Astrolink 0.1.5 was blocked by missing generated ASTROLINK constants in the local SDK. The complete release workflow remains unverified.
- The host bridge suite, WASM build with warnings as errors, 15 Store JS tests, 35 manifest/release/site tests and 3 docs tests passed. Scratch evidence in `/tmp/vib_audit` includes `stats.py`, `addrs.py`, `bridge.mjs`, disassemblies and the pre-change bridge builds. Node replay uses mocked device responses and does not simulate NuttX or timing.
- `python3 scripts/preflight_o65m.py` with locally available PyYAML passed 17 manifests, 5 workflows and all 4 host C suites. Overall exit 1 came from localhost bind permission errors in `test_hrv_dashboard.py` and `test_hrv_open_export.py`. The optional Unicorn startup suite was skipped.
