# Fork changelog

What this fork (`veid71/OrcaSlicer`, branch `qidi-features`) adds to and changes from upstream OrcaSlicer. Newest
first. The fork is tuned for a Qidi X-Max 3 (Klipper, Moonraker, Qidi Box). Every entry names its commits, so
`git show <commit>` gives the details. Ideas not built yet are in [FORK_TODO.md](FORK_TODO.md).

Settings the fork adds are **off by default** unless an entry says otherwise, so a print made with them off is the
same as upstream's.

## In progress

Nothing at the moment.

## 2026-12-14: stack copies

- **Stack Copies** (right-click an object > Stack Copies...): prints copies of a short part on top of each other,
  each on a few layers of a filament that doesn't stick to the part's (PETG between PLA), so they come apart after
  printing and a batch uses the printer's height instead of its bed. Choose the number of copies, the separator
  filament (one of another type is offered first, PETG where there is one) and the separator thickness in layers;
  the dialog shows the stack's height against the printer's. The copies and separators become parts of the one
  object, lined up with its layers, and the object prints with "Interface shells" on so each copy keeps proper top
  and bottom surfaces. Best for parts with a flat top and bottom; a narrower top is warned about. Not for objects
  with variable layer height, or with instances turned differently. Works on any multi-filament printer; on a tool
  changer like the Snapmaker U1 the filament changes cost no purge. Undo removes the stack. (cbf45c6f8)
