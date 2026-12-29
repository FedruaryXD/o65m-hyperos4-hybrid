# QuickApps and tools audit

Reviewed 2026-12-30 against `48f98040` for REDMI Watch 5 eSIM, firmware 3.110.078. Changes are in the working tree for Coordinator review. No module, firmware variant, QuickApp manifest, shared SDK or release metadata changed.

This review covers reliability, data integrity, lifecycle handling and input errors. It excludes vulnerability discovery and offensive testing. It makes no security determination about SSRF, path traversal or XSS.

## Confirmed findings and changes

### QuickApps

The page tests execute the scripts from the actual `.ux` files with injected system services and manual timers in `scripts/quickapp_test_page.mjs`. The tests exercise lifecycle order and asynchronous completion without requiring a watch.

| Area | Observed failure and correction | Regression tests |
| --- | --- | --- |
| Store install | A download completing while hidden left the module busy with no pending result. Completion now releases failed requests or records a pending bridge request. Polling waits for the page to return. | `canopus_store/test/lifecycle.test.mjs` |
| Store OTA selection | The first package matching the variant could mask a later compatible baseline. Fractional byte counts also passed parsing and failed at staging. The parser requires integer sizes and the selector considers all eligible packages for the variant. | `canopus_store/test/store_core.test.mjs` |
| Store OTA controls | Two taps before the battery callback started two downloads. The page locks before asking for battery status and unlocks on missing, failed or throwing APIs and low battery. | `canopus_store/test/lifecycle.test.mjs` |
| Store OTA lifecycle | Hiding during verification or a clear delay cancelled the timer but left controls locked. Downloads completing while hidden also lost status. The page retains the verification request across hide/show, preserves failures and releases cancelled clear waits. Clear success requires `ota_cleared` and an explicit false staged flag. A missing status previously produced a false success. | `canopus_store/test/lifecycle.test.mjs` |
| Store I/O | A sliced file read was checked against its entire backing buffer. Verification now respects the view. Consumer exceptions inside parsing blocks also repeated callbacks or triggered another source fetch. Callbacks now run outside those blocks. | `canopus_store/test/store_io.test.mjs` |
| HRV | Incremental export sent all history despite displaying a smaller count. It now uses the same millisecond cutoff as the count. Full resend remains available. History drops malformed or undated entries, preserves the list on failed deletion, reports the failure and cancels the confirmation timer on destruction. Late mode/channel writes cannot restart hidden polling. | `hrv_quickapp/test/pages.test.mjs` |
| Debug | A sleep write completing after hide rearmed the acknowledgement timer. Scheduling and pending-read feedback now check visibility. The page uses file IPC with the agent and owns no TCP socket. | `debug_quickapp/test/lifecycle.test.mjs` |
| IPTV playlist and touch | Splitting at the last comma truncated titles. The parser now splits at the first comma outside single or double quotes. Gesture cancellation resets the double-tap sequence. | `iptv_quickapp/test/iptv_core.test.mjs` |
| IPTV playback | Saved zero volume reopened at 75. A rejected probe escaped as an unhandled promise. Late preference or playlist reads could reactivate keep-screen-on or polling after hide. The player now preserves mute, handles unavailable service, checks the current player instance, cancels the delayed toast and restarts on return. Empty playlists no longer request a screen wake lock. | `iptv_quickapp/test/pages.test.mjs` |

**SDK parity.** The reference is tracked under `canopus/modules/o65m-core-o65m/quickapp_sdk/o65m_core_sdk.js`. The direct path in the request is absent from HEAD. The Store, HRV and Debug working copies all match the reference Git blob `0af6810ec94b85b17481b172142648aab0425008`. IPTV has no copy. Comparison used Git objects for the module reference.

**HRV DSP and sensors.** The QuickApp uses daemon files for live readings and commands. The native daemon owns acquisition. The page releases its screen request and stops polling on hide/destroy. The available synthetic DSP tests passed. No DSP change was justified.

### Host tools

