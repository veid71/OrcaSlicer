# Fork to-do: ideas saved for later

Ideas from the survey of other OrcaSlicer forks and of the upstream feature requests (December 2026) that are not
in this fork yet. The fork is tuned for a Qidi X-Max 3 (Klipper, enclosed CoreXY, auxiliary and chamber fans).

## From other forks

| Idea | Where | Notes |
|---|---|---|
| Per-filament first-layer Z offset | [Argolein `bed-type-z-offset` 60223bbf](https://github.com/Argolein/OrcaSlicer/commit/60223bbf10a9), upstream PR #15245 | Different squish for PLA/PETG/ABS/TPU without touching the printer preset. Also adds Z offsets per bed type (PEI vs textured). |
| Per-filament maximum acceleration | [Argolein `acceleration-override-pr` e72de7b9](https://github.com/Argolein/OrcaSlicer/commit/e72de7b9ef45) | Gentler moves for TPU and other soft filaments. |
| Curve smoothing (from SuperSlicer) | [Argolein `curve-smoothing-pr` 1a8e9a2f](https://github.com/Argolein/OrcaSlicer/commit/1a8e9a2f140e) | Smoother walls on low-poly models. |
| Consistent-surface cooling (from Bambu Studio) | [Argolein `consistent-surface` 34bc3029](https://github.com/Argolein/OrcaSlicer/commit/34bc30298bb3) | |
| Keep my printer when opening a project | [EdgeSlicer 443e2e6c](https://github.com/aceRage/EdgeSlicer/commit/443e2e6c83e7) | Open downloaded Bambu 3MFs without switching away from the X-Max 3. Based on Snapmaker Orca: needs hand porting. |
| Layer-time speed smoothing | [EdgeSlicer f8c2e27b](https://github.com/aceRage/EdgeSlicer/commit/f8c2e27bb8f8) | Less banding on glossy filaments. Hand porting. |
| Auto-save project | [EdgeSlicer aa6f58fb](https://github.com/aceRage/EdgeSlicer/commit/aa6f58fbfe70) | |
| Import settings from a G-code file | [EdgeSlicer 7bfb879c](https://github.com/aceRage/EdgeSlicer/commit/7bfb879c96a9) | |
| Fuzzy skin skips overhanging walls | [EdgeSlicer 8823a272](https://github.com/aceRage/EdgeSlicer/commit/8823a272d63b) | |
| Archive of sent G-code jobs | [EdgeSlicer 77e0509a](https://github.com/aceRage/EdgeSlicer/commit/77e0509a0400) | Could feed the print result log. |
| Keep the printer preset when switching nozzle size | [Nanashi eecfa8aa](https://github.com/NanashiTheNameless/OrcaSlicer/commit/eecfa8aafdc6) | Small. |
| Remember the last slice action | [Nanashi d4d0c9ba](https://github.com/NanashiTheNameless/OrcaSlicer/commit/d4d0c9baeb4c) | Small. |
| Per-part wall generator and gap fill overrides | [cyberralf83 f739431a](https://github.com/cyberralf83/OrcaSlicer/commit/f739431a179e), [3cf1e36a](https://github.com/cyberralf83/OrcaSlicer/commit/3cf1e36a1e83) | |
| Spoolman integration | [Ocraftyone `enh-spoolman-support`](https://github.com/OrcaSlicer/OrcaSlicer/compare/main...Ocraftyone:OrcaSlicer-Ocraftyone:enh-spoolman-support) | Only if Spoolman runs on the printer's Moonraker. Large and 3,800 commits behind. Upstream request #2955 (117 votes). |
| Nonplanar top surfaces | [fich-l/orcaslicer-nonplanar](https://github.com/fich-l/orcaslicer-nonplanar) | Experimental; wait until it stabilises. |
| Paint-on ironing | [justinh-rahb `feat/paint-on-ironing`](https://github.com/justinh-rahb/OrcaSlicer/commits/feat/paint-on-ironing) | May land upstream. |
| Continuous walls across modifiers for Arachne | [TheCorruptedEngineer ff45a4cb](https://github.com/TheCorruptedEngineer/OrcaSlicer-Enhanced/commit/ff45a4cb55a9) | Ported for the Classic generator only: this commit conflicts with upstream's parallel Arachne rewrite. |
| Selective unsaved-changes dialog from a visual diff | [HarrierPigeon acca9177](https://github.com/HarrierPigeon/OrcaSlicer/commit/acca9177c0c1) | Skipped: upstream now has per-change check boxes in that dialog, which this replaces. |

## From upstream feature requests

| Request | Notes |
|---|---|
| [#7026 Overhang fan speed graded by overhang degree](https://github.com/OrcaSlicer/OrcaSlicer/issues/7026) (12 votes) | Upstream PRs #6738, #17412 related. |
| [#15790 Print time compensation factor](https://github.com/OrcaSlicer/OrcaSlicer/issues/15790) | Could be fitted from the print result log's estimated vs real times. |
| [#10602 Short-distance travel acceleration](https://github.com/OrcaSlicer/OrcaSlicer/issues/10602) | Upstream PRs #12148, #16826 could be cherry-picked. |
| [#17447 Duplicate exhaust fan control](https://github.com/OrcaSlicer/OrcaSlicer/issues/17447) | The chamber fan is driven both by profile G-code and by the slicer's own M106 P3. |
| [#12420 Fan ramp by height instead of layer number](https://github.com/OrcaSlicer/OrcaSlicer/issues/12420) | |
| [#7614](https://github.com/OrcaSlicer/OrcaSlicer/issues/7614) / [#10107](https://github.com/OrcaSlicer/OrcaSlicer/issues/10107) Lower nozzle temperature for short layers and for bridges | |
| [#6334 Pause or filament change in the middle of a layer](https://github.com/OrcaSlicer/OrcaSlicer/issues/6334) (21 votes) | |
| [#14676 Warn when bundled profile values change between updates](https://github.com/OrcaSlicer/OrcaSlicer/issues/14676) | Could build on the slice comparison. |
| [#8451 Fan settings as object or height-range modifiers](https://github.com/OrcaSlicer/OrcaSlicer/issues/8451) | Large. |
| [#15348 QIDI plate index on print start](https://github.com/OrcaSlicer/OrcaSlicer/issues/15348) | Looks fixed in this source; check with a print from plate 2 or later. |

## Security hardening still open (from the bug hunt)

| Item | Notes |
|---|---|
| Login dialog accepts messages and navigation from any site | `src/slic3r/GUI/WebUserLoginDialog.cpp` (`OnNavigationRequest` ~296, `OnNewWindow` ~334-347, `OnScriptMessage` ~361): a page reached from the cloud login page could call `get_login_cmd` (its reply with the PKCE verifier is posted to `'*'`) or `user_login` (login CSRF, syncing an attacker's presets). Restrict navigation, new windows and script messages to the login page's origin and post replies to that origin. Needs a real login to test. Upstream code. |
| Moonraker live-status websocket does not verify TLS | `MoonrakerPrinterAgent.cpp` uses `ssl::verify_none`; the agent has no CA-file setting to verify against. |
| Plugin pages load linked pages in place with the plugin bridge | `plugin/host/PluginPages.cpp`, `WebPanel.cpp`; low, plugins are trusted. |

## Qidi X-Max 3 profile notes (from the bug hunt, round 6)

The fork has not changed the Qidi profiles; these are in upstream's `resources/profiles/Qidi/machine/fdm_qidi_x3_common.json`.
Changing them changes how every print starts, so check them against the printer's own Klipper macros first.

| Item | Notes |
|---|---|
| ~~The chamber heater is never waited for~~ | **Done for the X-Max 3** (its own start G-code; the X-Plus 3 and X-Smart 3 keep the shared one). |
| (was) The chamber heater is never waited for | The start G-code sends `M141 S0` early and `M141 S{overall_chamber_temperature}` after the bed mesh, with no `M191`. Because the start G-code already contains M141, Orca does not add its own `M191` wait, so ABS/ASA starts in a cold chamber. Possible fix: drop `M141 S0` and set the chamber right after `PRINT_START` with `{if activate_chamber_temp_control[0]}M191{else}M141{endif} S{overall_chamber_temperature}`. |
| ~~Exhaust fan gets two commands~~ | **Done for the X-Max 3.** |
| (was) Exhaust fan gets two commands | The start G-code sets `M106 P3 S255`, then Orca sets the filament's exhaust speed (`activate_air_filtration`). For ABS/ASA the exhaust runs full during heating and the purge line. Fix: remove `M106 P3 S255` from the start G-code and let the filament settings drive P3. |
| Chamber wait runs the side fan | `GCodeWriter::set_chamber_temperature(wait=true)` wraps `M191` in `M106 P2 S255/S0`; on the X-Max 3 P2 is the side part fan. Only reached if a start G-code has no M141/M191 (not the stock one). |

## Compatibility notes (from the bug hunt, round 7)

| Item | Notes |
|---|---|
| Odd-even walls in other slicers | The odd-even wall order is stored as a new value of the upstream key `wall_sequence` ("odd-even wall"). Upstream Orca, Bambu Studio and QidiStudio don't know the value and fall back to inner/outer walls (upstream Orca shows a substitution notice). A separate boolean key would let old readers ignore it, but existing presets and projects saved with "odd-even wall" would then need migrating. |
| `loop_sequence` names | Its serialized names ("inner wall/outer wall", ...) differ from its `enum_values` ("inward/outward", ...); the GUI works by index, but a profile written with the `enum_values` names would not parse. Align them once it is clear which names existing presets use. |

## Left open from the bug hunt, round 10 (all low)

- Preset backup: two PCs sharing one backup folder prune each other's backups. Put the computer's name in the file
  name, or say "one folder per computer" in the tooltip.
- Profile-update report: the changes are kept in memory only; if Orca closes before "Show changes" is clicked, they
  are never shown. Keep the pending report on disk.
- First layer Z offset with mixed-colour sub-layers: the sub-layer heights don't include the printer or filament
  offset (the printer offset was already missing before the feature).
- First layer Z offset: no warning when first layer height + printer Z offset + filament offset is at or below 0.
- Keep my printer: mixed/virtual filament slots of the project become plain slots without a notice; projects older
  than 1.5.9 skip the old plate-size correction.
- Print result prompt: an end macro that resets the file straight after the end (Klipper's SDCARD_RESET_FILE) can
  make Moonraker report only "standby", and no prompt shows.
- Keep my printer, geometry only: the ProjectOpened plugin event isn't fired for it (as for keep-printer loads).
- First layer Z offset with skipped sparse tower layers: `layer_z` in tool change G-code is off by the difference
  between the two filaments' offsets.
- First layer Z offset, a lower offset on the incoming filament with z-hop off: the travel after the tool change
  descends on the way rather than at its end (as for a tool change without a tower).
