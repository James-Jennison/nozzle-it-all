# Combined slicer: upstream Orca 2.5.0 base + Snapmaker/Nozzle features (rev 2, rechecked)

## Starting facts (verified against both trees)
- Base: upstream `v2.5.0-alpha` (2026-10-14, 3,052 commits past v2.4.2). Worktree `/mnt/faststorage/Combined-Orca`, branch `combined/orca-2.5-nozzle`.
- Feature source: `Snapmaker-Orca/nozzle-advanced-workspace` (NAW). Forked from upstream 2025-10-02; 6,897 upstream commits behind; 794 own commits (Snapmaker team ~514, you 213, rest other). 526 files changed under `src/`, +154,882/-14,373. A merge is not workable, hence port-forward.
- Build: gthost Docker image `combined-orca-tools` (Ubuntu 24.04 deps + ninja, texinfo, gettext, bison, flex, **nasm** for 2.5.0's new FFmpeg dep); run with `--userns=host --user $(id -u):$(id -g)`; `./build_linux.sh -dsr`.

## Recheck log: what the first draft got wrong
| First-draft claim | Reality |
|---|---|
| Upstream has no U1 profiles | **Wrong** (truncated listing). Upstream 2.5.0 ships U1: 7 machine, 63 process, 118 filament. |
| Wave 2 = a handful of U1 slicing fixes | **Understated.** Snapmaker's team rewrote core slicing: `GCode.cpp` (20 commits, 7.9k lines churn), `WipeTower2.cpp` (16), `PrintObjectSlice.cpp` (3), plus a whole **mixed-filament** feature. See Wave 2. |
| Troubleshoot Center is yours to port | Upstream 2.5.0 already has `TroubleshootDialog` (1,468 lines; NAW's is 1,340). Same name, diverged. Take upstream's, then diff for log-management extras. |
| Optimized Gyroid, relative bridge angle are native upstream | **Confirmed**: options `gyroid_optimized` and `relative_bridge_angle` exist upstream with the same names. |
| CGAL repair is native upstream | **Confirmed** (`FixModelByCgal`). Your paint-preservation delta still to be diffed. |
| Filament library glue is yours | Upstream has filament-library support in `Preset.*` / `PresetBundle.cpp`. Port only your picker changes. |
| UI layer (NativePrinterPanel) depends on dropped Flutter/cloud stack | **Mostly independent**: NativePrinterPanel needs `libslic3r/U1PrintTask` only; DeviceWorkspace needs `PrinterWebView` (upstream has one) + WebKit. But `PrinterSnapshot`, `DeviceWorkspaceState`, and `SSWCPProtocol` sit in libslic3r and must be sorted individually. |

## Drop
| Item | Why |
|---|---|
| CGAL repair (keep a paint-preservation diff check), optimized Gyroid, relative bridge angle | Native in 2.5.0. |
| Snapmaker cloud login, Flutter UI, SnapLog, session/refresh/disconnect fencing (~45 commits), Flutter-only theming | Off in your `NOZZLE_STOCK_U1=OFF` build. Not ported. |
| Duplicate profile data | Take upstream's U1 data as-is. |

## Waves (each builds and runs before the next)
0. **Foundation** (in progress): worktree done; gthost baseline build of untouched `v2.5.0-alpha` running; then smoke test.
1. **U1 profile reconciliation (data only)**: after upstream as-is, review NAW-only files: 0 machine, 18 process, 218 filament vs upstream-only 1 / 40 / 158. Port genuine fixes only. Device-sync data files (`filament_allow_list`, `filament_compatibility`, `filaments_colours`, `filament_hot_bed_nozzles`) go with Wave 4.
2. **Core slicing triage (the big one)**, one decision per feature, none ported blind:
   - **Mixed filament**: Snapmaker has its own (`libslic3r/MixedFilament.*`, `filament_mixer*`, modes Ratio/Cycle/Match/Gradient, 3,426-line dialog); upstream 2.5.0 has a *different* implementation (`FilamentMixer.*`, `ColorDecomposeRecipe`, 1,850-line dialog). Same feature, two designs, and projects (3MF) will not match. **Decision needed: keep upstream's, or port Snapmaker's (and what to do about project compatibility).**
   - Wipe tower (square tower, brim/chamfer, out-of-bounds fixes, filament-extruder map), top cover, bed-temperature max over mixed filaments, flow compensation model: check each against upstream's current `WipeTower2` / `GCode`; port only what is still missing.
   - Fill Bed enhancements (upstream has Fill Bed in `CloneDialog`).
3. **Printer connectivity**: `Utils/MQTT`, paho (not in upstream deps), `U1LanPrintHost`, `U1SendDialog`, `U1PrintTask`, `TimeSyncManager`. Upstream already has `Moonraker.cpp`, `MoonrakerPrinterAgent`, `CrealityPrintAgent` and a PrintHost agent layer; NAW adds `MoonRaker.cpp` (case clash) and `MoonrakerLive`. Adapt to the agent layer rather than overlaying. Highest merge risk.
4. **Your UI layer**: `NativePrinterPanel`, `DeviceWorkspace`, LAN camera (MJPEG/WebRTC), toolhead filament view/edit, `filamentsync` (17 files), `Timelapse`, `PrinterSnapshot`, TLS verification (upstream still has a CA-bundle prompt and a `VERIFYPEER 0` path in `Http.cpp`), Snapmaker misc (`FileDecrypt`, `Frustum`, `CpuMemory`, `ThumbnailView`, `SliceModePopup`) only if wanted.
5. **Identity**: `NOZZLE_BRANDING`, workspace session bridge (`NozzleSession`), setup-wizard rebrand.

## Three sources, not two (added after a gap was found)
The recheck originally compared NAW only against **SoftFever upstream**. Snapmaker's own repo (`Snapmaker/OrcaSlicer`, remote `origin` in `Snapmaker-Orca/OrcaSlicer`) was not checked. It has moved since NAW's base `cbf7bbb0b3`: **84 commits, 168 src files, +15,038/-2,006 lines** (to 2026-10-15), including U1 exact capped tool change/end lift for print-by-object (#958), first-layer travel accel/jerk fix (#980), tree-support manual-mode fix (#995), nozzle flow-rate regrouping fix, HF-nozzle optimizations, and a merge of upstream Orca into their tree (2026-09-30).
- **A. Upstream Orca 2.5.0** = the base.
- **B. Snapmaker origin/main** = the authoritative source for Snapmaker-team features (U1, mixed filament, wipe tower). Port Snapmaker-team features from B, not from NAW's older copies.
- **C. NAW (your layer)** = only the 213 codeframe78 commits and the Nozzle build options.
Wave 2/3 triage must classify every item against A and B. Done: see 'Snapmaker 84-commit review' below.

## Snapmaker 84-commit review (done; method: 4 independent code-reading reviews + my spot-checks)
77 non-merge commits; 46 touch code, rest installer/Flutter/mac packaging. Reviewers read code by symbol (not patch-apply). Items marked (spot-checked) were re-verified by me directly in the 2.5.0 tree.

**Already in 2.5.0 / not applicable (no work):** first-layer travel accel/jerk, `Print::m_origin` init, preset-diff + `coFloatsOrPercents` crashes, HF adaptive pressure advance; N/A (code absent): paint-penetration validation, Snapmaker GPU G-code viewer path, LOD shell fix, FlowTypeHelper/FilamentGroupDialog, ASA/ABS `filament_is_high_temperature`, selection-glow shader. Drop: gray-release update check, firmware-min/Sentry, SSWCP/Flutter/web-load fixes, mac WebView, installer. 2.5.0 renders via `libvgcode`, so Snapmaker's "Render engine" GPU pipeline is NOT portable.

**Mixed filament: decision = keep upstream's** (real tail slots, remap on delete). Snapmaker's virtual-ID design caused its chain of 8 remap bugs; 3MFs are not interchangeable in either direction (keys `mixed_filament_definitions` vs `filament_is_mixed`/`filament_mixed_components`). Port only: (1) remap per-feature `*_filament_id` keys on delete + fix `GUI_ObjectList.cpp:855` writing the volume value to `object->config`; (2) `Field.cpp` stale-selection fix; (3) deferred batch refresh + layer-range sync. Not ported unless wanted later: same-layer dithering/pointillism, per-component bias, Local-Z wipe-tower purge, Match batch panel.

**Port backlog from Snapmaker origin/main (ordered):**
1. `EdgeGrid` line-clamp crash fix (spot-checked: asserts still in A).
2. `ModelObject::split` keeps non-solid volumes via `merged_group_id` (spot-checked: absent in A; currently loses negative volumes/modifiers).
3. Empty-layer handling (`fix_slicing_errors`, `ToolOrdering` first-valid-layer).
4. Config nil-skip on deserialize (spot-checked: 5 throw sites in A) - confirm skipping is acceptable.
5. `GCodeProcessor::apply_config` extruder-colors import fix (spot-checked: strict size-equality check in A).
6. `CalibUtils.cpp` type fixes: lines 1260/1334 `ConfigOptionInts{0}` -> `ConfigOptionFloats{0.0}`; line 1272 -> `ConfigOptionFloatOrPercent`.
7. U1 `change_filament_gcode` print-by-object absolute capped Z lift in the 4 U1 machine profiles (spot-checked: A's by-object branch lacks the `move_z = max_print_height` / absolute `G90` path).
8. GTK negative-size clamps + Z shortcut from the object list.
9. Used-extruder dedup / per-object skirt fix (bed temp and prime tower on single-filament plates) - needs a diff against A's `GCode.cpp` first (not verified).
10. Tree-support fixes (fading trunks, landing guard, cantilever, enforcer merge, remove_bridges sync) - large, port in slices; spot-checked: no `fading` in A.
11. Bridge edge anchoring (spot-checked: `bridge_edge_anchor` absent), then paint-penetration layers (UI-heavy).
12. Filament dropdown rework (4 commits, all-or-nothing, self-contained feature); Windows Unicode path fix in `WebGuideDialog.cpp`; macOS items low priority (Linux target).
13. Optional: `ModelObject` plate-delete-while-slicing guard, WipeTower2 detour/avoid-X fixes (only if WipeTower2 is used).

**Profiles:** do NOT copy Snapmaker's `Snapmaker.json` (A is 02.04.00.17, newer than 02.03.04.04). U1 process sets share no names (A has 37 not in B, B has 18 not in A, incl. "Color Mixing"); Snapmaker is ahead on filaments (~46 U1/J1 + ~59 other, incl. `Generic @U1 0.2/0.6/0.8`). Snapmaker's "Update the process to..." commits cannot apply cleanly. Needs a separate profile-merge pass by filament family.

**Your fork (NAW) action, independent of the port:** Snapmaker's MQTT lifetime/race fix `e700c93d81` is not in NAW (`MQTT.cpp:458` `shared_from_this()` in a callback can throw `bad_weak_ptr` during destruction). Worth cherry-picking into NAW now.

## Defaults (change any)
- Pin to tag `v2.5.0-alpha`; rebase onto a later tag deliberately.
- Snapmaker cloud/Flutter stack is not ported.
- Mixed filament: **upstream's** (decided after review; see above).

## Feature track: Autopaint (after Wave 0 baseline; independent of Waves 1-5)
Two modes, built in this order:
1. **Palette autopaint (no AI)**: for models with vertex colors or textures (OBJ, 3MF), quantize colors to the loaded filament palette and write normal paint data. Per-face color sampling, user-adjustable palette mapping, preview before apply.
2. **Semantic autopaint (AI-assisted)** for plain single-color models:
   - Segment the mesh deterministically first (angle/smart-fill plus CGAL `segment`, already in `MeshBoolean`).
   - Render several views with segment IDs overlaid; a vision-language model returns segment -> filament-slot JSON, constrained to the user's loaded filaments.
   - Result applies as a suggestion through existing paint tools (undoable, editable).
3. **Provider setting**: Off (default) / Claude API / local Ollama VLM (gthost). Nothing is sent unless enabled; a preview of the exact images to be sent is shown first. API keys go through the OS keyring, not config files.

## Progress (2026-10-16)
- Wave 0 baseline built; batch 1 Snapmaker fixes committed (`0b919b476f`) and built.
- User layer committed on `combined/orca-2.5-nozzle`: `U1PrintTask`, `PrinterSnapshot`, `DeviceWorkspaceState`, `MoonrakerLive`, `U1LanPrintHost`, `NativePrinterPanel`, `NativeDevicePage` + `DirectLanPage.hpp` (new "Printer" lazy tab, shown for Snapmaker U1 or Moonraker hosts with an address), `U1SendDialog`; U1 LAN send hooked into `Plater::send_gcode_legacy`. Built on gthost; libslic3r_tests: 1479 cases pass (incl. 13 new).
- Corrections: EdgeGrid fix is in `EdgeGrid.hpp`; config nil-skip deliberately not ported; skirt/used-extruder dedup not isolable from Snapmaker's skirt refactor (reproduce on 2.5.0 first).
- Not yet done: GUI run-test of the Printer tab and U1 send against a real U1; slice test with U1 profile; filament sync, Timelapse, TLS verification (Wave 4); identity (Wave 5); profile merge; MQTT/paho layer; mixed-filament #3; tree-support, filament dropdown.

## Wave 4 outcome (2026-10-16)
- TLS verification ported (`Http.cpp`, `GUI_App`): VERIFYPEER=1/VERIFYHOST=2 by default; a pinned `printhost_cafile` skips only the host-name match; no modal CA-bundle prompt. Behavior change: HTTPS print hosts with self-signed certs and no CA file now fail until a CA file is set.
- Filament sync: NOT the 17-file Snapmaker `filamentsync` dialog (depends on Snapmaker virtual mixed-filament + SSWCP/`machine_filaments`). Replaced by a lean native `U1FilamentSync` (sidebar sync button for a U1 with LAN host: reads Moonraker, sets slot count, matching filament preset by type/vendor, colour; shows a summary). Built; not run against a real U1.
- Timelapse: skipped. `TimelapseDownloadPopup` is only used by SSWCP (the dropped cloud/Flutter stack).

## Wave 5 outcome (2026-10-16)
- `NOZZLE_BRANDING` CMake option (default OFF = upstream OrcaSlicer values). ON: app name/key "Nozzle It All Advanced Workspace"/`nozzle-it-all-advanced-workspace` (data dir), executable `nozzle-advanced-workspace`, DBus `com.nozzleitall.AdvancedWorkspace`, desktop file + icons, About attribution line, wizard rebrand (text-node swap + logo, via injected script). Built both variants on gthost (branded build dir `build-nozzle`).
- Deliberately not changed: 3MF `Application` tag stays upstream's so projects open in OrcaSlicer; the many remaining "OrcaSlicer" strings in dialogs; URL scheme handling; Windows/macOS packaging.
- Session bridge (`NozzleSession`, env `NOZZLE_WORKSPACE_SESSION`) ported and hooked into `Plater::save_project` (branded builds only); compiled, not run.
- No telemetry-consent wizard page exists in 2.5.0, so that part of the fork commit was dropped.

## Profile merge outcome (2026-10-16)
- Method: compared `Snapmaker` vendor of 2.5.0 vs Snapmaker origin/main. Content diffs are mostly schema differences (Snapmaker-only keys, different inherit structure), so no bulk overwrite.
- Imported 80 filament files (U1 filaments Snapmaker has and 2.5.0 lacks: Generic ABS/ASA/PA/PC/PVA/BVOH/…, PEBA 90A, PLA Rainbow/Glow/Full Spectrum, per-nozzle variants, plus 24 `*_category` parents), keys unknown to 2.5.0 removed, `filament_id` assigned to new bases, parents ordered before children in `Snapmaker.json` (version 02.04.00.18).
- Skipped: families where 2.5.0 already has a unified `X @U1` leaf (Snapmaker ABS/ASA/PETG-CF/TPU, Polymaker) because both would show; Snapmaker's 18 U1 process presets (different naming scheme, incl. "Color Mixing" which depends on Snapmaker's mixed-filament); non-U1 filaments (142) and machine/process value tweaks (not reviewed).
- Validated with `OrcaSlicer_profile_validator -v Snapmaker -s`: 92 slices succeeded. The validator reports no ambiguous filament_id after the drops.

## Final status (Wave 4/5 wrap-up)
- Ported: filament dropdown, paint penetration layers (top/bottom, 0 = follow shell layers), layer-range guard.
- Already native in 2.5.0 / N/A: first-valid-layer tool ordering, Slicing.cpp gap fix, tree-support #995, palette autopaint.
- Skipped on purpose: Snapmaker filamentsync dialog, timelapse popup, MQTT/paho layer (fix lives on `fix/mqtt-disconnect-race` in naw-mqtt-fix, unmerged), tree-support transition rewrite, cross-region carving, PLA/PETG warnings UI, U1 process presets, 3MF Application tag.
- AI auto-paint: `libslic3r/SemanticPaint` (segmentation, views, prompt, parser; tested) + `slic3r/Utils/SemanticPaintClient` (runs the user's Claude Code CLI, i.e. their subscription; no API key, no Ollama) + `GUI/SemanticPaintDialog` (preview of exact images, per-segment override, undoable apply) + object context-menu entry "AI auto-paint…".
- Unverified at runtime: U1 send dialog flow, session bridge, MQTT fix, bridge-edge anchoring print quality.

## Closed out
- AppImage: ~/Applications/Combined-Orca-2.5-nozzle.AppImage (+ combined-orca.sh, separate settings dir). Also ~/combined-orca-app (folder build).
- MQTT fix fast-forwarded into NAW branch nozzle/advanced-workspace (local, not pushed).
- gthost build dirs, containers and images removed. Local worktree /mnt/faststorage/Combined-Orca kept.

## Later status (2026-10-16)
- AI auto-paint is provider-neutral (command / OpenAI-compatible); upstream branch `feature/ai-auto-paint` prepared in /mnt/faststorage/OrcaSlicer-ai-autopaint (not pushed).
- Moonraker storage-root fix (commit 63dadcc3fb); AppImage v3 contains it.
- Fork-tail triage:
  - Ported: Troubleshoot clear-logs hardening (856cd3c5d7); GTK synchronous startup present + deferred tab focus (41b157ae34).
  - Already native/ported: Unicode G-code preview (upstream #15448 + 0x2103 glyph), MJPEG cross-port CSP (DirectLanPage.hpp), brand-based filament matching (U1FilamentSync pick_preset), Http no-body, config cereal, SliceModePopup.
  - Not applicable: Mainsail camera WebKit adapter (no embedded Fluidd page in this tree); fill-bed 3MF persistence tests (depend on fork's fill-bed + SPIRAL_LIFT code).

## Skirt / used-extruder (2026-10-17)
- Reproduced on the 2.5.0 engine (two 20 mm cubes, one on filament 1 and one on filament 2, `skirt_type perobject`, 2 loops, 3 layers, by layer): each object's skirt is printed on every skirt layer by that object's own tool (left cube T0, right cube T1). Snapmaker's "object on a non-first filament loses its skirt" does not occur on 2.5.0, so nothing to port. Request: `/tmp/claude-1000/req-skirt.txt`.
