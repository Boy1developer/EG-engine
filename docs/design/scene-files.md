# Design note: one file per scene

Status: proposal, not scheduled. Written during the robustness pass (Step 21)
to record the trade-offs before anyone starts.

## Problem

A project is a single `.egproj` manifest (format v2,
`kCurrentProjectFormatVersion = 2`) that embeds every scene in full: each
`ProjectScene.document` is the complete serialized scene JSON stored as one
string inside the manifest (`include/eg/engine/Project.hpp`).

Consequences:

- Every save rewrites the manifest with all scenes, even for a one-object
  tweak in one scene. Save cost and dirty-check cost grow with the whole
  project, not with what changed.
- Version control merges hurt: two branches editing different scenes still
  conflict, because each scene document becomes a small number of very long
  lines inside one file.
- The backup story is all-or-nothing: the `.bak` fallback mirrors the whole
  project, and so does opening. One corrupt scene document endangers the
  whole project file (the loader's recovery covers manifest-level damage
  well, but the blast radius is everything).
- Scene recovery files (per-scene, in the settings directory) already
  follow the opposite granularity, which hints at the natural split.

Note: format v1 already listed scene files by path (`legacyPath`), and the
loader reads those into `document` today. The upgrade machinery exists; the
embedded format simply replaced it.

## Options

A. **Stay embedded (status quo).** One portable file, trivially copied and
   emailed. Save As is a folder copy either way (assets live beside the
   manifest already). Costs above remain.

B. **One file per scene (format v3).** The manifest lists scenes by
   project-relative path; each scene is a `.egscene` file under `scenes/`
   (the document text is already exactly that format, so the serializer
   does not change). Saves touch only what changed; merges become
   per-scene; corruption is per-scene.

C. **Hybrid (embed small projects, split large ones).** Rejected: two
   load/save paths and two sets of edge cases for a problem B solves
   uniformly.

## Migration (option B)

- Manifest v3: `scenes: [{name, path}]`. Loader accepts v1 (existing
  reader), v2 (embedded; read into memory unchanged) and v3. Unknown newer
  versions still refused.
- First save under v3 writes each scene document to
  `scenes/<scene-name>.egscene` (unique, filesystem-safe names) and flips
  the manifest to paths. No scene-format change is needed: the embedded
  document is already a standalone scene document.
- Atomic multi-file save ordering is the crux. Write order:
  1. Write every changed scene file durably (temp + rename + fsync, with
     its own `.bak`, reusing the Step 3 writer).
  2. Write the manifest last (durable rename) - the manifest rename is the
     commit point.
  A crash between 1 and 2 leaves new scene files under the old manifest:
  acceptable, because scene files are independent documents; the project
  still opens, at worst with slightly newer scene contents than the
  manifest timestamp suggests. The reverse order (manifest first) could
  reference scene files that do not exist yet and is not acceptable.
- Undoing a save therefore means: scene files are overwritten in place.
  Their individual `.bak` files are the rollback, mirroring today's
  whole-manifest `.bak`.
- Save As: copy the folder (manifest + `scenes/` + `assets/`) as today,
  then save. No embedded rewrite needed.
- Rename/reorder scene: manifest-only change, plus a file rename
  (write new file, update manifest, delete old) to keep names and paths
  in agreement.
- Recovery alignment: per-scene recovery files already exist; with B the
  autosave writes only the active scene's file, matching the recovery
  granularity.

## Tests

- Round-trip: open a v2 project, save, reopen the v3 folder; scene names,
  order, active scene and every scene document byte-identical.
- Crash-during-save simulation: interrupt between step 1 and 2 (test hook
  or killed process in CI is impractical - simulate by truncating the
  sequence manually in a test: write scene files, skip manifest, reopen).
- One corrupt scene file: that scene errors, the rest of the project
  opens; today the same corruption endangers the whole manifest.
- Merge friendliness: edit scene A on one branch, scene B on another;
  merge is clean (manual demonstration, not a CI test).

## Recommendation

Option B, as its own step after the robustness plan, never bundled with
other format work. The manifest-last ordering plus per-scene `.bak` keeps
the durability guarantees from Steps 3-4 intact. The main risk is the
multi-file save ordering, which the tests above pin down; the migration
reader for v1/v2 already exists, so the loader side is mostly done.