- **Review fixes:** the layout follows the raft (on a raft the object's first layer is a normal layer high), a
  mirrored object's separators face outwards, the object's own filament can't be chosen as the separator's, the dialog
  reads well in dark mode, and a stack that can't be made leaves no undo step. Note: the stack is laid out for the
  layer heights set when it is made; change them and stack again.
- **Build fix:** the first build showed the upper copies didn't print: a copied part kept the original's ID, and the
  slicer reuses a part's slices by its ID. Each copy now gets its own (painted modifiers stay on their own part).

## 2026-12-08: Windows build

- **Builds with Visual Studio** (e0d3b64e4): the setup script's build stopped on three errors MSVC hits and other
  compilers don't. The settings list in PrintConfig.hpp is too long for MSVC's legacy preprocessor (now
  `/Zc:preprocessor`); the user interface library came to over 4 GB, more than lib.exe allows (now `/Zc:inline`,
  1.96 GB); and the print log's own `Line` clashed with Slic3r's (renamed `FitLine`).

## 2026-12-07: bug hunt, round 10

Reviewed everything added since round 9. Fixed:

- **Preset backup** (b23db37ae): with no user presets (a new PC, an unreadable folder) nothing is written and no
  backup deleted, where an empty zip used to rotate real backups out; the zip is read back before it counts as a
  backup, so a full disk or dropped network share can't leave a broken "newest" backup; the backup just written is
  never pruned when the clock steps back (daylight saving time); a backup that can't start no longer leaves
  Preferences on "Backing up...".
- **Setup script** (acebf5c0a): doesn't reinstall Visual Studio on every run, builds with VS 2022 even where a newer
  Visual Studio is installed, and explains a failed update of the folder.
- **Print log** (1141bd2c6): a finished print is matched to the printer it was sent to, so two plates of one project
  on two printers aren't mixed up; the plate's settings are taken when the print is sent, not when the upload ends;
  "Use these settings" skips per-nozzle-variant settings that wouldn't fit the preset; impossible print durations from
  a printer are ignored.
- **Keep my printer** (4269a299e): a remembered choice no longer replaces the plate's objects without asking where
  Orca is set to ask; "Geometry only" from File > Open opens a new project, so Save doesn't overwrite the other
  printer's file.
- **First layer Z offset** (a63e6cbf3): the prime tower purges each filament at its own first layer offset;
  `layer_z` in filament and tool change G-code no longer includes the offset.

- **Re-check of these fixes** (27eeab946): the tower fix only worked with sparse tower layers skipped; with the
  default tower the purge still took the old filament's height, and on Bambu-style (Type 1) towers the new filament
  kept the old filament's height for the rest of the first layer. Both fixed. The setup script also checks for the
  Windows SDK before skipping the Visual Studio install, and explains a broken folder.

- **Second re-check** (db7e53f0f): with different offsets on the two filaments, the default-tower fix above
  could lower the nozzle onto the part before the travel to a Bambu-style tower, and move it down into the fresh
  purge after either tower. Bambu-style towers now purge at the current height (the new filament moves to its own
  height right after the tower), and after a Type 2 tower the nozzle stays at the new filament's height.

- **Third re-check:** no bugs; a code comment corrected. The bug hunt has converged again.
- **Test fix:** the new prime tower test placed the tower partly off the test printer's bed, so the slice failed
  before the tower code ran. It now sets a 200 x 200 bed and a tower position, and a second test covers the Type 1
  tower.

Left for later (all low): see FORK_TODO.md, "round 10".

## 2026-12-07: building on your own PC

- **`scripts/fork_setup_windows.ps1`**: one command in PowerShell sets up a Windows PC to build the fork. It installs
  Git, CMake, Perl and the Visual Studio 2022 C++ build tools, clones the fork into `C:\OrcaSlicer` (or updates it),
  and builds the dependencies and OrcaSlicer into `C:\OrcaSlicer\build\OrcaSlicer`. Later builds only recompile
  what changed.
- The GitHub Windows build no longer runs for pushes that only change `.md` files or that script.

## 2026-12-07: seven more features

- **Test fix:** the "a zero first layer Z offset changes nothing" test compared the whole G-code, including the
  settings list at its end, which records the value ("0" vs "0,0"). It now ignores that one line. No change to
  slicing. (5d12b2a62)

- **Print time learned from your prints.** From successful prints in the print log (Orca's estimate vs. the real
  printing time, per printer preset, at least 3 prints, outliers dropped), the G-code preview adds a line under the
  total time: "Estimated from your prints: 2h14m (12 prints)". Orca's own estimate and the G-code are unchanged.
  Preference "Correct the print time from my print log", on by default. (12497a6b1)
- **Use these settings** (File > Print Log): reapplies the printer, process and filament presets and the changed
  settings a logged print was sliced with, after asking. Missing presets are reported and skipped; the model is not
  touched. (9187c0a0a)
- **Print log summary** (Summary tab): success rate overall and per filament and process preset, top failure
  reasons, filament used per month, and how far off the time estimates are per printer. (37c0b6eeb)
- **Keep my printer** when opening a project from another printer (e.g. a Bambu Studio 3MF): a dialog offers "Open
  as project", "Keep my printer, bring in the models with their plates, settings and colors" or "Geometry only",
  with "Remember my choice" (Preferences > Files > "Project from another printer"). Keeping your printer brings in the
  models, plates, object settings and painted colours, drops settings your printer can't use (with a notice), and
  opens the file as a new unsaved project. Same-printer files open as before. (4799a2a4c)
- **First layer Z offset per filament** (Filament > First layer, Advanced): raises (or lowers) the nozzle on the
  first layer only for that filament, on top of the printer's Z offset; 0 by default, which changes nothing.
  (5a4cad8fe)
- **Automatic preset backup** (Preferences > Files > Preset backup, off by default): zips your own printer, filament
  and process presets to a folder you choose (a NAS share works) 10 s after you save or delete one, keeps the last N,
  and has "Back up now". Restore with File > Import > Import Configs. (cab8b2bad)
- **Profile changes after an update:** when a new release or the profile updater changes system presets you use,
  a notification offers "Show changes" with each changed value (old -> new) and whether your own preset overrides it.
  The first run only records a baseline. (13da7000c)
- **X-Max 3 layer numbers:** the X-Max 3 G-code tells Klipper the total and current layer (`SET_PRINT_STATS_INFO`),
  so the Device tab, Fluidd and Mainsail show which layer is printing. Qidi profiles 02.04.00.25. (922db03d8)

## 2026-12-07: print monitor additions and print result prompt

- **Device tab** (Moonraker/Klipper printers): shows the **chamber temperature** (and its target when the chamber is
  a heater), found by a Klipper heater or sensor with "chamber" in its name, and the **layer number** when the
  printer reports it. Klipper only knows the layers if the G-code tells it with `SET_PRINT_STATS_INFO`; the newer
  Qidi profiles do, the X-Max 3 profile doesn't yet. (e5e37aa9b)
- **"How did it go?"** When a print finishes, fails or is cancelled, a notification asks; "It worked" or "It failed"
  opens the print result log entry, filled in with the file, the printer, the times and, if the file was sent from
  this session, the slice's settings. Preferences: "Ask how a print went when it finishes" (on by default). (e5e37aa9b)

## 2026-12-06: bug hunt, round 9 (final confirmation)

Re-checked the last code change and every test added since the hunt began, after the Windows builds ran them.

- The Type2 prime tower fix now applies only after a raised brick-layer wall, so a printer Z offset with mixed
  sub-layers can't lower a correctly placed tower. (e4fd09fff)
- Test fixes found by the Windows builds (the slicer code was right in every case): an STL test whose model lost all
  its triangles, pause tests looking for a marker the G-code processor removes, temperature tests whose hand-written
  layers had no timing markers, and slice comparisons that differed only in the header's timestamp.
- Nothing else found: the hunt has converged.

## 2026-12-06: bug hunt, round 8

Re-checked round 7 (clean) and reviewed the fork's wall and wave features on multi-material prints with a prime tower.

- With brick layers on, the Type2 prime tower printed half a layer too high after a raised wall. The Qidi profiles use
  the Type1 tower, which was already right. (af4d7252f)
- Auto-save comments brought up to date. (15af23040)
- Clean: wave overhangs across tool changes, continuous walls with different filaments, the mid-layer pause with a
  prime tower, wipe into object with raised walls, and the Qidi Box tool change path.

## 2026-12-06: bug hunt, round 7

Looked at all the fan and temperature features together, at sharing files with Bambu Studio and other slicers, and
re-checked round 6 and the X-Max 3 start G-code.

- **Multi-material fan fix:** the overhang, internal bridge, support interface and ironing fans stayed "on" through
  a tool change, so the next tool could send the fan a garbage speed (`M106 S2383706846` for an unset ironing fan) or
  keep the old tool's speed, and a filament change macro's `M106 S255` was never undone. These fans now end with
  their tool. (a3974044b)
- **Auto-save** now only overwrites a file you saved with Save or Save As since opening it. Opening your wife's Bambu
  Studio project (or a Snapmaker Orca or downloaded one) and changing something no longer rewrites it in place five
  minutes later; a 3MF doesn't record which of these programs wrote it. Your own projects start auto-saving after the
  first Ctrl+S. (414858242)
- **X-Max 3 chamber wait** checks every filament in use (new placeholder `overall_chamber_temp_control`), not just
  filament slot 1. (b2d02183c)
- The aux fan overhang carry-over is used only with relative extrusion, where it cannot mistake a wipe for printing.
  (b2d02183c)
- Noted for later (FORK_TODO.md): odd-even walls fall back to normal walls in other slicers, and `loop_sequence`'s
  names are inconsistent.

## 2026-12-06: X-Max 3 start G-code

The Qidi X-Max 3 profiles (0.2, 0.4, 0.6 and 0.8 nozzle) get their own start G-code; the X-Plus 3 and X-Smart 3,
which shared it, are unchanged (the X-Smart 3 has no chamber heater). Qidi profile version 02.04.00.24. (024bddbf6)

- The chamber heater starts right after homing (`M141`), so it warms up while the bed heats and is probed, instead of
  only after the bed mesh. The early `M141 S0` is gone.
- With **"Activate temperature control"** on in the chamber settings of any filament in use, the printer waits for the chamber
  (`M191`) before heating the nozzle and printing. It is off in Qidi's filament profiles, so turn it on for the ABS,
  ASA or other filaments you want printed in a warm chamber.
- The start G-code no longer runs the exhaust/chamber fan (P3) at full speed; the filament's exhaust fan settings
  ("Activate air filtration") decide it, so ABS/ASA no longer has the fan blowing out the heat during warm-up.

## 2026-12-06: bug hunt, round 6

Re-checked the round 5 fixes, audited the Qidi X-Max 3 profiles and Klipper G-code, and reviewed the older fork
features (smarter aux fan, extra start time, motor resonance avoidance, Shake&Tune import). (8dc3d58a2)

- Mid-layer pause comes before the purge into the paused object again (with multi-material wipe into objects, the
  round 5 change let the purge cover a magnet cavity first).
- Texture lookups never go up to a drive or file system root (or one folder below it).
- Temperature drop: `M109 R` sets the temperature the drop counts from; on one-nozzle printers every temperature line
  counts for the active filament.
- The aux fan overhang boost also catches a layer that continues the previous layer's overhang or bridge.
- Motor resonance avoidance with "nearest" no longer slows the export on long curved walls.
- Found in the Qidi X-Max 3 start G-code (upstream, not changed here; see FORK_TODO.md): the chamber is never waited
  for, and the exhaust fan gets two commands. The fork's own Klipper G-code and the Qidi profiles otherwise checked
  out clean.

## 2026-12-06: bug hunt, round 5

Reviewed the four new features, re-checked the round 4 fixes, and looked at the calibration tools for the first time.

### Fixes to round 4 fixes
- Pinned settings read numbers with a decimal point whatever the computer's language; with a German or French
  locale, 0.4 was refused. Line widths and other "mm or %" settings also accept a decimal comma. (7fe7e5da7)
- Textures load again when they sit beside the model's folder (`source/model.obj` + `../textures/x.png`): references
  may go up to two folders above the model, and `textures/` folders are searched. glTF, FBX and DAE files can no
  longer make Windows open network paths either. (9d3b0d8dc)
- Moonraker: the fallback print path drops a leading slash, and the 3MF upload copy keeps its `.3mf` name. (18caa5aee)

### Your new features
- Auto-save only overwrites your own Orca projects (opened with their settings, or saved with Save / Save As), not a
  downloaded model, a PrusaSlicer 3MF or a geometry-only file; those wait for Ctrl+S. (5251baa1c)
- Mid-layer pause: not in the wipe-into-object purge pass, so the other objects on the layer finish first; the
  preview legend gives each pause its own time. (829a52891, 39125952d)
- Temperature drops count from the temperature in effect, so temperature towers and custom temperature changes keep
  their values (towers turn the drops off), the lowered temperature is put back before the end G-code, and
  RepRapFirmware's G10 is understood. Overhang fan by angle with the 0% threshold no longer gives flat walls more fan
  than slight overhangs. (4b39a0667)

### Calibration
- A new project clears the calibration mode; a cube added after a pressure advance or VFA test no longer prints with
  the test's per-layer changes. (92b06e612)
- The VFA dialog checks for Shake&Tune resonance bands each time it opens; the PA dialog takes its defaults from the
  filament picked in it; a range whose step does not divide it ends on the last whole step (40 to 200 by 15 ends at
  190) so the printed values match the labels; on Klipper, PA tests set the filament's pressure advance again at
  the end, and PA, input shaping and cornering tests remind you to run FIRMWARE_RESTART before the next print. (27dae62ff)

## 2026-12-06: new features

- **Lower nozzle temperature for bridges and for short layers** (both off by default). Filament > Print
  temperature: "Lower temperature for bridges" with its drop (10 °C), and "Lower temperature for short layers" with
  its drop (10 °C) and the layer time below which it applies (15 s). The nozzle target drops with M104 (no waiting)
  and comes back afterwards; consecutive bridges share one drop. The first layer is never changed, the target never
  goes below the filament's lowest recommended temperature, both drops together use the larger one, and the wave
  overhang temperature wins. With both off the G-code is unchanged. Upstream requests #7614 and #10107. (1cd2c090a)
- **Pause before an object in the middle of a layer** (empty by default). Object settings (Objects list > Add
  settings, or Process > Others > Special mode): "Pause before object at heights", e.g. `5.2; 12` (semicolons;
  a decimal comma is fine). On the first layer at or above each height the printer runs its pause G-code (Klipper
  PAUSE) right before that object, after the objects printed before it on that layer, so a magnet or nut can be
  dropped in. One pause per layer covers every object due on it. The preview and time estimate show it like a
  layer pause; the legend's pause list does not. Upstream request #6334. (2850ab50d)
- **Auto-save project** (on by default, every 5 minutes; Preferences, next to Auto backup). Saves a project that
  already has a 3MF file, the same way Ctrl+S does, whenever it has unsaved changes. It never asks for a file name,
  skips loaded G-code, and waits while a dialog is open, a gizmo or text edit is in progress, or another save is
  running. A short notification shows each save; a failed save shows one warning. (47fe362dd)
- **Part fan speed by overhang angle** (off by default). Filament > Cooling > "Overhang fan speed by overhang
  angle", with four speeds for the overhang bands 10-25%, 25-50%, 50-75% and 75-100% unsupported (defaults 40, 60,
  80 and 100%). Bridges keep the single overhang fan speed; walls printed over nothing take the steepest band; the
  wave overhang fan still wins. With the toggle off the G-code is unchanged. Upstream request #7026. (13c716f08)

