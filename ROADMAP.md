# SeasonGrassCache Roadmap

## Completed
- Clean-room Fallout 4 `.gid` binary format decoded & verified byte-for-byte (`16 × float16` instance struct, `12 × 4096 = 49,152` super-cell anchor).
- `offline_gen.py` v0.2.0: streaming low-RAM multi-worldspace generator with per-vertex `BTXT`/`ATXT`/`VTXT` texture weighting, water-level filtering, and optional seasonal folders (`Winter`, `Spring`, `Summer`, `Autumn`, `Flat`).
  - All 4 seasons generated (`15,954` `.gid` files across `Commonwealth`, `NukaWorld`, `DLC03FarHarbor`, `DiamondCity`).
  - `GrassCache-Breaker` validated `3,837 / 3,871` (`99.1%`) of offline Autumn `.gid` files.
- `grass_cache_generator.py` v0.2.0: drop-in MO2 `IPluginTool` with PyQt6 UI, optional Seasons toggle, live stdout streaming, and manifest worldspace picker.
- `SeasonGrassCache.dll` v0.2.2:
  - Unified `KERNEL32.dll` + optional `GrassCache-Breaker.dll` (`KERNEL32.dll` + `msvcrt.dll _wfopen`) IAT router with zero `overwrite\Grass\` spillover.
  - Async ring `2..4` LRU `.gid` streamer + season-swap invalidation (`Spring -> Autumn` flush/reload in `0.22s`) + `BuildDrawSnapshot()` batch builder.

## Upcoming Milestones
1. **Static object exclusion ("No Grass In Objects"):** read placed `REFR`/`STAT`/`SCOL` bounds during offline generation so grass never pokes through roads, foundations, or modded buildings.
2. **Dynamic Grass parity / workshop compatibility:** either incorporate **dynamic grass clearing/regrowth around player-built workshop objects** directly into `SeasonGrassCache` (filtering/culling cached `.gid` instances inside placed workshop bounding boxes at runtime), or ensure clean compatibility with `Dynamic Grass` (`DynamicGrassRD.dll`) by avoiding conflicting engine hooks.
3. **Standalone clean-room D3D11 distant grass LOD pass:** render `BuildDrawSnapshot()` batches directly using public `CommonLibF4RD` `RendererData`/`NiCamera` + depth buffer + smoothstep fade curve, removing any dependency on `GrassCache-Breaker`.
4. **Release packaging:** MIT repo cleanup, README, Nexus description, and MO2 plugin packaging.
