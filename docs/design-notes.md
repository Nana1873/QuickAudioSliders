# Design notes

## Why a native plugin

No existing mod exposes the audio sliders through SKSE Menu Framework. dMenu NG
can show INI pages, but a write to `SkyrimPrefs.ini` does not change the
running mixer: the engine reads `[AudioMenu]` once at startup. The Vanilla
Audio tab changes the volume by calling `BSISoundCategory::SetCategoryVolume`
on the category form and `fAudioMasterVolume` for the master, so the plugin
does exactly that.

## What the Vanilla audio menu persists

`SkyrimPrefs.ini` `[AudioMenu]` (observed on this lab's profile):

```
fAudioMasterVolume=1.0000
fVal0=1.0000 ... fVal7=1.0000
uID0=94881      ; 0x000172A1 AudioCategorySFX        ($Effects)
uID1=1007612    ; 0x000F5FFC AudioCategoryFST        ($Footsteps)
uID2=554685     ; 0x000876BD AudioCategoryVOCGeneral ($Voice)
uID3=466532     ; 0x00071E64 AudioCategoryMUS        ($Music)
uID4=503329576  ; 0x1E000F28 (mod category from an older load order)
```

So each slot `n` pairs `uID<n>` (runtime FormID, decimal) with `fVal<n>`
(volume 0..1). The plugin keeps that mapping: it reads the existing `uID<n>`
assignment at `kDataLoaded`, matches categories by FormID, assigns the next
free slot to categories that have none, and writes `uID<n>` + `fVal<n>` on
slider release. `fAudioMasterVolume:AudioMenu` is a registered engine setting
(found as a literal in `SkyrimSE.exe`); `fVal<n>` / `uID<n>` are built
dynamically (`:AudioMenu` suffix literal only), so the plugin checks
`INIPrefSettingCollection::GetSetting` first and falls back to writing the INI
line directly into the file the collection points at (`subKey`).

Only categories with the SNCT flag `ShouldAppearOnMenu` are listed, in
`TESDataHandler` form-array order (load order). This lab's order has 20 such
categories (Vanilla 8 + AOS, ISC, NAT, and several single-slider mods).

## Threading

SKSE Menu Framework renders on the D3D present hook. Slider reads are plain
memory reads (`BGSSoundCategory::volumeMult`, `BSAudioManager::masterVolume`).
Every write (`SetCategoryVolume`, setting updates, INI writes) is marshalled to
the game thread with `SKSE::GetTaskInterface()->AddTask`. The `pending` flag
keeps the knob at the dragged value until the task has run.

## Multi-runtime

One DLL for SE 1.5.97 and AE 1.6.x via Address Library
(`add_commonlibsse_plugin` default). No `RELOCATION_ID` of our own; every
engine call goes through CommonLibSSE-NG accessors. `BGSSoundCategory`
(0x58) and `BSAudioManager` (0x190) have the same layout on SE and AE in NG.

## Verification status

See the hand-over note / session log. A clean build proves the code compiles;
load, slider effect, and persistence are checked in-game through
`QuickAudioSliders.log` (category volumes are logged at `kDataLoaded`, so a
value changed in one session shows up in the next session's log).

## Open questions

- Whether `BSAudioManager::masterVolume` is the live master gain the mixer
  reads, or whether the Vanilla master slider also pushes the value into the
  XAudio2 mastering voice. If the master slider turns out not to be audible
  live, the next step is a Ghidra look at the audio settings callback (the lab
  Ghidra project has a stale lock from 2026-08-10 blocking the MCP server).

## Grouping by origin (follow-up 2026-10-19)

Sliders are grouped by the plugin that *defines* the category
(`TESForm::GetFile(0)`, the first entry of `sourceFiles`). Skyrim.esm, the
official DLC masters, `_ResourcePack.esl` and `cc*.esm/.esl` form the
"Vanilla Game" group, rendered first and open by default; every other defining
plugin gets its own `CollapsingHeader` labelled with the file name minus
extension, with `TESFile::createdBy` (TES4 author) shown below it when set.
Groups are sorted alphabetically (case-insensitive), entries inside a group by
translated label, then FormID. Master stays above all groups.

## Engine slot limit (found in the first in-game log)

The engine registers exactly `fVal0..fVal7` / `uID0..uID7` as preference
settings; an unused slot holds `uID=0`. Only those eight slots are restored
at startup. With 21 menu categories in this load order, 13 of them cannot be
persisted through `[AudioMenu]` at all — a Vanilla limitation. The plugin now
treats `uID=0` as free and takes the lowest free slot first. Categories that
still end up beyond the registered slots are persisted by the plugin itself
(next section); no `uID<n>` / `fVal<n>` lines beyond the engine's slots are
written any more, because the engine ignores them.

## Plugin-owned persistence (follow-up 2026-10-19)

(Since 2026-12-03 the file goes through SimpleIni, not the Win32 profile API;
see "Plugin INI without the Win32 profile API" below.)

`Data/SKSE/Plugins/QuickAudioSliders.ini`, written with the Win32 profile API
(no extra vcpkg package), resolved to an absolute path from the game CWD
because `WritePrivateProfileString` looks in the Windows directory for a bare
file name. Under MO2/USVFS a newly created file lands in `overwrite/`.

```ini
[Volumes]
Audio Overhaul Skyrim.esp|00AA6E=0.5000
```

- Key = defining plugin file (`TESForm::GetFile(0)`) + `|` + local FormID
  (`TESForm::GetLocalFormID`, 6 hex digits, ESL-aware), so a load-order change
  neither detaches a value from its category nor lets another category inherit
  it. Value = volume 0..1 with four decimals.
- `Persist()` writes the key for **every** category (so the value follows a
  category that a later load order pushes out of an engine slot) and writes
  `[AudioMenu]` only for categories with `slot < registered engine slots`
  (eight here; if no `uID<n>` setting is registered at all, eight is assumed
  rather than treating every category as slot-less).
- `Initialize()` (`kDataLoaded`) reads the file for every category with
  `slot >= engine slots`, snapshots the value into `uiVolume`, and applies it
  with `SetCategoryVolume` through `SKSE::GetTaskInterface()`; the same task
  logs each restored value (`Restored <FormID> <EditorID> '<label>' (slot n)
  volume x from '<path>'`) and only then sets `IsReady()`. Categories in engine
  slots keep the engine's own restore; a value in the plugin INI is ignored
  for them.
- A category without a defining file (runtime-created) cannot be keyed; it is
  logged as a warning and simply not persisted.
- Injected records are keyed to the file their FormID range belongs to, not
  to the plugin that carries them: AOS's `AOS_FootstepsNPC` (`00000F72`) gets
  `Skyrim.esm|000F72`, because `GetFile(0)` is Skyrim.esm. Still stable.

Verified in-game 2026-10-19 (run through `run-skyrim-test.ps1`): a seeded
`Audio Overhaul Skyrim.esp|065871=0.1500` was restored for `AOS_Waterfalls`
(slot 9) on the game thread before `IsReady()`; the twelve other slot-less
categories logged their keys with "no stored volume". The write path (slider
release) still needs a manual check.

## "Alle Sounds (global)" slider (follow-up 2026-10-19)

User report: Master at 0% does not mute everything. Our Master writes
`BSAudioManager::masterVolume` + `fAudioMasterVolume`; whatever the engine does
with that, mod categories with no parent (`_SPPF_SFX` from SkyParkour,
`WordWalls` from Voiced Word Walls) sit outside the `_AudioCategoryMaster`
tree, and categories without the menu flag are not on any slider.

Design of the global slider:

- It is a multiplier applied to every **root** sound category
  (`parentCategory == nullptr`), menu-visible or not. Children multiply their
  parent's volume, so scaling only the roots scales each sound exactly once
  (no G² on nested chains) and reaches categories without the menu flag.
  In this load order the roots are `_AudioCategoryMaster`, `_SPPF_SFX`, and
  `WordWalls`; they are logged at `kDataLoaded`.
- Applied as `root.volume = baseline × G` via `SetCategoryVolume` on the game
  thread. The per-category sliders and their `[AudioMenu]` INI lines are never
  touched. The baseline is captured the moment G leaves 100% and written back
  exactly when G returns to 100%, after which the plugin releases the roots,
  so engine or other-mod changes to a root while G is at 100% are respected.
- **Persistence (user decision 2026-10-19):** originally not persisted (a
  game starting muted with no trace in the Vanilla menu seemed confusing).
  The user asked for it to be saved, so the value is written to the plugin
  INI (`[Volumes] GlobalMultiplier`) on slider release and re-applied at
  `kDataLoaded` after the category restores. It is deliberately NOT written to
  `SkyrimPrefs.ini [AudioMenu]`, which belongs to the Vanilla master. The
  slider on top shows the current value, so a quieter start is visible.
- Blocklist: a root whose EditorID contains `PausedDuringMenu`,
  `FadeDuringDialogue`, `MuteSubmerged` or `MuteWhenSubmerged` is skipped
  (none of these is a root today; the check is defensive).

Open: whether the Vanilla master slider in fact drives `_AudioCategoryMaster`
rather than `BSAudioManager::masterVolume`. If the global slider mutes
everything and Master still does not, that is the likely answer and the
Master slider should then target `_AudioCategoryMaster` too.

## Reset (follow-up 2026-10-19)

- **Default value** of a category = the SNCT record's UNAM "Default Menu
  Value" (`BGSSoundCategory::defaultMenuValue / 65535`), which is exactly
  what the engine initialises `volumeMult` from when no `[AudioMenu]` slot
  carries the category (verified against the first in-game log: every
  unassigned category started at its UNAM). VNAM (static multiplier) is not a
  slider default — it is always applied on top. A record without UNAM (0)
  falls back to 100%. Master default is 100%.
- **Per-slider reset**: a `SmallButton("Reset")` in front of every slider,
  tooltip shows the target value. Applies live and persists like a slider
  release (the override is rewritten to the default rather than removed, so
  the `[AudioMenu]` slot and the plugin INI stay consistent with Vanilla).
- **Reset all**: button in the Global section; two-click confirmation — the
  first click arms it for 4 s (label changes to "Wirklich alle
  zuruecksetzen?"), the second click within that window resets every
  category, the master, and the global multiplier to 100%. Chosen over a
  Ctrl-modifier because it needs no keyboard and is discoverable.
- Labels use "ue" instead of "ü" because the Menu Framework's default font
  (Futura Condensed EN) only covers ASCII unless Cyrillic/… ranges are
  enabled in its INI; the game's own translated category names already
  showed "RÜSTUNG" fine, so this is a precaution for our own strings only.

## Pooled "Sonstige Mods" group (follow-up 2026-10-19)

Eleven groups were too many. A mod plugin keeps its own group only with at
least `kMinGroupSize` (2, in `AudioSliders.h`) menu sliders; smaller ones are
pooled into "Sonstige Mods", rendered last and collapsed by default. Pooled
sliders are relabelled "<mod name>: <category>" (the mod name is the file name
without extension) so the origin stays visible; sorting inside the pool is
alphabetical by that prefixed label. "Vanilla Game" is never pooled. With this
load order that yields Vanilla, Audio Overhaul Skyrim, Immersive Sounds -
Compendium, NAT-ENB, and Sonstige Mods (7 sliders) = 5 groups.

## Ghidra findings (SkyrimSE 1.6.1170, lab project, 2026-10-19)

Read with the lab's GhidrAssistMCP after the stale project lock was removed
with the user's OK. Addresses are AE 1.6.1170 (unpacked exe).

- `BGSSoundCategory::GetCategoryVolume` @ 140323210 =
  `staticMult/65535 × volumeMult × parent->GetCategoryVolume()` (recursive,
  1.0 at the root). Confirms the parent-chain model behind the global slider:
  scaling the roots scales every sound exactly once.
- `BGSSoundCategory::SetCategoryVolume` @ 140323270 stores `volumeMult` and,
  for menu categories, copies the value into the matching `[AudioMenu]` slot
  (`fVal<n>` setting data) via the slot lookup @ 140323790. The lookup walks
  the 8-entry table `gIniPref_uID0_AudioMenu` (0x50 bytes per slot, 8 slots)
  and **assigns the first free slot (uID == 0) to an unknown FormID** — the
  engine hands out slots itself; it just never writes them back to disk until
  `WriteAllSettings` (closing the Vanilla settings menu).
- `BGSSoundCategory::InitItemImpl` @ 140322fe0: on first call validates all
  8 slots (a uID that is not a menu SNCT is cleared and its fVal set to 1.0);
  then a menu category with a slot takes `volumeMult = fVal<n>`, otherwise
  `SetCategoryVolume(defaultMenuValue / 65535)` (UNAM). That is the whole
  Vanilla restore path: 8 slots, UNAM as default. Consequence for us: write
  `uID<n>` together with every `fVal<n>` (done since build 8), otherwise a
  stale on-disk uID makes the engine discard the value on the next start.
- `BSXAudio2GameSound::SetVolumeImpl` @ 140cc0be0 → volume helper @ 140cbb290:
  output = `BSAudioManager::masterVolume (+0x170) × sound volume (+0x70) ×
  category->GetCategoryVolume()`, then attenuations, clamped, converted to
  dB. So `masterVolume` is the live master gain; our Master slider writes the
  right field.
- **But** `BSGameSound::Update` @ 140cbb970 does not recompute volume. A
  volume change reaches playing sounds only through an audio-thread message.
  `papyrus::SoundCategory::SetVolume` @ 140a06370 → helper @ 140cba940 does
  `category->SetCategoryVolume(v)` and then
  `BSAudioManager::ComposeMessage(SOUND_MSG::VolumeChanged /*0x10*/, 0, 0, 0)`.
  That broadcast is what re-applies volumes to every active sound. It was
  missing from this plugin until build 9 — the reason Master (and category
  sliders, for sounds already playing) seemed not to "mute everything".
  `BroadcastVolumeChanged()` now follows every category, master and global
  change.
- Not found: a dedicated vanilla master-slider handler (data xrefs to the
  `fAudioMasterVolume:AudioMenu` Setting @ 142011840 are absent in the
  project). Given the volume formula above, the master slider can only act
  through `masterVolume` plus the same VolumeChanged broadcast.

## UI simplification (user decisions 2026-10-19, build 10)

- **Master slider removed.** In-game test (build 7): the global slider at 0%
  mutes everything audibly, the Master slider does not (mod categories with no
  parent, `_SPPF_SFX` and `WordWalls`, sit outside `_AudioCategoryMaster`, and
  the plugin did not yet broadcast VolumeChanged). The user considers Master
  redundant next to "Alle Sounds"; `fAudioMasterVolume` and
  `BSAudioManager::masterVolume` are no longer touched — the Vanilla menu owns
  them. The Ghidra findings above stay for reference.
- **Flat layout.** Collapsing groups were no faster than ESC → Settings →
  Audio, so every group is now an always-visible `SeparatorText` heading
  (Vanilla first, mods with several sliders, "Sonstige Mods" last); the page
  scrolls.
- "Alle zuruecksetzen" resets every category to UNAM and the global multiplier
  to 100% (and persists both).

## Vanilla-master safety net (build 11, 2026-10-20)

Build-7 test runs persisted `fAudioMasterVolume = 0` through the then-existing
Master slider; after the Master slider was removed, "Alle zuruecksetzen" could
no longer undo that, and the game stayed silent (log 00:03: `fAudioMasterVolume
= 0.0000` in memory). Two measures:

- "Alle zuruecksetzen" also restores the Vanilla master to 100% (Setting +
  `BSAudioManager::masterVolume` + VolumeChanged broadcast + INI write).
- One-time startup repair: if `fAudioMasterVolume` is 0 at `kDataLoaded` and
  the plugin INI has no `[Volumes] MasterRepaired` marker, it is set to 100%
  and the marker written. A master the user later sets to 0 in the Vanilla menu
  on purpose is left alone.
- Reset order fixed: Global is released to 100% before the category resets,
  so roots that are also menu categories (`_SPPF_SFX`, `WordWalls`) end at
  their default instead of the pre-reset baseline.

## Build 12: grouping by owning mod, English UI, compact layout (2026-10-20)

- **Grouping rule changed.** `GetFile(0)` (defining file) put AOS's renamed
  Vanilla categories (AMB → "$AOS_Ambience", FSTnpc, MAG) under Vanilla. Now a
  category belongs to the first file in its override chain
  (`TESForm::sourceFiles`) that is not an official file; only categories
  touched by nothing but Skyrim.esm, the DLCs, Creation Club, `_ResourcePack`
  and USSEP stay "Vanilla Game". (Winner-file grouping was rejected: for
  AudioCategoryAMB the winner is `AOS_ISC_Integration.esp`, not AOS.)
- **English by default, translatable.** All plugin strings have English
  defaults compiled in (`Translation::Strings`) and are overridden from
  `Data/Interface/Translations/QuickAudioSliders_<LANGUAGE>.txt` via
  `SKSE::Translation::ParseTranslation` at `kDataLoaded`; keys `$QAS_*`.
  English and German files ship in `config/Interface/Translations/`
  (UTF-16 LE with BOM, tab-separated). Category labels still come from the
  game's own table. Tooltip strings carry printf placeholders (`%.0f%%`);
  translators must keep them.
- **Compact layout.** No "<file> by <author>" captions, no "Other Mods" hint
  line, Reset All sits on the Global slider's row. Pooled labels: mod name
  shortened (cut at " - ", strip "Volume Slider"/"SE"), and when the category
  name already names the mod (SkyParkour, Standing Sound Stones, Crackling
  Fire) only the category name is shown; otherwise "<short mod>: <category>".

## Build 13: grouping by renamed FULL, root sliders decoupled (2026-10-20)

- Build 12's "first non-official file in the chain" rule moved every Vanilla
  category AOS merely touches (Effects, Footsteps, Voice, Music, Menus) into
  the AOS group; the user expects only visibly taken-over categories there.
  New rule for official-defined categories: compare the displayed FULL name
  with the Skyrim.esm original (table of all 18 base-game SNCT names, read
  from Skyrim.esm via houseCARL; the DLCs define no SNCT). Unchanged → Vanilla
  Game; changed → first non-official file in the override chain. Mod-defined
  categories keep their defining mod. Note: Skyrim.esm flags only Effects,
  Footsteps, Voice and Music for the menu; Menus/Magic/Ambience/NPC Footsteps
  only appear because a mod (AOS) set the flag — Menus stays Vanilla because
  its name is unchanged, which matches the user's intuition.
- Root categories that are also sliders (SkyParkour, Word Walls) no longer
  display the global value: while the global multiplier is active, their
  slider edits the root baseline and the engine gets baseline × global.

## Build 14: label cosmetics (2026-10-20)

Display only; records are untouched. Applied in this order, each skipped for
a label the user overrode:

1. **Override map.** `QuickAudioSliders.ini` `[Labels]`, key =
   `<plugin file>|<local FormID>` (the same key the volume store uses, e.g.
   `Audio Overhaul Skyrim.esp|00AA6E=Weapons`), value = display name shown
   verbatim. Default: empty. Labels that are `$Keys` can alternatively be
   overridden in `Interface/Translations/QuickAudioSliders_<LANGUAGE>.txt`
   (`$AOS_Ambience<TAB>Ambience`), because FULL names are resolved through
   the same translation table.
2. **Mod prefix stripped** inside a mod group: a leading acronym of the mod's
   short name ("AOS" for "Audio Overhaul Skyrim") or the short name itself,
   followed by `_`, space, `-`, `:` or `.`, is removed ("AOS_Ambience" →
   "Ambience"). Generic; no mod names in code.
3. **Title case for ALL-CAPS labels** longer than three characters with at
   least one letter and no lower-case letter ("RÜSTUNG" → "Rüstung",
   "WAFFEN" → "Waffen"); first letter after space/`-`/`_`/`/`/`(` is upper.
   Uses Win32 `CharLowerBuffW`/`CharUpperBuffW` on UTF-16, so umlauts work.
   Mixed-case names and short acronyms are left alone.

## Build 15: runtime per-mod sound categories (opt-in, 2026-10-20)

User decision: runtime variant instead of an add-on ESL. Initially off by
default; since the two-page layout (build 17) the user wants it **on by
default** (build 18) — the sliders live on their own "Mods" page, so the
"panel flooding" reason for opt-in is gone. Opt-out via `Enabled=0`; an
existing INI with an explicit value is always respected, the default applies
only when the key is missing.

Config in `QuickAudioSliders.ini` (created with defaults on first start):

```ini
[ModCategories]
Enabled=1      ; 0 = do not create runtime categories (no "Mods" page)
MinSounds=3    ; a mod needs at least this many eligible descriptors
```

Mechanics (all in `AudioSliders.cpp`, `PlanModCategories` /
`CreateModCategories` / `RepointModDescriptors`):

- Eligible descriptor (SNDR): defined by a non-official plugin AND its
  category is defined by an official file AND that category is not
  engine-managed (PausedDuringMenu*, SFXFadeDuringDialogue, MuteSubmerged, by
  Skyrim.esm FormID and by name) AND no Sound Record Distributor config that
  mentions "category" names both the plugin and the descriptor's FormID
  (`Data/SKSE/Plugins/SoundRecordDistributor/**/*.json|ini|toml|yaml`).
  Mods with their own SNCT are untouched (their descriptors point at mod
  categories).
- One category per (mod plugin, original parent): parent chain is preserved
  exactly, with one node inserted, so pausing/ducking via `Matches()` and the
  global multiplier via the root chain still work. `kMuteWhenSubmerged` is
  copied from the parent. If a mod yields more than one category, labels read
  "<mod> (<parent>)".
- Forms come from `IFormFactory<BGSSoundCategory>::Create()` (dynamic 0xFF
  FormIDs). SNCT/SNDR have no change-form in the save system, so nothing is
  written to .ess/.skse. `kShouldAppearOnMenu` is never set: the Vanilla menu
  would otherwise write 0xFF IDs into the eight uID slots.
- Re-pointing (`BGSSoundDescriptor::category`, GNAM) runs one frame after
  kDataLoaded via `AddTask`, after other plugins' kDataLoaded handlers; only
  descriptors still pointing at the planned parent are changed. The engine
  copies the category pointer into `BSGameSound::category` per playback, so
  every sound started afterwards uses the new category.
- Persistence: `[Volumes] mod:<plugin file>|<parent local FormID>` in the
  plugin INI (FormIDs of dynamic forms are not stable). Restored before the
  sliders are ready; default 100%. Panel: grouped under the mod, reset to
  100%, no engine slot.

Verification checklist for the user (not yet done in-game):

1. Set `Enabled=1`, start the game, check `QuickAudioSliders.log` for
   "Mod categories: N plan(s)", one "Mod category '…'" line per slider and
   "… re-pointed to runtime mod categories".
2. In the panel: new sliders under the mod groups (e.g. Sounds of Towns and
   Cities, Wildwood Echoes, Whales Off The Coast, …); move one to 0% and
   listen in a place where that mod plays (Wildwood Echoes: forest).
3. Underwater: a mod sound under Ambience must still mute when submerged.
4. Open/close a menu with a mod ambience playing: it must still pause like
   before.
5. Save, quit, restart: slider values return (log "Restored … mod:…").
6. Save bloat: inspect the new save with ReSaver (lab tool) — the created
   forms must not appear as created/changed forms; the .skse co-save size
   must not grow with each save.

## Build 16: Menus grouping and German Vanilla labels (2026-10-20)

- `Menus` landed under AOS because AOS changes the FULL from the plain
  "Menus" to the key "$Menus" (same text, now translatable). The takeover
  comparison now strips the `$` and compares case-insensitively, so this is
  "unchanged" and Menus stays Vanilla.
- Vanilla labels showed English in a German game although
  `interface/translate_german.txt` (in Skyrim - Interface.bsa) has
  `$Effects → Effekte`. Two fixes: the translator lookup now tries the key
  with and without its `$` (engine-loaded and SKSE-loaded entries may be
  keyed differently), and labels that fell back to the bare key are
  re-resolved once on the first panel render (`RefreshTranslatedLabels`),
  because SKSE imports per-plugin translation files (e.g. AOS's
  `$AOS_Ambience → Ambiente`) after kDataLoaded. The startup log now prints
  every `$Key → label` resolution and marks misses.

## Build 17: two pages (2026-10-20)

Section "Quick Audio Sliders" now has page **Volume** (Global + Reset All,
then the categories Settings → Audio also shows: Vanilla and mod categories
with the menu flag, grouped as before) and page **Mods** (only the runtime
categories from `[ModCategories]`, same grouping, labels and reset). The Mods
page is registered at kPostLoad only when `Enabled=1` in
`QuickAudioSliders.ini` (read directly from `Data/SKSE/Plugins/…` through
the VFS). Global and Reset All keep acting on both pages; the tooltips and
the Mods page hint say so.

## Build 19: no duplicate mod sliders, canonical translation path (2026-10-20)

- **Eligibility refined.** A descriptor is skipped when its plugin already
  owns a slider on the Volume page (AOS, ISC, and mods with their own SNCT):
  their sounds are adjustable there, a runtime copy only duplicated them
  (AOS alone produced six). New `[ModCategories] Exclude=a.esp,b.esp`
  (comma-separated, case-insensitive substrings of plugin file names) for
  mods the user does not want on the Mods page, e.g. footstep packs that are
  effectively covered by the Footsteps slider. One-descriptor sub-plans of a
  mod with several parents are dropped (their sounds stay on the Vanilla
  slider). Parents may be any Vanilla-defined, non-engine-managed category,
  renamed by a mod or not; the label uses the parent's slider label with the
  owner prefix stripped ("Sounds of Towns and Cities (Ambience)"), and
  friendly names for routing nodes ("Ambience (region)" for AMBr).
- **Label translation.** Build 18's log showed every `$Key` lookup missing
  at kDataLoaded, Vanilla ones included, although `interface/translate_german.txt`
  holds them; `$Weapons`/`$Armor` resolved only because a plugin file (SkyUI)
  defines them. So `BSScaleformTranslator::translationMap` is not where the
  engine keeps its own table. `Translation::Translate` now calls
  `SKSE::Translation::Translate` first — the translator's virtual
  `Translate()`, exactly what Scaleform uses — and falls back to the map.
  Additionally the owning mod's translation file is imported via
  `SKSE::Translation::ParseTranslation(<plugin name>)` before its categories
  are labelled (SKSE does not import every plugin's file by itself; AOS's was
  missing). The first-render refresh stays as a safety net.

## Build 21: page 2 renamed to "Auto Sliders" (2026-10-20)

"Volume" vs "Mods" was misleading (mods appear on the Volume page too). Page
1 "Volume" = every regular menu slider; page 2 "Auto Sliders" = the categories
this plugin creates. Page names are registered at kPostLoad, before any
translation table exists, so they stay English; the page hint is translated
("Regler, die dieses Plugin für Mods erzeugt …").

## Rename: page 2 "Auto Sliders" -> "Extra Sliders" (2026-10-20)

"Auto" described the implementation (the plugin creates the categories
itself), "Extra" describes the benefit (additional sliders that would not
exist otherwise). Page names are still registered at kPostLoad and stay
English; no `$QAS_*` string mentioned the old name.

## Build 22: self-documenting INI (2026-10-20)

`QuickAudioSliders.ini` now documents itself. A template in `AudioSliders.cpp`
(`kIniTemplate`) holds every section and key with its default and an English
comment: `[ModCategories]` `Enabled=1` / `MinSounds=3` / `Exclude=` (with an
example), `[Labels]` with a commented-out override example, `[Volumes]` with a
"persistence store, do not edit manually" note. `EnsurePluginIni()` writes the
full template when the file is missing and retrofits an existing file
line-based: missing sections are appended whole, missing keys are inserted at
the end of their section with their comment block; every existing line (user
values, user comments) is kept verbatim. Reading/writing goes through text-mode
streams, so line endings stay CRLF. `WritePluginVolume()` lost its own
first-write header; if the file disappeared since startup it simply calls
`EnsurePluginIni()` before the Win32 profile write (the previous session's
attempt to template this path produced syntax errors - kept minimal on
purpose).

## Startup crash fix: self-parsed translations (2026-10-27)

Intermittent access violation at startup (crash-2026-10-27-12-09-19):
`SKSE::Translation::ParseTranslation` inserts into the BSScaleformTranslator
BSTScatterTable while InitTESThread may still be rebuilding it (r14 = 0 in
do_insert; the 01:20 log shows 0xDEADBEEF, freed memory). Load-order timing
dependent; surfaced after LoreBox shifted load times.

Fix: QAS no longer writes into the engine translation table at all.
`QAS::Translation::Import` parses the `Interface/Translations/<name>_<lang>.txt`
files itself (UTF-16 LE BOM, `$Key<TAB>Value`, via BSResourceNiBinaryStream so
BSA-packed files resolve too; sLanguage with ENGLISH fallback) into a plugin-own
table, filled on the game thread during kDataLoaded before g_ready publishes.
Lookup order: own table, then the translator's virtual Translate (read-only),
then the raw translationMap scan. Both former ParseTranslation call sites
(main.cpp kDataLoaded, AudioSliders owner-mod import) now call Import.

## Weather sounds: no re-routing, VSfW group label (2026-11-01)

Nexus report (phbd01): weather sounds of Cathedral Weathers Unofficial Update
are not adjustable; Volume Sliders for Weather (VSfW, Nexus 49010) has no patch
for it. Prototyped and tested in-game, then dropped by user decision:

- Own runtime weather sliders (Rain / Snow / Wind / Thunder / Interior /
  Other, from WTHR sound lists + weather flags, own "Weather" page). Every load
  order needed another rule: NAT's own Rain / Thunder read as duplicates, VSfW
  + NAT without patch still showed two Rain / Thunder sliders.
- Automatic VSfW patch (move unpatched WTHR precipitation / thunder sounds into
  VSfW's categories). Worked, but re-sorting other mods' sounds is the job of
  VSfW or the weather mod; QAS presents the sliders mods provide.

Findings worth keeping: Vanilla weather sounds hang on `AudioCategoryAMB`
(07F80B); WTHR SNAM type 0 Default, 1 Precip, 2 Wind, 3 Thunder (houseCARL
renders them as flag names); entries may name a SOUN. Interior rain
`AMBWeatherRainInteriorLPSD` (05F721) is referenced by no record (engine
played). VSfW's base plugin defines Weather_Rain / _Snow / _Interior /
_Thunder (local 800/801/802/804) and its per-mod patches re-route sounds by
hand, including ones no WTHR names.

Kept: VSfW's categories show on the Volume page like any menu category; their
group is labelled "Volume Sliders for Weather" instead of the "... - Vanilla"
file name, which read as "no patch installed".

Follow-up from phbd01's log (QAS 1.0.0): VSfW's four sliders were present, but
no Cathedral Weathers group. Cathedral Weathers 2.23c itself defines
`Cathedral_AudioCategory_Rain` / `_Thunder` / `_Rain_Interior` (parent
AudioCategorySFXFadeDuringDialogue) WITH the menu flag (FNAM 0x3 / 0x2 / 0x2,
checked in the original ESP), so alone it shows on the Volume page. VSfW's
Cathedral patch overrides those three with the flag removed (0x1 / 0x0 / 0x0)
and moves the sounds into its own categories. Likely case in that log (not
verified, CWUU not inspected): the VSfW Cathedral patch hides the categories
while the Unofficial Update, loading later, routes sounds back into them.
(Not confirmed as the cause of the report: see the 2026-11-02 correction
below. The Unofficial Update re-routes a single interior descriptor, and
VSfW's sliders did control the outdoor rain and thunder.) A category that is
hidden but still used had no slider anywhere:
`PlanModCategories` skips sounds on mod-defined categories ("314 on mod-owned
categories" in that log) assuming the mod provides the slider.

Fix (`AddUnlistedModCategories`, part of `[ModCategories]`): every category a
non-official plugin defines without "Should appear on menu", not engine-managed
by name, with at least `MinSounds` descriptors pointing at it directly and a
plugin not in `Exclude`, gets an "Extra Sliders" entry that drives that
category itself (no re-pointing, no runtime form). Persisted under the normal
`<plugin>|<local FormID>` key, `[Labels]` overrides apply, default = UNAM.
Lab load order: one new slider, ISC's "Weapons (ISC)" (197 descriptors).
In-game run 13:53 clean (two earlier runs crashed in Community Shaders
raytracing / AltTabFix input polling while the user was using the PC; QAS not
on either stack).

Follow-up 2026-11-02 (phbd01 on 1.0.2: "no extra weather sliders"). Reproduced
in the lab instance AE-1.6.1170 with Cathedral Weathers 2.23c, VSfW 2.9.0
(base + Cathedral patch) and Cathedral Weathers Unofficial Update 2.58
(`Cathedral Weather Godrays.esp`, loaded after the VSfW patch): "Unlisted mod
categories: 0". The Unofficial Update overrides 100 WTHR records and exactly
one SNDR, `Cathedral_Rain_Interior_LP` (099AD4), back onto Cathedral's hidden
"Interior Rain" category; its WTHRs list that descriptor as a precipitation
sound in 13 weathers. Thunder and the outdoor rain descriptors stay on VSfW's
categories via the patch. One descriptor was below `MinSounds` (3), so no
slider. Fix (1.0.3): unlisted mod categories need only one descriptor;
`MinSounds` keeps applying to runtime categories only.

Correction after in-game listening (same day): `Cathedral_Rain_Interior_LP`
is NOT the main rain. The 1.0.3 commit (5bbe0eb), the first version of the
entry above and the code comment on `AddUnlistedModCategories` assumed it
was, because 13 weathers list it as a precipitation sound. Its conditions are `IsInInterior == 1` plus location
type keywords (house / inn / store / dwelling / player house, Dragonsreach,
Temple of Kynareth) and exclusions (Markarth, parts of Solitude, the College,
...); the outdoor rain loops (`Cathedral_Rain_Heavy_LP` and its Medium
counterpart; the other editor IDs and the FormIDs were not written down)
carry `IsInInterior == 0`. In the lab instance the interior loop was not
audible anywhere (Sleeping Giant Inn, Dragonsreach), so the 1.0.3 slider is
correct but drives a sound that did not play there. VSfW's Rain / Thunder
sliders DID control Cathedral's outdoor rain and thunder with the Unofficial
Update loaded, so phbd01's report (paraphrased, as recorded above: weather
sounds not adjustable with the Unofficial Update, and no extra weather sliders
on 1.0.2) was not reproduced; likely a missing / disabled / overridden VSfW
Cathedral patch on their side (asked for their load order). 1.0.3 stays in
the repo but is not released separately; the README says so next to the
version number.

## The plugin INI owns every volume (1.1.0, 2026-11-24)

Nexus report (imAurorangel, 1.0.2, MO2 + Root Builder list, SkyrimPrefs.ini
under OneDrive): "I set my general volume slider to 25%, when I reopen the
game it goes back to 100%". Their log covers only the start after the
restart: an existing, complete plugin INI, yet no `[Volumes]` value at all
("no stored volume" for all 175 sliders, no "Restored global multiplier"),
Vanilla master 1.0. Music, FlowerGirls SFX, Word Walls and SkyParkour start at
0.2 although none has an engine slot and the plugin restored nothing, so
another plugin restores volumes there, almost certainly Engine Fixes. Not
known from that log: whether "general volume" is our global slider or the
Vanilla master, and why nothing reached `[Volumes]` (the session that changed
the slider had been overwritten). NOT reproduced; the changes below remove the
gaps the report can have fallen into. Nothing of this was built or run when it
was written (no Windows toolchain in that session): build and test in the lab
before release.

Engine Fixes, read from its source (master, 7.0.21,
`src/patches/save_added_sound_categories.cpp`, `src/main.cpp`): at
`kDataLoaded` it calls `SetCategoryVolume` for every category that has an
entry in `Data/SKSE/Plugins/EngineFixes_SNCT.ini` (section = plugin file, key
= local FormID as 8 hex digits); it saves `volumeMult` of every category with
the menu flag, Vanilla ones included, whenever
`INIPrefSettingCollection::Unlock` runs. Consequences for the old design:

- Engine-slot categories were left to the engine's restore, so a stale
  Engine Fixes entry (or a SkyrimPrefs.ini that is not saved) won over the
  value the plugin had written.
- While the global multiplier is active, a root that is also a menu slider
  holds baseline x global in `volumeMult`; Engine Fixes saves that scaled
  value. If our `GlobalMultiplier` is then missing, the root stays scaled
  (matches the three roots at 0.2 in the log, though 20% can also be the
  user's own setting).

Changes:

- The store (`[Volumes]`) is applied to EVERY slider at startup, in the task
  one frame after `kDataLoaded`, i.e. after Engine Fixes. Supersedes "Categories
  in engine slots keep the engine's own restore" above. A restored engine-slot
  category also gets its `uID<n>` / `fVal<n>` written, so the Vanilla menu
  agrees.
- Migration, once (`StoreOwnsAllVolumes` marker): older versions never
  noticed Vanilla-menu changes, so for engine-slot categories a stored value
  is trusted only where it equals the engine's `fVal<n>`; otherwise the
  current value is taken over. A root that is also a menu slider (Word
  Walls, SkyParkour) is compared against stored x `GlobalMultiplier` as well,
  because the engine saves the scaled value on exit; when neither matches,
  the current value divided by the multiplier becomes the baseline. Found in
  the lab on 2026-11-24: without this, 0.8 at 50% came back as 0.4 and was
  then halved again.
- Changes made elsewhere are adopted: when the Journal Menu closes
  (`MenuOpenCloseEvent`), every menu slider whose value differs from
  `Entry::savedVolume` is written to the store. Extra Sliders are left out (a
  mod may duck its own hidden category temporarily). A root menu category
  changed in the Vanilla menu while the global multiplier is active is
  recognised by `volumeMult` no longer being baseline x global; the value
  divided by the multiplier becomes the new baseline (added 2026-11-24, lab
  test with Papyrus `SetVolume` in place of the Vanilla slider).
- Vanilla master: no slider, but `VanillaMaster` is stored (adopted at
  Journal close, written by Reset All and the startup repair) and re-applied
  at startup when it differs from `fAudioMasterVolume`. `masterVolume` equals
  the setting value 1:1, confirmed in Ghidra on 1.6.1170 (2026-11-24): the
  settings-menu handler @ 1409939b0 (case 0x1b) writes the slider value to
  `masterVolume`, sends `VolumeChanged` (helper @ 140cb6c30) and stores the
  same float in the setting; the audio init @ 1405d9a20 and the two reload
  paths @ 140648b30 / 14064a400 copy the setting into `masterVolume`
  unchanged; "defaults" @ 14064a060 sets both to 1.0. `ApplyVanillaMaster`
  does the same three steps. Not heard in-game.
- Every store write is read back. If the plugin INI does not take the value,
  it goes to `<My Games>/SKSE/QuickAudioSliders.ini`; a key present there
  wins on read and is removed once the plugin INI accepts a write again.
- `PersistGlobal` also stores the baseline of roots that are menu sliders.
- A slider that was moved but never reported "deactivated after edit" is
  persisted on the next frame it is inactive, or when any menu closes
  (`Entry::dirty`, `FlushDirty`).
- Support: the previous log is kept as `QuickAudioSliders.prev.log` (one old
  file only, by the user's decision: no pile of logs on users' disks);
  startup logs the store paths with their line counts; the 150-odd "no stored
  volume" lines became one summary line. Added 2026-11-25: the first line
  carries the date (the other lines only the time), and startup says whether
  Engine Fixes is loaded and how many values its `EngineFixes_SNCT.ini`
  holds (`Engine Fixes: loaded; EngineFixes_SNCT.ini with 4 value(s)`), so a
  "was X" in a `Restored` line can be traced to it. What to ask a user for:
  both logs, the plugin INI (and the fallback under My Games/SKSE if it
  exists), `[AudioMenu]` of SkyrimPrefs.ini and `EngineFixes_SNCT.ini`.

Changes after the code review of 2026-11-25 (they supersede the matching
points above):

- Migration: the review suspected that taking over the live `volumeMult`
  instead of `fVal<n>` lets a stale `EngineFixes_SNCT.ini` win. Not changed.
  Lab run R1 (1.7.104, Engine Fixes, SNCT with Effects/Voice 0.2, prefs 1.0 /
  0.8): Engine Fixes runs before us and its `SetCategoryVolume` fills
  `fVal<n>` in memory too, so both hold the SNCT value at that point. And
  that value is what the user heard under 1.0.2, which left the engine-slot
  categories to the engine and Engine Fixes; taking it over keeps the sound.
- The fallback file is one per Windows user, the plugin INI one per
  installation. The fallback therefore keeps one section per installation,
  `[Volumes.<FNV-1a of the plugin INI's real path, lower case>]`
  (`GetFinalPathNameByHandle` on the plugin INI; the path the game sees when
  that fails), with `PluginIni=<path>` for whoever reads the file. Other
  sections are neither read nor changed. Limit: installations that share the
  same real plugin INI (MO2 profiles of one instance, `overwrite/`) share the
  section, as they share the plugin INI.
- Adoption from the Vanilla menu no longer compares with `savedVolume` at
  Journal close. `volumeMult` of every menu slider and the master setting are
  noted when the Journal Menu opens; a timer thread queues a task four times
  a second while it is open, and a value that moved since the last look is
  stored. Reasons: (1) the game can be quit from the Journal without the
  close event's task ever running; (2) a value another mod set before the
  Journal opened (temporary Papyrus `SetVolume`) used to be stored for good.
  `fVal<n>` cannot tell the two apart: `SetCategoryVolume` writes it for
  every caller. Not a task that queues itself: SKSE empties the task queue in
  one go. A mod changing a menu category while the Journal is open (an MCM
  page lives in the Journal Menu) is still taken for the user. The poll also
  checks `UI::IsMenuOpen("Journal Menu")` and switches the watch off when a
  close event was missed.
- A root menu category set above the global multiplier in the Vanilla menu
  cannot be reached by any baseline (baseline <= 1). The baseline becomes 1.0
  and the root is set to the multiplier when the Journal closes, so it sounds
  the same before and after a restart; the log says "capped".

Test list for the lab: fresh INI; INI from 1.0.2 with and without changes made
in the Vanilla menu since; change in the Vanilla menu then restart; with and
without Engine Fixes (stale `EngineFixes_SNCT.ini`); plugin INI read-only;
global multiplier with a root menu category (SkyParkour, Word Walls); Vanilla
master at 50% across a restart; Reset All.

## Plugin INI without the Win32 profile API (2026-12-03)

Nexus report against 1.1.1: the global slider is back at 100% after a restart,
although the log says `Persisted ... (ok)`. Reproduced in the lab (1.6.1170,
MO2) with PrivateProfileRedirector 0.6.3rc1 and its default settings. It hooks
`Get/WritePrivateProfile*`, keeps changes in memory and writes a file after 64
changes, on a game save or at process detach. At detach the virtual file
system seems to be gone: its log says `Can't open file to write` / `Failed to
save file`, and the value is lost. Our read-back went through the same hooks,
so it saw the cached value, and the fallback file never came into play.
Whether the reporter uses PrivateProfileRedirector is not confirmed.

`src/PluginIni.cpp` now does all access to the plugin INI and the fallback
file with SimpleIni, i.e. plain file access:

- `Write` parses the file from disk, applies all changes, writes once and
  compares against a fresh parse from disk. A file that cannot be read is
  never replaced.
- Reads use a parse cache that is checked against modification time and size.
- Reset All and the baselines in `PersistGlobal` are collected into one write
  (`Stored N value(s) in one write (ok)`); the single lines say `(queued)`.
- Two SimpleIni gaps are worked around: keys that start with `#` would be
  comments, and comments after the last entry would be dropped. Blank lines
  may move on the first write; comments and values stay.
- The game's own `SkyrimPrefs.ini` still goes through the profile API on
  purpose, so that a redirector's cache and the file do not diverge.

Lab results with the redirector at its defaults: global slider dragged to 36%,
in the file at once, still 36% after quit and restart; master value kept after
a killed process; Reset All stored 11 values in one write (8 ms). Not tested
in game: the fallback file with the new code, PrivateProfileRedirector 0.6.2,
quitting through the game menu (all runs ended with `qqq` or a kill).

## Automatic weather sliders, second attempt (1.1.0, 2026-11-24)

Requested again after the VSfW / Cathedral / Reverb reports ("can't this be
dynamic instead of patched per mod"). The first prototype (2026-11-01) was
dropped because every load order needed another rule. This one has a single
rule and never touches a sound a mod already owns. Like the store rework it
was NOT built or run when written.

`PlanWeatherCategories` (after `PlanModCategories`, `[ModCategories]
Weather=1`): collect every WTHR sound entry of type Precip / Thunder / Wind
(SNDR, or SOUN -> SNDR); precipitation counts as Snow when the weather has the
Snow flag and not the Rainy flag, the type with the most votes wins per
descriptor. Then per descriptor:

- category defined by a non-Vanilla plugin -> left alone, and the type is
  marked "covered by a mod" (NAT, True Storms, VSfW and its patches);
- engine-managed Vanilla category, `Exclude`d plugin, SRD-assigned -> left
  alone;
- otherwise (still on Ambience etc., Vanilla descriptors included) -> runtime
  category per (type, parent), re-pointed like the per-mod categories. Label
  "Rain (weather)", or "Rain (weather, other)" when a mod slider covers the
  same type, plus the parent name when one type has several parents. Key
  `weather:<Type>|<parent local FormID>`. Pseudo owner "Weather" gives the
  group heading. A descriptor already planned into a "<Mod> (Ambience)"
  category moves to the weather plan.

Type "Default" entries are skipped (general ambience). Not found this way:
`AMBWeatherRainInteriorLPSD` (no record references it) and any sound a mod
plays by script. To check in the lab: Vanilla weathers only; NAT; True
Storms; VSfW with and without patch; Cathedral + Unofficial Update; that
re-pointing Vanilla descriptors off Ambience has no side effect (ducking,
interior muffling).

## "Now playing" view: what CommonLib shows (not implemented)

Idea: a page listing the sounds playing right now with the slider that
controls each, so "slider has no effect" reports answer themselves. From the
CommonLibSSE-NG headers (commit 12d61f3):

- `BSAudioManager::activeSounds` is a `BSTHashMap<uint32, BSGameSound*>`.
- `BSGameSound` has `IsPlaying()`, `volume`, `resourceID` (file hash, no
  name) and `QCategory()` -> `BSISoundCategory*`; `BGSSoundCategory` derives
  from it, so the controlling slider is the first entry up the parent chain.
- No back pointer to the descriptor form, so a row could show category, file
  hash and volume, not an editor ID.

Open and the reason it is not built: nothing in the headers says which thread
owns `activeSounds` or which lock guards it (`ownerThread` / `ownerThreadID`
suggest the audio thread). Iterating it from the render or game thread
without that lock can crash. Needs Ghidra on 1.6.1170: find who inserts into
/ erases from the map at +0x28 and under which lock, then decide.

Ghidra, 1.6.1170, 2026-11-24 (decompiler plus a byte scan of the unpacked
exe, because the project has no call xrefs): `BSAudioManagerThread::
ThreadProc` @ 140cb6eb0 loops over the message pump @ 140cb3930 and the
update @ 140cb5420. `activeSounds` is looked up in the message processor
@ 140cb3b10, iterated in 140cb5420 / 140cb76d0 and erased from in 140cb0170
(only caller: 140cb5420), all without any lock. The `BSReadWriteLock`
@ 1431ca5d0 seen there guards `stateMap` (+0x58), the per-handle
`BSSoundInfo` copy the update fills from `activeSounds`; the `BSSpinLock`
@ 1431ca5d8 guards the message-queue swap. So `activeSounds` is owned by the
audio thread and has no lock a plugin could take: do not iterate it from the
game or render thread. Not established: the thread of two further call sites
of the message processor (140caff5b, and the callback @ 140cb0400, which has
no direct caller). A view would have to read `stateMap` under the read lock
(no category in `BSSoundInfo` as far as the headers show) or hook the audio
thread.

### Built as "recently requested sounds" (2026-11-24)

Page "Now Playing" (`src/NowPlaying.cpp`, `[NowPlaying] Enabled=1`). Instead
of the audio manager's maps it hooks the descriptor: `BSAudioManager::
GetSoundHandle` @ 140cb11a0 calls `descriptor->DoResolve(resolution)` before
it creates the sound and posts `LoadForPlayback`, so a vtable hook on
`BGSStandardSoundDef::DoResolve` (index 1, @ 140325cd0) sees every sound that
is started through a descriptor, on the thread that asks for it. The hook
calls the original and, on success, notes the descriptor under a mutex (at
most 64 distinct descriptors, dropped two minutes after their last request).
The page resolves name and plugin from an index built at `kDataLoaded` and
finds the slider by walking the category's parents (`Audio::SliderFor`).

- What stays listed (changed 2026-11-25 after the user tried it in game): a
  looping sound is requested once and then plays on, so with a plain
  two-minute limit the interior rain vanished while it was still heard. Now
  a loop (`LengthCharacteristics::Looping::kLoop`) stays until the next
  loading screen, a single sound for two minutes, and a loading screen
  (`Loading Menu` opening) empties the whole list: what was requested in the
  old place is of no interest in the new one. The page shows two sections,
  "Loops" and "Single sounds". Limits: when a loop stops is not known, so a
  listed one may be silent; a loop that plays on across a loading screen
  without being requested again (suspected for the weather after fast
  travel, not checked) is no longer listed. A real "is playing" needs the
  sound's handle, which the descriptor hook does not see.
- The table header gets a band in the theme's text colour; the framework's
  themes leave `TableHeaderBg` transparent.
- It records all the time, not only while the page is open: SKSE Menu
  Framework freezes the game while its window is shown, and the sound one
  asks about was heard before.
- Not listed: sounds started by file (`GetSoundHandleByFile`, voice lines,
  most music). Listed although possibly never audible: a handle that is
  created and not played, and anything else that calls `DoResolve` (precache
  was not checked).
- Names are the editor IDs noted at load time (see below); a descriptor
  without one shows as `<plugin>|<local FormID>`.
- First hook into game code in this plugin. Run on 1.6.1170 and on 1.7.104
  in a large load order (2026-11-24): the list fills, the slider column
  shows "Effekte", "Fußstapfen", "Thunder (weather)", no crash in 25 game
  starts with the hook installed; `Enabled=0` registers no page and no hook.
  Not measured for cost.
- Sound names: `GetFormEditorID()` returned nothing for sound descriptors,
  on 1.7.104 even with Native EditorID Fix installed. Ghidra (1.6.1170):
  `BGSSoundDescriptorForm::SetFormEditorID` @ 140324160 only files a hash of
  the name in a map (@ 142010880) for `GetSoundHandleByName`; the string is
  not kept. So the plugin hooks that function through the vtable (index
  0x33) at plugin load and notes the names while the records load, then
  copies them into the index at `kDataLoaded`. Result: 3297 of 3297
  descriptors named on 1.6.1170, 3338 of 3338 on 1.7.104; the page shows
  `AMBrWindForestPineGustB01`, `NPCDogBarkDistantSD`, `FSTPlayerDirtJumpDownSD`.
  A plugin that hooks the same vtable slot is chained, not replaced.

## After the lab report (2026-11-24, `docs/test-report-1.1.0.md`)

Changed in reaction to the report, again without a build (written in the
cloud session; rebuild before release):

- A weather plan with a single descriptor is dropped when a mod already has a
  slider for that type: NAT, True Storms and VSfW each left exactly one
  thunder descriptor behind, which gave a "Thunder (weather, other)" slider
  in every load order. The sound stays on its Vanilla slider and is logged.
- Every weather slider logs its sounds with FormID, defining plugin and last
  overriding plugin (`SourceFilesText`), so a report can be judged from the
  log.
- `ParentLabel` names `AudioCategoryAMB` (07F80B) "Ambience" instead of the
  raw "AMB".

Left as is, known from the report:

- Two sliders for one type when its sounds hang on two Vanilla parents (rain
  on Ambience and on Effects with Azurite): one runtime category has one
  parent, and moving a sound to another parent would change its ducking.
- A slider dragged while the mod menu closes is stored at the next game menu
  event, not at once.
- A root menu category with an engine slot is restored and mirrored on every
  start while the global multiplier is active (the game saves the scaled
  value on exit); the Vanilla menu shows the scaled value for it.
- With a read-only plugin INI, "Cannot write" appears on every start (the
  template wants to add a key).
- Not run at all: a real slider in Settings > Audio, SkyParkour, a real
  long-used 1.0.2 INI, and everything that needs ears.

## Startup crash fix 2: no translator member reads, engine lookup deferred (2026-11-28)

Nexus bug report (Timbles, 2026-11-27; AE 1.6.1170, ScaleformTranslationPP
1.8, SexLab): access violation at kDataLoaded in `Translation.cpp` `Lookup`,
`translationMap.find()` hit a key slot holding UTF-16 text
(`test dword ptr [rdx+0x10]`, QuickAudioSliders.dll+0D2BCA in 1.1.0), while
labelling SexLab's `$SSL_SFXVolume`. Reproduced in the AE-1.6.1170 instance
with STPP 1.8 and a test ESL holding a menu category FULL
`$QASTest_Untranslated`: same instruction and offset. Not reproduced with
STPP 1.10 (1.1.0 passes there). STPP 1.8 installs its own translator, so the
kTranslator state is not a BSScaleformTranslator and `translationMap` is
foreign memory; the miss of both earlier lookup stages is what reaches it.

Fixes: (1) `Lookup` no longer reads any translator member; it uses only our
table and the translator's virtual `Translate()` (same shape as Notification
Tweaks). (2) Until the first menu render (`Translation::EnableEngineLookup`
in `BeginPage`) only our table is consulted, so nothing touches the engine's
translation table at kDataLoaded; Vanilla `$` labels start English and are
translated by the existing first-render retry, which now also swaps the
parent name in runtime "<Mod> (<Parent>)" labels. Verified with STPP 1.8 and
1.10: no crash, `$Effects` etc. re-translated to German on first render, the
untranslated test key falls back to `QASTest_Untranslated`. Startup log lines
show English labels now; group sort order is decided on those.