## 2026-12-06: bug hunt, round 4

### Security
- Opening a G-code file can no longer write outside Orca's memory through a bad `filament_map`. (A guard for
  Simplify3D headers was added too, though this Orca does not currently read Simplify3D files.) (042bb5591)
- The release notes, privacy update and cloud pages open only http and https links, not `file:`, network or other
  links that start programs. (45d45dd6b)
- `repeat()` in custom G-code is limited to a million elements, so a downloaded profile cannot exhaust the memory.
  (e55743188)
- OBJ material and texture files, and glTF/FBX textures, must be in the model's folder or below it. Network paths
  (`\\server\...`, `file://server/...`) are refused before Windows touches them, which could leak the login hash.
  Textures over 256 MiB are refused. An OBJ pointing at a texture elsewhere on the disk now loads without it.
  (d11353203)
- STL, OBJ and AMF files can no longer bring infinite or absurdly large coordinates into slicing: OBJ and AMF files
  with one are refused, and STL files skip that facet, as upstream already did for NaN. (12fa6226a, d73c7b2d8)
- Removed an unused OBJ parser that could overflow its stack. (917845058)

### Printer connection (Moonraker / Qidi)
- A print starts on the printer its file was uploaded to, even if another printer is selected during the upload.
  (30b96b79e)
