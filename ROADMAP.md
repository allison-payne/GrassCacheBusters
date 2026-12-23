# Grass Cache Busters Roadmap

## Completed — `v1.0.0` (Published on GitHub & Nexus)
- **Format & Offline Generator (`offline_gen.py`):**
  - Clean-room Fallout 4 `.gid` writer verified byte-for-byte against engine files (`GRAS.wave_period`, `GRAS.flags` bits 0/1/2, per-vertex `BTXT`/`ATXT`/`VTXT` alpha weighting, `XCLW`/`WRLD.DNAM` water filtering, float16-quantized `+30.0` AABBs, world-space super-cell `center.xy`).
  - Streaming low-RAM (`~1 MB` index) multi-worldspace generation with `--density-mult` slider support.
  - Full 4-season overnight benchmark (`1.25×` lush): **`16,835` files / `1.66 GB` in `1 hr 51 min`** (`Winter 25.5m`, `Spring 27.0m`, `Summer 31.5m`, `Autumn 26.0m`) vs **`5 hr 42 min`** for `2,086` files (~50% of Autumn) in-game.
- **MO2 Plugin + Standalone CLI (`grass_cache_generator.py` + `run_standalone.py`):**
  - De-hardcoded paths, optional Seasons toggle, worldspace manifest picker, live Density slider (`0.50×`–`2.00×`), streaming log output.
  - Standalone CLI (`--data-dir`, `--plugins-txt`, `--flat`) for Vortex, Wrye Bash, and manual installs.
- **Optional F4SE Season Router (`SeasonGrassCache.dll` v0.2.5):**
  - Routes `Data\Grass\Winter|Spring|Summer|Autumn\` dynamically (`Seasons.esm` default, configurable for any plugin/global); falls back cleanly to flat `Data\Grass\`.
  - Lock-free `150ms` throttled global polling + `kPreLoadGame` refresh (fixes initial `5×5` grid load race).
  - Never touches grass INI settings when not generating; compatible with *Grass Cache and Grass UGrid Breaker* Strict Mode (`active=54/55` verified live).
  - Async ring `2..4` LRU `.gid` streamer + `BuildDrawSnapshot()` batch builder.
- **xEdit Scanner (`xedit/WorldspacesWithGrass_FO4.pas`):** conflict-resolved worldspace manifest exporter.
- **Automation:** GitHub Actions CI (`ci.yml`), automated `windows-latest` MSVC build + 3-module zip release + `SHA256SUMS.txt` (`release.yml`), and GitHub Pages (`pages.yml` + `docs/index.html`).

---

## `v2.0.0` Scope & Milestones

### 1. Standalone Distant Grass LOD Renderer (`SeasonGrassCache` — zero dependency on `GrassCache-Breaker`)
- **Goal:** Replace the optional `GrassCache-Breaker` Strict Mode handoff with our own clean-room D3D11 instanced renderer driven by `DistantGrass::RingManager`'s `BuildDrawSnapshot()` output.
- **Key pieces:**
  - Read `CommonLibF4RD` `RendererData` / `NiCamera` view-proj matrix and scene depth buffer.
  - Upload per-NIF static vertex/index geometry + per-cell instanced world matrices (reusing the packed `16 × float16` `.gid` buffers).
  - Smoothstep distance fade curve (`FadeStart` → `MaxDistance`) matching the near-grid grass fade so transitions read seamless instead of popping.
  - Frustum culling per quad AABB (world-space `center`/`halfExtents`, already exact in `v1.0.0`).
  - Performance guardrails: configurable instance budget, max draw distance, and live hot-reload INI settings.

### 2. Dynamic Grass & Workshop Exclusion (runtime parity)
- **Goal:** Prevent grass from poking through player-built settlement/workshop structures without conflicting with closed-source `DynamicGrassRD.dll`.
- **Key pieces:**
  - Collect placed workshop/settlement `TESObjectREFR` bounding boxes (OBB/AABB) on cell load and on workshop build/scrap/move events.
  - Filter/cull cached `.gid` instances inside active exclusion boxes (both for our standalone outer-ring renderer and optional near-cell exclusion).
  - Optional toggleable regrowth/clearance margin (`fWorkshopClearMargin` in `SeasonGrassCache.ini`) so players control how tight grass hugs foundations.
  - Keep compatibility clean: never install conflicting hooks if a separate dynamic grass plugin is detected.

### 3. Static Object Exclusion ("No Grass In Objects" — offline generator)
- **Goal:** Stop grass from poking through roads, buildings, foundations, and modded exteriors during `.gid` generation itself.
- **Key pieces:**
  - Index placed `REFR` records referencing `STAT` / `SCOL` / `MSTT` objects with their `OBND` bounding boxes, position, rotation, and scale during `offline_gen.py`.
  - Optional category/editor-ID exclusion rules (skip tiny clutter/foliage, exclude roads/concrete/foundations/bridges).
  - Spatial grid lookup per cell quadrant so memory stays tiny and generation stays fast.

### 4. Generator & Seasonal QoL
- **Per-season grass rules** (`season_rules.json` / UI preset): let users exclude specific `GRAS` meshes per season (e.g., hide `DriedGrass*` during lush `Summer` runs, or restrict `Winter` to frost/dead grass).
- **Persistent benchmark logging:** append one summary row per completed season (`season, densityMult, written, sizeMB, seconds`) to `GrassCacheBusters-Benchmark.log`.
- **Auto-manifest fallback:** let `offline_gen.py` scan and list grass-bearing worldspaces directly when a user hasn't run the xEdit script yet.
- **Clean-room `h[13]` verification:** confirm the exact engine meaning of the 14th instance `float16` (shared terrain/vertex value observed in engine `.gid`s) and populate accurately if it affects shading.

### 5. Release Engineering (`v2.0.0`)
- Consistent SemVer commits and tags (`v2.0.0-alpha.1`, `v2.0.0-beta.1`, `v2.0.0`).
- Expand `ci.yml` to compile-check `SeasonGrassCache.dll` on PRs/pushes in addition to release tags.
- Ship updated 3-module GitHub Release + Pages docs + Nexus update changelog.
