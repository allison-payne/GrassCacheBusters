# Grass Cache Busters

> *"Who you gonna call when your grass cache takes 6 hours, opens your Pip-Boy, and CTDs in Diamond City?"*

Clean-room offline `.gid` grass cache generator and optional 4-season F4SE runtime router for **Fallout 4** (`1.10.163` / `1.10.984` / `1.11.240` / VR).

## Why Offline?

| Method | Measured Coverage & Time | Game Launch? | Crash / Pip-Boy Risk | RAM |
|---|---:|---|---|---:|
| In-game generation (`bGenerateGrassDataFiles=1`) | **5 hr 42 min** for `2,086` files (~50% of Autumn) | Yes | High | 10–20+ GB |
| **Grass Cache Busters** (1 season, `1.0×`–`1.25×`) | **~11–26 min** for `4,100+` files | **No** | **Zero** | **~1 MB** |
| **Grass Cache Busters** (all 4 seasons, `1.25×` lush) | **1 hr 51 min** for `16,835` files / `1.66 GB` | **No** | **Zero** | **~1 MB** |

## Three Independent Modules

Download only what you need from [GitHub Releases](../../releases):

1. **`SeasonGrassCache-F4SE-<tag>.zip`** — Optional F4SE plugin (`SeasonGrassCache.dll` + `SeasonGrassCache.ini`) for dynamic `Data\Grass\Winter|Spring|Summer|Autumn\` routing and clean-room outer-ring streaming. Falls back cleanly to flat `Data\Grass\` when not using a seasons mod.
2. **`GrassCacheBusters-Generator-<tag>.zip`** — Offline streaming `.gid` generator with:
   - **MO2 Plugin** (`plugins/grass_cache_generator.py` + `plugins/offline_gen.py`): drop into `<MO2>\plugins\`, open **Tools → Grass Cache Busters**. Includes optional Seasons checkboxes, worldspace manifest picker, and a live **Density** slider (`0.50×`–`2.00×`).
   - **Standalone CLI** (`standalone/run_standalone.py` + `standalone/offline_gen.py`): for Vortex, Wrye Bash, or manual installs.
3. **`GrassCacheBusters-xEditScanner-<tag>.zip`** — `Edit Scripts/WorldspacesWithGrass_FO4.pas` for generating a conflict-resolved `GrassWorldspaces-Manifest.json` from custom worldspace mods.

## Standalone Quick Start

```powershell
# Seasonal cache (e.g. Autumn only)
python run_standalone.py --data-dir "C:\Games\Fallout 4\Data" --out-root "C:\Games\Fallout 4\Data\Grass" --seasons Autumn

# Flat (no seasons mod) with higher density
python run_standalone.py --data-dir "C:\Games\Fallout 4\Data" --out-root "C:\Games\Fallout 4\Data\Grass" --flat --density-mult 1.25
```

## Building `SeasonGrassCache.dll`

```powershell
$env:COMMONLIBF4RD_DIR = "path/to/commonlibf4rd-xmake"
xmake f -m release -a x64 -y
xmake build -y
```

On GitHub Actions, pushing a `v*` tag automatically checks out `AbbieDoobie/commonlibf4rd-xmake`, builds `SeasonGrassCache.dll` from source, packages all 3 zip modules with `SHA256SUMS.txt`, and publishes a GitHub Release.

## License

MIT — see [LICENSE](LICENSE).