- The folder typed in the send dialog is used. (72f399647, d918e8071)
- Sending the same plate twice no longer corrupts or deletes the upload. (f3dbf7fb6)
- Live status works with an IPv6 printer address. (6d9c4ce4a)
- A printer reporting an unexpected file name type no longer freezes the status. (413fb31c4)

### Your features
- Project notes edits stay unsaved until the project is saved; clicking an object used to make the project look
  saved, so closing Orca lost them. (18db56f4b)
- Slice history: **Undo restore** puts back every setting a restore replaced; Ctrl+Z only undoes object and plate
  settings. (04ee77efa)
- Pinned settings accept a decimal comma ("1,5") and refuse values that are not one number. The cost table numbers
  different objects that share a name. (05c66bf61)

### Printing
- Motor resonance avoidance no longer slows the whole print to the first layer's jerk. (45d45dd6b)
- An SVG with a very long path no longer hangs the import. (ec3433995)

## 2026-12-06: bug hunt, round 3

- Web pages: only http and https links open in the browser; the Home page asks only for files in the recent list and
  stays on its own page; project and preset names are no longer read as HTML. (563c5bce6, 0dad7192f, e244d2822,
  e02ae7c06)
- PrusaSlicer 3MF files are checked for impossible coordinates like Orca's own. (24f164b92)
- Motor resonance avoidance plans with the corner speed Klipper really uses. (94057eb66, bee2d74da, 53d5f75c4)
- Wave overhangs keep their seeds with extra shells; parallel mesh checks no longer share their failure between
  parts. (f041a96a5, 4b0dfadff)