| Area | Observed failure and correction | Regression tests |
| --- | --- | --- |
| Recording ranges and uploads | Mixed-case range units failed and very long decimal fields could raise during conversion. Invalid ranges now return 416. Conflicting body lengths could overwrite partial data before failing. Resume could leave stale trailing bytes. The handler validates lengths before opening the partial, truncates at the resume offset and lets the base HTTP handler send the single 100 Continue response. | `rec_export_server/test_rec_handler.py` |
| Proxy error handling | Malformed hosts or ports could fail outside error handling. HTTP errors retained their response stream, HEAD errors carried bodies and a timeout after headers appended another HTTP response to media. Invalid targets return 400, HTTP errors close, HEAD suppresses the body and interrupted streams end without another status line. | `rec_export_server/test_rec_handler.py` |
| HRV export server | A malformed record could produce 500 after writing earlier daemon rows, or enter a pending export batch. Both routes check record shape and timestamp validity before accepting the batch and return 400 on failure. | `scripts/test_hrv_input.py` |
| HRV JSONL and V6 | Bad UTF-8 aborted the file, out-of-range times aborted conversion and very large integers failed float conversion. Both readers isolate bad lines. Invalid end times allow the existing sleep-start/date fallback. Invalid numeric metrics become missing values. | `scripts/test_hrv_input.py` |
| HRV dashboard | One bad CSV timestamp or malformed session could prevent valid siblings from appearing. Metadata parsing skips invalid times and tolerates missing or mistyped fields. Detail reads now accept the same UTF-8 BOM as indexing and preserve original session indices. | `scripts/test_hrv_input.py` |

The embedded worker in `scripts/build_docs_site.py` already uses a raw Python string. Compilation with `SyntaxWarning` treated as an error passed. The docs generator and feedback worker needed no edits.

### Rust packer

Four regressions failed before the fixes in `tools/o65m-pack/src/romfs.rs` and passed afterward.

- A partial node header could panic while searching for its name. Fixed header and padded name bounds are checked before slicing. The integer reader also handles an unrepresentable end offset.
- A file could extend past the declared filesystem into valid partition padding. Parsing now uses only `full_size` bytes and checks file length against remaining bytes. The test covers the exact partition ceiling and one byte over.
- Each directory had its own visited set. Two directories could reuse the same entry list. One set now covers the whole traversal.
- Transforming missing or wrongly typed `appList` metadata silently produced an empty catalog. The transform now rejects it before pruning, consistent with verification.

The AP and sensor paths verify stock blobs before the parallel patch routines. The QuickApp ceiling matches the Python packer at 9,304,064 bytes. No AP, sensor or ZIP changes were made.

## Verification

All requested commands exited 0. Node was v26.15.1 and Python was 3.15.3. Cargo used the existing lockfile and offline cache with its target directory outside the checkout.

| Check | Result |
| --- | --- |
| QuickApps and feedback worker | 78 tests, 74 passed, 4 skipped, 0 failed. Node emitted module-type detection warnings. |
| Docs site, store manifest and release notes | 14 passed. The standalone docs gate also passed its 3 tests. |
| Python compilation | All five files passed both ordinary compilation and strict SyntaxWarning compilation. |
| Offline Rust packer | 14 passed, including 4 new tests. |
| New Python host regressions | 10 passed without network access. |
| Existing recording, dashboard and open-export suites | 26 passed using a temporary in-memory HTTP transport. Direct HTTP tests could not bind 127.0.0.1 in this sandbox. |
| Working tree | `git diff --check` passed. No staged changes. |

The four skipped HRV replays require private fixtures `hrv_raw_20261212_163846.json`, `hrv_raw_20261212_170519.json` and `hrv_raw_20261212_201143.json`. The in-memory transport replaced server binding and HTTP connection I/O while retaining the real parsers, handlers and test assertions. Live sockets, watch hardware, signed QuickApp builds and production firmware images were not exercised.

### Reproduction

```sh
node --test canopus_store/test/*.test.mjs debug_quickapp/test/*.test.mjs hrv_quickapp/test/*.test.mjs iptv_quickapp/test/*.test.mjs scripts/test_feedback_worker.mjs
python3 -m unittest scripts.test_build_docs_site scripts.test_build_canopus_store_manifest scripts.test_generate_release_notes -v
python3 -m py_compile rec_export_server/rec_server.py scripts/hrv_export_server.py scripts/hrv_dashboard.py scripts/hrv_open_export.py scripts/build_docs_site.py
python3 -Werror::SyntaxWarning -m py_compile rec_export_server/rec_server.py scripts/hrv_export_server.py scripts/hrv_dashboard.py scripts/hrv_open_export.py scripts/build_docs_site.py
cargo test --manifest-path tools/o65m-pack/Cargo.toml --offline
python3 -m unittest rec_export_server.test_rec_handler scripts.test_hrv_input -v
```

The original integration suites use loopback listeners when run directly.

```sh
python3 -m unittest rec_export_server.test_rec_server scripts.test_hrv_dashboard scripts.test_hrv_open_export -v
```
