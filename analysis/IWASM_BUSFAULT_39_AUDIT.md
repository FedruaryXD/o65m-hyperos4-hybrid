# Feedback #39 • iwasm BusFault on o65m 3.110.078

**Confirmed fault:** NuttX called `strlen(0x6b33ad25)` while copying the environment for a spawned child. **Most likely guest:** the separately staged `debug_agent.wasm`. Its old clock and spawn calls reproduce the timestamp alias and all six argument offsets. The tail omits the guest path and file contents, so the exact deployed build and preceding event remain unconfirmed.

## Evidence

Sources are `crash_39_tail.txt` (AP task 264, TEE REE register dump and AP stack), [the WAMR inventory](NATIVE-DEBUG-AND-WAMR.md) and direct Thumb disassembly of stock `vela_ap.bin`, base `0x605c0000`, SHA-256 `5854008a0df5e2d2a04e0dc1187403bcbf56c7b0254d6c5d589cbb311457f400`. Function roles below are recovered from calls, literals and the native table. Odd return addresses include the Thumb bit.

| Dump word | Containing function or role | Instruction evidence |
|---|---|---|
| PC `605f57ee` | `strlen` at `605f5740` | `bic r1,r0,#7` then unaligned path `ldrd r2,r3,[r1]` |
| LR `605c07ef` | Environment duplication at `605c0788` | `605c07e6` loads `[r5,#-4]!`, `07ea` calls strlen, then allocates length + 1 and copies |
| `605c8911` | Task initialization at `605c88e4` | Loads envp into R1 and calls `605c0788` |
| `60b9c08f` | Module execution at `60b9c01c` | `binfmt_execmodule.c` literal, passes R10 as envp to task init |
| `60b9c239` | Binary load/spawn at `60b9c1d8` | Calls `60b9c01c` with spawn flag 1 |
| `605c994f` | Native `posix_spawn` at `605c991c` | Calls `60b9c1d8` |
| `607cf20d` | WAMR spawn wrapper at `607cf1e8` | Calls `605c991c` at `607cf208` |
| `607c8e6b` | ARM native-call trampoline at `607c8de4` | `blx r12` |
| `607e38d5` | WAMR native dispatcher at `607e3298` | `blx r3` via `61a64044` → `607c8de5` |
| `607cf1e9` | **Function pointer** in dispatcher frame | NativeSymbol `61a639a4` names `posix_spawn`, signature `(*$**$$)i` at `611e1240` |
| `607d2423` | Interpreter import handling at `607d239c` | Calls `607e3298` |
| `607d2923` | Bytecode interpreter at `607d2508` | Calls `607d239c` |
| `607d8a67` | Interpreter call setup at `607d887c` | Calls `607d2508` |
| `607e1ea7` | WASM call helper at `607e1e7c` | Calls `607d887c` |
| `607e3c19` | Runtime WASM invocation at `607e39fc` | Calls `607e1e7c` |
| `607d1a5b` | Application main dispatcher at `607d18b4` | Looks up `main`, calls `607e39fc` |
| `607d0711` | `iwasm_main` at `607d0200` | Calls `607d18b4`, built-in entry `607d0201` |

The TEE reports a precise data fault (`CFSR=8200`, `BFAR=6b33ad20`), exactly R0 rounded down to eight bytes, with R4 = 5. The AP escalation reports `8300`, BFAR zero and PC recovery via R12. Both register dumps agree on PC/LR. The assertion at `m1_irq.c:369` reports the fault.

## How the timestamp became a pointer