- Open security items written down in FORK_TODO.md. (925f805a0)

## 2026-12-06: bug hunt, round 2

### Security
- Imported and subscribed presets ask before bringing post-processing scripts. (0a4487dd4)
- CLI output and system preset paths stay inside their folders; a preset whose `inherits` loops back no longer
  crashes Orca; preset bundles are checked for size and confined to their folder. (a0861ad72, 981953754, 379670ec7,
  0177b3a5f)
- 3MF files with coordinates too large to slice are refused. (37f82b3d2)

### Printing
- Wave overhangs: temperature and fans change once per wave region instead of every line; the minimum layer time
  counts the whole layer from the first wave; the nozzle retracts before the pause; debug G-code is off by default;
  perforated overhangs slice in seconds instead of minutes. (40a70bd5e, ebdb97d9a, 8b808b81d, 2cc597a6f, ca0460956,
  8fa1e8e4c)
- Staggered walls get their flow ratio on every raised piece. (ff5f67734)

### Your features
- Slice history records only finished exports, once per G-code. Cost by object uses the masses the preview loaded.
  Override badges count layer ranges as the Objects list does. Shake&Tune import closes without waiting. (99a678a07,
  cc719cfb2, 3ab243e8a, 60017b08c)

## 2026-12-05: bug hunt, round 1

