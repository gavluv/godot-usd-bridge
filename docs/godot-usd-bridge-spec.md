# Godot USD Bridge — Spec & Task Breakdown (v2)

**Status:** Active · **Updated:** November 2026

A C++ GDExtension adding native OpenUSD import to Godot 4.x. Windows is the primary development and target platform. Runtime loader first, editor integration second. Goal: a production-quality, maintained native USD importer for the Godot community — real OpenUSD, shipped with prebuilt binaries and CI.

---

## 1. Landscape & Positioning (verified June 2026)

The original premise ("Godot has no USD support") holds in spirit but needs precision:

| Prior art | What it is | Why the gap remains |
|---|---|---|
| `meshula/usd-godot` | Native GDExtension prototype by Nick Porcino (Pixar/USD ecosystem). Runtime stage manipulation from GDScript, import/export, variants. | macOS-centric (.dylib), ~23 commits, no releases, no editor import pipeline. Validates feasibility; its `docs/embeddingUSD.md` is useful reference. |
| `tefusion/godot-usd` | GDExtension registering an `EditorSceneFormatImporter` for `.usda`, plus a GDScript API over stage/prim data. UsdGeom, UsdShade (via tydra), WIP UsdSkel; Godot 4.4. | Built on `tinyusdz` (see below), so it inherits the composition limits ADR-001 rejects. ~40 commits, no releases, last commit March 2025. Its author frames the goal as moving richer scene data out of Blender rather than general USD import, and scope is Blender-exported `.usda`. *(verified August 2026)* |
| `V-Sekai/godot-usd` | Addon that round-trips through Blender. | Not native — requires Blender installed; no USD API access. |
| `godot-proposals` #7744, discussions #5469/#7436 | Open proposals debating built-in USD. | Demand documented; nothing landed in core. |
| `tinyusdz` | Dependency-free C++14 USD reader. | **Explicitly rejected** for this project: incomplete composition semantics — full composition correctness requires real OpenUSD. Record this as a decision (ADR-001). |

**Differentiation statement:** the first *released, Windows-first* USD importer for Godot built on **real OpenUSD** — drag a `.usd` into the FileSystem dock and it imports like glTF, with prebuilt binaries and CI.

---

## 2. Goals & Non-Goals

**Goals**
- Import `.usd` / `.usda` / `.usdc` stages into Godot scene trees: Xforms, meshes (with correct triangulation and primvar handling), then materials, subsets, variants, instancing.
- Ship tagged releases with prebuilt Windows binaries; CI from day one.
- Acceptance-tested against real assets (Pixar Kitchen Set, USD-WG assets, Blender exports).