1. WAMR processes `*` and `$` at `607e37f4` and `607e3880`. With bounds checking, `607e0194` adds the guest offset to the memory base even for zero. The alternate branch at `607e01be` special-cases zero. Guest C NULL can therefore be a valid native address.
2. Old agent wake/retry code called `time(NULL)`. NativeSymbol `61a62c44` is `(*)I`. Wrapper `607cd5fc` forwards the translated pointer to `6060777c`, which stores **eight bytes** at `60607794` on success. At the crash second this produces words `6b33ad25 00000000` at guest offset zero.
3. The old spawn passed four NULLs. The marshalled block at `6301b7e8` holds exec-env, PID pointer `6302c450`, path `6301c49a` and actions `6301bf78`. At `6301b788` attributes, argv and envp all equal `6301bf78`. The wrapper forwards vector elements unchanged. R5 equals that base in the faulting loop. NuttX sees a one-entry environment whose first string pointer is the low timestamp word and whose terminator is the high word.
4. Subtracting the base gives PID offset `104d8` and path offset `522`. An offline mock replay of pre-fix agent source with LLD `--no-stack-first` yielded exactly `(104d8,522,0,0,0,0)` in hex, path `/bin/sh`, and `envp[0]=6b33ad25`. The original tracked agent also reproduced the alias with different offsets. No network or shell ran.

The earlier `6b33acf2` (12:52:02 UTC, 51 s earlier) appears at `6301bda0/bdb0/bdc0` in the loader's file metadata. With saved R7 = `6301bcf8`, `607d0382` passes R7 + 0x88 to fstat and `607d039c` reads size at R7 + 0xa0. Both that field and the mapping length are `0x2576` (9,590 B). This differs from the original tracked agent (9,682 B) and UI Boost (5,556 B). The file dates alone cannot establish process age or a guest stat ABI error.

## Source and build audit

The four requested C files use direct `env` imports. None calls guest stat/fstat, clock_gettime, ioctl or printf-family functions. No mismatched format, uninitialized pointer or buffer overrun was identified on this path. The AP SP is 0xf678 above the reported base. The built-in stack field is 0xffff and the two instantiation arguments are 0x10000 and 0x4000. The launcher’s `--heap-size` is separate from the C stack in linear memory. There is no evidence of stack exhaustion.

| Guest | Findings and disposition |
|---|---|
| Store bridge | No clock or spawn. Bounded I/O, rename/unlink paths, 16-byte screen event, 24-byte pollfd. Largest observed wasm32 frame 3,696 B. Unchanged. |
| HRV | Same clock write risk, no spawn or evidence of shared guest memory. Uses 16-byte timeout, 24-byte pollfd and 16/24-byte sensor records. Fixed clock storage and legacy migration's missing create-mode pointer. |
| UI Boost | Same spawn alias risk, no clock import. Fixed all four optional pointers. Screen and poll layouts match the store. |
| Boot init | Only open/read/write/close. Static 4 KiB database buffers, 40-byte request and 36-byte reply read into 64 bytes. Unchanged. |
| Debug agent | Only reviewed guest combining both calls. Fixed both, plus UBSan-confirmed overflow parsing long ports and negating INT_MIN. |

[Shared helpers](../debug_bridge/o65m_wamr.h) supply an aligned int64 slot, zero actions head, zero attributes through word +0x10 and empty vectors. The open wrapper loads mode through a pointer at `607cf192`. All create calls now supply mode storage. Non-create opens ignore mode. Large scratch arrays in the three modified single-threaded guests now use per-instance static storage. All three compile with `-Wframe-larger-than=511 -Werror`.

[Release CI](../.github/workflows/build-release.yml) builds wasm32 with `-nostdlib -Wl,--no-entry,--export=main,--allow-undefined`, using `-Os -fno-builtin` except boot init (`-O2`). [build-all](../tools/o65m-pack/src/main.rs) embeds HRV, boot init and store. UI Boost and the separately staged agent ship in the developer bundle. An existing staged agent needs its own update. The checked-in store WASM predates current imports such as rename. It was left untouched.

## Verification

- Homebrew Clang/LLD 23.1.8 rebuilt only agent, HRV and UI Boost. Repeat builds matched byte-for-byte. `node scripts/test_iwasm_busfault.js` passed with a sentinel at offset zero and mocked imports.
- Existing boot, store and UI host suites plus the new HRV suite passed with ASan/UBSan. UI now checks spawn arguments. HRV checks migration mode and 64-bit time. Docs tests passed.
- Repo preflight passed manifests, workflows and all five C suites with local PyYAML available. Two Python HTTP tests could not bind loopback in the sandbox. Optional Unicorn test skipped. No hardware reproduction or post-fix device run.