### Security
- Opening a project, G-code file or preset asks before loading post-processing scripts (the flaw behind
  PrusaSlicer's CVE-2023-47268). (e9247e875)
- Downloads of profile updates, resources and the network plugin verify the server's certificate; a print host's CA
  file is used. (312656f43, 21e7302eb, 14d0d82ee)
- 3MF plate file names cannot lead outside the project; entry sizes are checked before allocating. (c159c5998,
  8c4fae0d1, 5d8df711f)
- A printer's web page is limited in what it can open and send; the ElegooLink page only uploads files you pick; the
  UltiMaker password is no longer logged. (b3e4c0369, 30e2b4025, 2e1a9ca2f)
- Values read from the printer (Qidi Box count, Moonraker fields, Shake&Tune downloads) are checked. (fb0323a56,
  616f17d9d, cb769afcb)

### Printing
- Shake&Tune: the max-accel search no longer hangs, bad recordings are refused, decompression is bounded.
  (1cfe15e62, cdea57217, 4a1b67921)
- Wave overhangs keep supports and fill where they skip, keep their flags across seams, and drop old footprints;
  brick layers keep the first and last layers flat; odd-even walls keep thin walls in order; the part fan keeps
  running under aux-fan-only wave markers. (ccc113c9a, 04c23653a, f106bfeb9, 9204f0f36, e506916ac, 7d47db76b and
  related commits)
- **Default changed:** continuous walls across modifiers is off by default. (c3cf0ebf6)

### Your features
- Fixes to override badges, toolpath picking, slice history, print log, pinned settings, translations. (23b46ee7d
  to 19fffbb63, b0dfbd40a, a9af073d6, 7c76d5b2b)

## 2026-12-04 to 12-05: ported from other forks

- **Moonraker:** Orca's placeholder access code is not sent as an API key (Jacob10383). (b53bb2e2b)
- **Motor resonance avoidance, Shake&Tune import, split PA line test** (HarrierPigeon). (886864aeb to f4966faac,
  0f3332481 to a55ee96ec)
- **Wave overhangs, staggered walls, odd-even walls, brick layers, continuous walls across modifiers**
  (TheCorruptedEngineer / Nanashi). (d4b133d00, 21a07c125, 82323de74, 7af070c70, c707f55a9, eee1a839f)
- **Extra start time** printer setting for Klipper's preparation time in the estimate. (544f27ae4)
- **Smarter auxiliary fan:** faster on short layers and overhang layers. (ed8bdfda0)

## 2026-12-04: new features

- **Slice comparison:** compare every slice with a pinned original, revert to it ("Matches the original" after a
  revert), and a slice history per plate. (5a37a4d81)
- **Project notes** saved in the 3MF. (8c928821d)
- **Filament cost** per object, per plate and for all plates. (2a5dfab26)
- **Pinned settings** in the sidebar. (8a979878a)
- Setting messages name the **controlling setting** and the allowed range. (de86e9ef4)
- **Badges** on objects that have their own settings in the 3D view. (2a53675f0)
- **Click a toolpath** to inspect it and open its speed setting. (fbcf7521f)
- **Print result log** linked to the settings used. (ed65d1442)

## Build

- GitHub Actions builds the Windows x64 installer for `qidi-features` and runs the unit tests after it, with
  OpenVDB. (a9c6105c3, a69c03a63, cd4301da5, 6d169b3f4)