**Non-Goals (current cycle)**
- Hydra viewport / render delegate (meshula's angle; massive scope).
- Export (Godot → USD), UsdSkel/animation, MaterialX, physics schemas.
- macOS support (Linux comes earlier, for CI sanity; macOS only on demand).

`.usdz` read support is a cheap-ish add (OpenUSD reads the package natively; textures need buffer-loading) — parked as a v0.2 stretch, not a goal.

---

## 3. Pinned Stack

| Component | Pin | Notes |
|---|---|---|
| OpenUSD | **v26.05** (latest release) | Boost-free since 24.11. Core-only build: `PXR_ENABLE_PYTHON_SUPPORT=OFF`, `PXR_BUILD_IMAGING=OFF`, `PXR_BUILD_MONOLITHIC=ON`. Remaining hard deps: oneTBB, MaterialX (via `usdMtlx`, even with imaging off). |
| Godot | **4.6** (develop/test on latest 4.6.x patch; 4.6.3 at decision time) | `compatibility_minimum = 4.6` in `.gdextension`. Patch releases don't change the extension API — track them freely. *(OQ-1 resolved.)* |
| godot-cpp | Submodule on a **v10/`master`** commit; targets 4.6 via `api_version` (no 4.6 branch/tag yet — re-pin to the v10 stable release branch when it ships) | Must build with **exceptions ON** (overrides godot-cpp default) and **RTTI ON**; USD requires both. |
| Toolchain | MSVC (VS 2022), CMake ≥ 3.26 | **Dynamic CRT (`/MD`) everywhere** — godot-cpp defaults to static CRT on Windows; must be overridden to match `usd_ms.dll`. |
| Build system | CMake + CMakePresets | Settled (USD is CMake-native). SCons dropped. |
| CI | GitHub Actions | `windows-2022` pinned *(corrected July 2026: `windows-latest` now ships VS 2026 only — the runner follows the VS 2022 toolchain pin)*; `ubuntu-latest` added in v0.2+. USD install cached via `actions/cache`, keyed on the build-script hash. Headless Godot downloaded at the **exact pinned 4.6.x version**, never "latest". |
| Tests | GUT (in-engine, GDScript) + golden `.usda` fixtures; **doctest** for C++ unit tests of `translate/` | Headless via `godot --headless`. *(OQ-3 resolved July 2026 — see ADR-005: doctest added at the v0.1 kickoff; GUT covers the in-engine end-to-end layer, doctest the pure math beneath it.)* |

### Linking & packaging model (v0.1 decision)

**Monolithic shared:** ship `usd_ms.dll` and its load-time dependency closure — `tbb12.dll`, `MaterialXCore.dll`, `MaterialXFormat.dll` — alongside `libgodot-usd.dll`, declared leaf-first in the `.gdextension` `[dependencies]` section. *(Closure verified July 2026 via `dumpbin /dependents` on the v26.05 build: MaterialX is a core-USD dependency through `usdMtlx` even with imaging off — 4 DLLs, not the 2 originally assumed here — while `tbbmalloc*.dll` is not load-time required.)* Static-linking USD into the extension DLL is deferred — USD's `TF_REGISTRY` machinery relies on static initializers that static linking can strip, and shared is the well-trodden Windows path.

**The known landmine:** even monolithic builds require USD's `plugInfo.json` resource tree (`usd/` directory) discoverable at runtime. We ship it next to the binaries and call `PlugRegistry::RegisterPlugins()` explicitly at extension init with a path resolved relative to the extension library. M0 includes an integration test that fails loudly if registration breaks.

### Build reproducibility without Docker

**Decision: no containerized build (ADR-002).** A containerized Windows build was the traditional answer to pre-24.x USD's dependency sprawl (Boost especially). The 26.x core-only build is small enough that it doesn't need one; it's handled by:

1. `scripts/build_usd.ps1` — clones OpenUSD at the pinned tag, invokes `build_usd.py` with `--no-python --no-imaging --no-examples --no-tutorials --no-tools --build-monolithic --onetbb --build-variant release`, installs to `thirdparty/usd-install/` (gitignored). *(Flags verified July 2026 against the v26.05 source; `--onetbb` is the default there — passed explicitly to record the ADR-003 decision. oneTBB → `tbb12.dll`, matching `[dependencies]`.)*
2. GitHub Actions as the reproducibility layer — the USD build runs once per pin-bump and is cached.

Revisit Docker (Windows containers + VS Build Tools) only if local/CI drift becomes a real problem.

---

## 4. Architecture

```
godot-usd-bridge/
├── src/
│   ├── register_types.{h,cpp}    # GDExtension entry; PlugRegistry init
│   ├── usd_stage_loader.{h,cpp}  # public runtime API (GDScript-callable)
│   ├── platform_fixup.h          # force-included; #undefs windows.h macros that collide with godot-cpp
│   ├── translate/                # Core translation (editor-independent)
│   │   ├── conventions.{h,cpp}   # metersPerUnit, upAxis → root transform
│   │   ├── xform_convert.{h,cpp} # GfMatrix4d → Transform3D
│   │   ├── mesh_convert.{h,cpp}  # triangulation, primvars, vertex split, winding → MeshData
│   │   ├── imageable.{h,cpp}     # per-prim purpose and visibility
│   │   ├── stage_import.{h,cpp}  # UsdStage → Node3D tree
│   │   ├── mesh_import.{h,cpp}   # MeshData → ArrayMesh, MeshInstance3D
│   │   └── material_import.{h,cpp}  # v0.2
│   └── editor/                   # v0.3: scene format importer plugin
├── tests/                        # doctest exe for the pure translate/ files; fixtures/ (.usda)
├── extern/                       # submodules: godot-cpp, doctest
├── scripts/                      # build_usd.ps1, check_godot.ps1, format.ps1, gen_compile_commands.ps1
├── thirdparty/usd-install/       # gitignored build output
├── addons/godot-usd-bridge/      # distributable: .gdextension, dlls, usd/ resources
├── demo/                         # Godot test project: smoke scene, tools/dump_stage.gd
├── docs/adr/                     # ADR-001 (OpenUSD over tinyusdz), ADR-002 (no Docker), ADR-003 (oneTBB over classic Intel TBB), ADR-004 (godot-cpp v10/master + api_version), ADR-005 (doctest), ADR-006 (primvar vertex splitting), ADR-007 (mesh convention conversion in the pure layer), ...
└── CMakeLists.txt + CMakePresets.json
```

In `translate/`, files that touch only USD and godot-cpp's math types build into both the extension and the doctest exe: `conventions`, `imageable` and the `*_convert` files. The `*_import` files build engine nodes and resources and go into the extension only. A pure file with no `*_import` counterpart takes no suffix.

**Two API layers, built in order:**

1. **Runtime loader (v0.1–v0.2):** `UsdStageLoader.load(path) -> Node3D` callable from GDScript. Fast to demo, zero editor plumbing, exercises the whole translation core.
2. **Editor importer (v0.3):** wraps the same core so `.usd` files import as `PackedScene` from the FileSystem dock. Preferred class: `EditorSceneFormatImporter` (the glTF/FBX pathway — inherits the standard 3D import dock). A spike task verifies its virtuals are overridable from GDExtension on the pinned Godot version; fallback is `EditorImportPlugin`.

**Convention normalization (applies to everything):**
- `metersPerUnit` (USD default 0.01) → uniform scale to Godot meters.
- `upAxis` stage metadata: Y is USD's default but Z-up stages are common (Houdini, some Blender exports) → root rotation.
- Winding: USD default orientation is `rightHanded` (CCW); Godot front faces are clockwise → swap the second and third index of each triangle (as Godot's glTF importer does on import). Respect per-mesh `orientation = leftHanded`.
- Prim names sanitized to valid Godot node names; prim path stashed in node metadata for traceability.

---

## 5. Milestones

### M0 — Walking Skeleton *(de-risks ~80% of project risk before any importer logic)*
**Done when:** the extension loads in the Godot editor on Windows, opens a `.usda`, and prints the prim tree (path + type) to Output — locally and in CI.

### v0.1 — Core Geometry Import
Xform hierarchy → `Node3D` tree; `UsdGeomMesh` → `MeshInstance3D`/`ArrayMesh` with n-gon triangulation, **faceVarying primvar handling via vertex splitting** (normals + `st` UVs — this is the heart of the importer, not a follow-up), winding flip, unit/axis normalization, purpose/visibility handling (`guide` geometry and invisible prims imported hidden).
**Done when:** Pixar Kitchen Set loads with correct geometry, orientation, and scale (untextured is fine).

### v0.2 — Materials & Subsets
`UsdPreviewSurface` → `StandardMaterial3D` (base color, metallic, roughness, normal, emissive, opacity modes); `UsdUVTexture` resolution via Ar with correct sRGB/linear handling; **GeomSubsets → ArrayMesh surfaces** (moved up from v0.3 — real assets are multi-material); `doubleSided` → cull mode.
**Done when:** a textured USD-WG / NVIDIA sample asset renders sensibly. Stretch: `.usdz` read.

### v0.3 — Editor Integration, Variants, Instancing
Scene format importer registration; import options (variant set selections enumerated from the stage, payload load policy, scale override); scene-graph instancing → shared `ArrayMesh` resources; `PointInstancer` → `MultiMeshInstance3D` (a genuine differentiator). **Composition itself needs no work** — `UsdStage::Open` returns the composed stage; v0.3 is about *exposing* composition features, not implementing them.
**Done when:** v0.3.0 tagged release with prebuilt Windows addon zip and install docs.

### Backlog (post-v0.3)
Linux/macOS binaries · AssetLibrary submission · export · UsdSkel · time-sampled xform animation · Hydra preview · MaterialX · loading stages packed in an exported game (USD reads OS files, so `res://` paths inside a PCK need an Ar resolver over Godot's `FileAccess`).

---

## 6. Task Breakdown

Sizing: **S** ≤ half day · **M** 1–2 days · **L** 3+ days. Order within a milestone is the intended sequence.

### M0 — Walking Skeleton
| # | Task | Size |
|---|---|---|
| 0.1 | Repo scaffold: layout above, godot-cpp submodule pinned, .gitignore, MIT LICENSE (+ OpenUSD license text for binary redistribution), README stub | S |
| 0.2 | CMake superstructure + `CMakePresets.json` (windows-debug/release); builds a hello-world GDExtension class against godot-cpp with `/MD`, exceptions, RTTI | M |
| 0.3 | Hello extension in-engine: `UsdBridge` RefCounted with `ping()`; `.gdextension` file; demo project loads it | S |
| 0.4 | `scripts/build_usd.ps1`: pinned OpenUSD v26.05 core-only monolithic build → `thirdparty/usd-install/` | M (mostly wall-clock) |
| 0.5 | Link `usd_ms` + TBB into the extension; copy `usd/` resources into addon; `PlugRegistry::RegisterPlugins()` at init, path-relative to the extension DLL | M ⚠ *the landmine task* |
| 0.6 | Smoke test: `UsdBridge.open_stage(path)` traverses and prints prim tree; checked-in `.usda` fixture | S |
| 0.7 | CI: GitHub Actions windows job — cached USD build, extension build, headless smoke test via `godot --headless` (exact pinned 4.6.x binary) | M |

### v0.1 — Core Geometry Import
| # | Task | Size |
|---|---|---|
| 1.1 | Conventions module: read `metersPerUnit` + `upAxis`, produce root correction transform; fixture tests (Y-up cm stage, Z-up m stage) | S |
| 1.2 | Xform import: traversal with `UsdGeomXformCache`; `Xform`/`Scope` → `Node3D`; node-name sanitization; prim path in metadata | M |
| 1.3 | Mesh extraction: `points`, `faceVertexCounts`/`faceVertexIndices`; fan triangulation (document convex assumption; ear-clip later if assets demand it) | M |
| 1.4 | Primvar engine: normals (authored attr or primvar) and `st` UVs across `vertex` / `varying` / `faceVarying` / `uniform` / `constant` interpolations; indexed primvars via `ComputeFlattened()`; **vertex splitting for faceVarying** | **L** — the meat |
| 1.5 | Winding & orientation: CCW→CW index flip; honor `orientation = leftHanded`. *(The flip lives in `to_mesh_data`, so `MeshData` holds winding and UVs in Godot's conventions (ADR-007). Each triangle's second and third indices are swapped after the dedup walk, which leaves the vertex buffers identical for both orientations. `orientation` is resolved once, in the prim overload: `leftHanded` skips the flip, an unrecognized token falls back to `rightHanded` with a warning, and a blocked attribute falls back silently. Orientation authored only as time samples, or with the wrong value type, also reads as `rightHanded`, with no warning.)* | S |
| 1.6 | Purpose & visibility: hide `guide` geometry and invisible prims (import option later). *(Hidden rather than skipped, unlike this row's original plan: nodes get `Node3D.visible = false`, so the imported tree keeps the shape of the prim tree and the data stays available, as Godot's glTF importer does for hidden nodes. `to_imageable_data` in `src/translate/imageable.cpp` decides per prim, and `import_prim` threads the computed purpose down the traversal. Visibility prunes in both USD and Godot, so only the prim that authors `invisible` gets the flag; Godot hides its descendants, `top_level` ones included. Purpose does not prune, so only gprims are hidden by it, and a `default` prim under a guide Xform stays visible. `render` and `proxy` import like `default`. Every node gets a `usd_purpose` meta holding its computed purpose. Opinions on prims that are not Imageable are ignored, as USD ignores them. An unrecognized token falls back to visible and warns on the prim that authors it; a blocked `visibility` falls back silently. Visibility authored only as time samples imports visible, since everything is read at default time. Purpose authored only as time samples, or with the wrong type, computes as `default` and so escapes a guide parent; that is OpenUSD's own resolution as of v26.05. The purpose-visibility attributes of `UsdGeomVisibilityAPI` are not read; see task 3.3.)* | S |
| 1.7 | `ArrayMesh` assembly + `MeshInstance3D` wiring: `godot_mesh()` writes the normals and UVs task 1.4 computes, and `tools/dump_stage.gd` prints them so goldens can assert them. *(A channel is written only when its length matches the vertex count. `MeshData` already guarantees that, and doctests pin it where splits and compaction change the lengths; the check stays because Godot rejects the whole surface on a mismatch, not just the channel, and `import_mesh` reports a mismatch as an internal error naming the prim. Tangents are not written: with normals present Godot stores a placeholder, and real ones arrive with v0.2's normal maps. Godot 4.6.3 stores normals compressed, so one read back can differ from the value written by about 1e-4 per component, and a zero normal comes back as (0, 0, -1); positions and UVs come back exactly. `dump_stage.gd` therefore prints normals at 2 decimals and UVs at 4, and a surface over 64 vertices prints array lengths instead of contents. No golden pins `nrm=<none>`, since task 1.11 synthesizes normals for those meshes.)* *(Split three ways at its kickoff: `UsdStageLoader` and the first Kitchen Set load moved to task 1.10, and normal synthesis to task 1.11.)* *(From task 1.4: compaction (ADR-006) drops unreferenced points silently, and the kickoff kept it silent. Kitchen Set has none on any of its 1788 meshes, and since compaction leaves them harmless, a warning would give the user nothing to act on. That is one asset; task 1.9 can revisit it with the rest of warning policy.)* | S |
| 1.10 | `UsdStageLoader.load(path)`, the v0.1 runtime API from section 4, replacing the interim `UsdBridge` harness; first Kitchen Set load, through that API. *(`load()` is a static method on an abstract class, so GDScript calls `UsdStageLoader.load(path)` and cannot instantiate the class. It globalizes the path, so `res://`, `user://` and absolute OS paths all work, and refuses a path that is still relative, because USD's `ArDefaultResolver` would resolve it against the process's working directory. `res://` works only in the editor and in projects run without exporting: USD reads stages from disk, so it cannot read one packed into an exported game's PCK. A failed `res://` open says so, and the fix is in the post-v0.3 backlog. The caller owns the returned tree, and `load()` returns null with an error on failure. `UsdBridge` is removed. The demo's smoke run loads through `res://` and the fixture runs through absolute paths, and `check_godot.ps1` pins the refusal of a relative path and the error for a missing `res://` file.)* *(Split from task 1.7 at its kickoff. `UsdStageLoader` had been added to 1.7 at the 1.6 close, because no task row created it.)* *(From task 1.6: the first load is `Kitchen_set.usd`. `Kitchen_set_instanced.usd` imports with no meshes, because `UsdPrim::GetChildren()` does not visit instance proxies; it belongs to task 3.4. Kitchen Set authors no purpose or visibility, so task 1.6 changes nothing about how it imports.)* *(Kitchen Set baseline, taken before normal synthesis: the load is clean, with 2743 nodes and no warnings or errors. Orientation and scale are correct, with the Z-up, centimeter stage landing Y-up in meters, about 5.9 by 3.2 by 4.5 m with the floor at zero. Winding is correct throughout, checked with a render that colors front and back faces differently. Task 1.3's fan triangulation folds a triangle over on 263 of its 275,656 faces, but the folds show only as slivers in close-ups, so the fan stays for v0.1. The 363 meshes that author `doubleSided = true` cull their back faces until task 2.4. No mesh authors normals, so the lit render shows no shape until task 1.11.)* | M |
| 1.11 | Normal synthesis for meshes that reach conversion with no authored normals, or with authored normals the prim overload rejects (a block, an invalid interpolation token, a wrong element size). A normals array of the wrong length is still dropped with a warning and not replaced. Smooth for `catmullClark` and `loop`, faceted for `none` and `bilinear`, following "A Note About Normals" in the `UsdGeomMesh` class documentation (`pxr/usd/usdGeom/mesh.h`). *(Split from task 1.7 at its kickoff. Task 1.4 omitted absent normals rather than synthesizing them and left 1.7 to decide whether to, if Kitchen Set shaded badly. It has to: none of Kitchen Set's 1788 meshes authors normals or `subdivisionScheme`, so all of them are Catmull-Clark meshes by the schema fallback and reach Godot with no normals.)* *(From task 1.5: synthesize before the dedup walk, as a channel, because faceted normals split vertices, and take the sign from the mesh's `orientation`, which USD defines as the rule for computing the surface normal. The prim overload already resolves orientation, so building the channel there and passing it through the existing normals parameter leaves the array overload unchanged.)* | M |
| 1.8 | GUT goldens over the fixture corpus; add the Z-up stage and multi-mesh hierarchy cases. *(The n-gon, primvar/vertex-split and orientation fixtures are built inline with tasks 1.3–1.5 and covered by doctest, so what remains here is the in-engine layer over them: vertex/index counts and AABBs asserted through a loaded scene.)* *(Open from task 1.5: a mirrored (negative-determinant) transform reverses the apparent winding of every mesh under it. Godot computes a per-instance `mirror` flag from the basis determinant (`servers/rendering/renderer_geometry_instance.cpp`, 4.6-stable), but whether the renderer uses it to flip culling is unverified. Confirm it, and add a mirrored-xform fixture, before assuming the importer has nothing to do for such prims.)* *(From task 1.6: `dump_stage.gd` prints each node's own `visible` flag, because outside the scene tree `is_visible_in_tree()` reports only that. Effective visibility needs an in-tree assertion: a node hidden only through an ancestor, and a `top_level` node under a hidden one, which Godot 4.6.3 also hides. `invisible_subtree.usda` covers the first; the second needs a prim with `!resetXformStack!` under an invisible one.)* | M |
| 1.9 | Error handling: Tf error marks → Godot error macros; malformed files fail gracefully, never crash the editor. *(From the task 1.10 kickoff: also settle one prefix for everything the addon logs, applied through a shared helper rather than a string at each call site, so a user can filter the Output panel for the addon's messages. Today only `register_types.cpp` prefixes its output, as `[USD_BRIDGE]`, which does not match the addon's name. The 10 `ERR_PRINT` and `WARN_PRINT` calls in `src/translate/` and `usd_stage_loader.cpp` have no prefix, and three of them do not mention USD either: "Invalid prim" and "Invalid stage" in `stage_import.cpp`, and the packed-array resize failure in `mesh_import.cpp`. USD's own diagnostics need it most: a failed open prints USD's "Runtime Error: in Open ... Failed to open layer" with nothing to say it came through the addon. The 19 golden needles that pin `WARNING:` and `ERROR:` lines in `check_godot.ps1` change with it.)* | M |

### v0.2 — Materials & Subsets
| # | Task | Size |
|---|---|---|
| 2.1 | Material resolution: `UsdShadeMaterialBindingAPI` bound material → locate `UsdPreviewSurface` shader; read constant inputs | M |
| 2.2 | Texture path: `UsdUVTexture` → Ar-resolved file → `ImageTexture`; sRGB (albedo/emissive) vs linear (normal/roughness/metallic); wrap modes | **L** |
| 2.3 | `GeomSubsets` (materialBind family) → multiple ArrayMesh surfaces incl. remainder subset. *(Expect to restructure `MeshData` here: subsets partition faces, so each surface wants its own vertex buffer and dedup map over one shared read of the topology and primvars. Task 1.4 kept a single flat struct rather than a topology/surface pair on the grounds that its doctest suite makes this refactor cheap once it's actually needed.)* | M |
| 2.4 | `StandardMaterial3D` mapping: opacity/alpha modes (`opacityThreshold` → scissor), `doubleSided` → cull off | M |
| 2.5 | Real-asset validation pass (USD-WG assets, NVIDIA samples); fix fallout | M |
| 2.6 | *Stretch:* `.usdz` read — textures from package via buffer loading | M |

### v0.3 — Editor Integration, Variants, Instancing
| # | Task | Size |
|---|---|---|
| 3.1 | **Spike:** confirm `EditorSceneFormatImporter` is overridable from GDExtension on pinned Godot; else fall back to `EditorImportPlugin`. *(`tefusion/godot-usd` registers one from a GDExtension on Godot 4.4 — not proof for 4.6, but the spike is likelier to succeed than the risk table assumed, and that project is a working reference if it stalls.)* | S |
| 3.2 | Importer registration: `.usd/.usda/.usdc` import as `PackedScene` from FileSystem dock | **L** |
| 3.3 | Import options UI: enumerate variant sets → selection options; payload policy; scale override; purpose toggle. *(From task 1.6: `to_imageable_data` already takes the set of hidden purposes, defaulting to `guide`, so hiding by purpose is a value change. Each purpose then has three states: imported visible, imported hidden, or skipped. Skipping is not implemented, and it has to respect that purpose does not prune: dropping a guide Xform would drop the `default` prims under it. Revisit the `UsdGeomVisibilityAPI` attributes (`guideVisibility`, `proxyVisibility`, `renderVisibility`) alongside it.)* | M |
| 3.4 | Instancing: instanceable prototypes → shared `ArrayMesh`; `PointInstancer` → `MultiMeshInstance3D`. *(Kitchen Set's `Kitchen_set_instanced.usd` is a ready-made acceptance case: 425 instances, and no meshes reach the import until instance proxies are traversed or prototypes are imported.)* | **L** |
| 3.5 | Release engineering: versioned GitHub release, addon zip (extension DLL + the 4-DLL USD closure (§3) + `usd/` resources), install docs, README demo GIFs | M |
| 3.6 | Per-milestone devlog/writeup | S each |

---

## 7. Risks & Mitigations

| Risk | Mitigation |
|---|---|
| USD Windows build friction (even reduced) | Pinned script + flags known-good in CI; build cached; ADR-002 keeps Docker as a documented fallback |
| plugInfo discovery silently broken in shipped addon | Explicit `PlugRegistry` registration + M0 integration test that asserts core plugins are registered |
| CRT / exceptions / RTTI mismatch causing heap corruption or link errors | All flags pinned in CMake presets; documented in `building.md`; never hand-built |
| faceVarying vertex-split bugs (subtle, asset-dependent) | Golden fixtures with exact vertex/index count assertions before touching real assets |
| DLL deployment ("works on my machine") | `.gdextension [dependencies]` declarations; CI installs the addon zip into a clean project and runs the smoke test |
| Scope creep toward Hydra/export | Non-goals section; backlog quarantine |
| `EditorSceneFormatImporter` not extension-friendly | Spike task 3.1 first; `EditorImportPlugin` fallback keeps v0.3 viable. Risk lowered August 2026: a GDExtension already does this on Godot 4.4 (§1) |

---

## 8. Open Questions

- **OQ-1 — RESOLVED (June 2026):** Pin Godot **4.6** (latest stable). godot-cpp at the 4.6 tag, `compatibility_minimum = 4.6`. Rationale: the pin sets the compatibility *floor*, not ceiling; 4.6 is three patch releases settled; the task 3.1 spike wants the newest GDExtension API surface. Lower the floor later only if real users ask. *(The godot-cpp half did not survive setup: there is no 4.6 branch or tag, so the submodule tracks a v10/`master` commit with `api_version = 4.6`. See §3 and ADR-004.)*
- **OQ-2:** `.usdz` in v0.2 stretch or punt to backlog?
- **OQ-3 — RESOLVED (July 2026):** Add **doctest**, from the v0.1 kickoff (ADR-005). Deciding factor: task 1.1's conventions module was shaped as pure math — `(metersPerUnit, upAxis) → Transform3D` — so its tests need no stage, editor, or engine (godot-cpp's math types are engine-independent). GUT + goldens remains the in-engine, end-to-end layer. Vendored as a pinned submodule at `extern/doctest`, per the godot-cpp pattern.