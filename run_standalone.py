#!/usr/bin/env python3
"""
Grass Cache Busters — Standalone CLI launcher (no Mod Organizer 2 required).

For Vortex, Wrye Bash, or manual Fallout 4 installs.
Calls offline_gen.py directly against your Fallout 4 Data directory and plugins.txt.

Example:
    python run_standalone.py --data-dir "C:\\Games\\Fallout 4\\Data" --out-root "C:\\Games\\Fallout 4\\Data\\Grass" --seasons Autumn
    python run_standalone.py --data-dir "C:\\Games\\Fallout 4\\Data" --out-root "C:\\Games\\Fallout 4\\Data\\Grass" --flat --density-mult 1.15
"""

from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
OFFLINE_GEN = HERE / "offline_gen.py"


def default_plugins_txt() -> Path | None:
    cand = Path.home() / "AppData" / "Local" / "Fallout4" / "plugins.txt"
    return cand if cand.is_file() else None


def main() -> int:
    ap = argparse.ArgumentParser(description="Grass Cache Busters — Standalone Fallout 4 Offline Generator")
    ap.add_argument("--data-dir", required=True, help="Path to Fallout 4 Data directory")
    ap.add_argument("--out-root", default="", help="Output Grass folder (defaults to <data-dir>\\Grass)")
    ap.add_argument("--plugins-txt", default="", help="Path to plugins.txt (auto-detected if omitted)")
    ap.add_argument("--worldspaces", default="Commonwealth,NukaWorld,DLC03FarHarbor,DiamondCity")
    ap.add_argument("--seasons", default="Winter,Spring,Summer,Autumn", help="Comma-separated seasons to generate")
    ap.add_argument("--flat", action="store_true", help="Generate flat Data\\Grass\\ layout (no season subfolders)")
    ap.add_argument("--min-grass-size", type=int, default=20)
    ap.add_argument("--density-mult", type=float, default=1.0)
    ap.add_argument("--skip-existing", action="store_true")
    args = ap.parse_args()

    if not OFFLINE_GEN.is_file():
        print(f"[ERROR] Missing offline_gen.py next to run_standalone.py: {OFFLINE_GEN}", file=sys.stderr)
        return 1

    data_dir = Path(args.data_dir)
    out_root = Path(args.out_root) if args.out_root else (data_dir / "Grass")
    plugins_txt = Path(args.plugins_txt) if args.plugins_txt else default_plugins_txt()
    targets = ["Flat"] if args.flat else [s.strip() for s in args.seasons.split(",") if s.strip()]

    for season in targets:
        cmd = [
            sys.executable,
            "-u",
            str(OFFLINE_GEN),
            "--data-dir", str(data_dir),
            "--out-root", str(out_root),
            "--worldspaces", args.worldspaces,
            "--season", season,
            "--min-grass-size", str(args.min_grass_size),
            "--density-mult", f"{args.density_mult:.2f}",
        ]
        if plugins_txt is not None:
            cmd.extend(["--plugins-txt", str(plugins_txt)])
        if args.skip_existing:
            cmd.append("--skip-existing")
        print(f"\n=== Grass Cache Busters: {season} ===", flush=True)
        rc = subprocess.call(cmd)
        if rc != 0:
            print(f"[ERROR] {season} failed with exit code {rc}", file=sys.stderr)
            return rc

    print(f"\n[DONE] All requested caches generated under {out_root}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
