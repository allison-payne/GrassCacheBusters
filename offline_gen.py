#!/usr/bin/env python3
"""
SeasonGrassCache — Clean-room offline Fallout 4 .gid grass cache generator (v0.2.0).

Reads ESM/ESP/ESL records directly from disk (no Fallout4.exe launch, no GPU, no saves,
version-independent across 1.10.163 / 1.10.984 / 1.11.240 / VR):
  - GRAS: mesh path (MODL) + placement parameters (DATA)
  - LTEX: grass lists (GNAM)
  - WRLD -> CELL -> LAND: VHGT heightmap, VNML normals, BTXT/ATXT/VTXT vertex texture weights,
    and XCLW / WRLD default water height filtering
Writes byte-accurate Fallout 4 .gid files using the clean-room 32-byte float16 instance format.

Supports:
  - Single-pass multi-worldspace batch generation (thousands of cells in seconds!)
  - Per-vertex BTXT/ATXT/VTXT alpha-blend texture weighting
  - Real water-level / unitsFromWater filtering
  - Optional seasonal routing (Winter/Spring/Summer/Autumn or Flat)
  - Live JSON progress file for the MO2 plugin UI
"""

from __future__ import annotations

import argparse
import datetime
import fnmatch
import hashlib
import json
import math
import random
import struct
import time
import zlib
from dataclasses import dataclass, field
from pathlib import Path
from typing import Iterator

MODS_ROOT = Path(r"E:\MO2 Fallout 4\mods")
DATA_ROOT = Path(r"E:\SteamLibrary\steamapps\common\Fallout 4\Data")
DEFAULT_PROFILE = Path(r"E:\MO2 Fallout 4\profiles\Default")
DEFAULT_OUT_ROOT = Path(r"E:\MO2 Fallout 4\mods\Cache - Grass\Grass")
DEFAULT_PROGRESS = Path.home() / "Documents" / "My Games" / "Fallout4" / "F4SE" / "SeasonGrassCache-Progress.json"

OFFICIAL_MASTERS = [
    "Fallout4.esm",
    "DLCRobot.esm",
    "DLCworkshop01.esm",
    "DLCCoast.esm",
    "DLCworkshop02.esm",
    "DLCworkshop03.esm",
    "DLCNukaWorld.esm",
]

CELL_SIZE = 4096.0
GRID_VERTS = 33
QUAD_VERTS = 17  # 0..16

# Seasons Change GrassMaxTypes* defaults (0=Winter, 1=Spring, 2=Summer, 3=Autumn)
SEASON_MAX_GRASS = {
    "winter": 2,
    "spring": 4,
    "summer": 15,
    "autumn": 3,
    "flat": 4,
}


@dataclass
class GrassRecord:
    form_id: int
    edid: str = ""
    model_path: str = ""
    density: int = 35
    min_slope: int = 0
    max_slope: int = 90
    units_from_water: int = 0
    units_from_water_type: int = 0
    pos_range: float = 0.0
    height_range: float = 0.2
    color_range: float = 0.5
    wave_period: float = 10.0
    flags: int = 0


@dataclass
class LandTextureRecord:
    form_id: int
    edid: str = ""
    grass_ids: list[int] = field(default_factory=list)


@dataclass
class LandData:
    cell_x: int
    cell_y: int
    water_height: float = -1e9
    heights: list[list[float]] | None = None
    normals: list[list[tuple[float, float, float]]] | None = None
    base_tex: dict[int, int] = field(default_factory=dict)
    alpha_layers: dict[int, list[tuple[int, dict[int, float]]]] = field(default_factory=dict)


def iter_subrecords(data: bytes, compressed: bool) -> Iterator[tuple[bytes, bytes]]:
    if compressed:
        if len(data) < 4:
            return
        try:
            data = zlib.decompress(data[4:])
        except zlib.error:
            return
    pos = 0
    n = len(data)
    ext_len: int | None = None
    while pos + 6 <= n:
        sig = data[pos : pos + 4]
        sz = struct.unpack_from("<H", data, pos + 4)[0]
        pos += 6
        if sig == b"XXXX":
            ext_len = struct.unpack_from("<I", data, pos)[0]
            pos += sz
            continue
        if ext_len is not None:
            sz = ext_len
            ext_len = None
        yield sig, data[pos : pos + sz]
        pos += sz


def parse_tes4_info(path: Path) -> tuple[list[str], bool]:
    with path.open("rb") as fh:
        hdr = fh.read(24)
        if len(hdr) < 24 or hdr[:4] != b"TES4":
            return [], False
        size = struct.unpack_from("<I", hdr, 4)[0]
        flags = struct.unpack_from("<I", hdr, 8)[0]
        is_esl = bool(flags & 0x00000200) or path.suffix.lower() == ".esl"
        data = fh.read(size)
        masters: list[str] = []
        for sig, payload in iter_subrecords(data, False):
            if sig == b"MAST":
                masters.append(payload.rstrip(b"\x00").decode("utf-8", errors="ignore").lower())
        return masters, is_esl


class LoadOrder:
    def __init__(
        self,
        profile_dir: Path | None,
        mods_root: Path | None = None,
        data_root: Path | None = None,
        plugins_txt: Path | None = None,
    ) -> None:
        self.profile_dir = profile_dir
        self.mods_root = mods_root
        if self.mods_root is None and profile_dir is not None:
            candidate = profile_dir.parent.parent / "mods"
            if candidate.is_dir():
                self.mods_root = candidate
        if self.mods_root is None:
            self.mods_root = MODS_ROOT
        self.data_root = data_root or DATA_ROOT
        self.plugins_txt = plugins_txt
        self.plugins: list[tuple[str, Path, bool, int]] = []
        self.plugin_slot: dict[str, int] = {}
        self.plugin_masters: dict[str, list[str]] = {}
        self._load()

    def _load(self) -> None:
        plugin_to_path: dict[str, Path] = {}
        if self.profile_dir is not None and (self.profile_dir / "modlist.txt").is_file() and self.mods_root.is_dir():
            enabled_mods = [
                l[1:]
                for l in (self.profile_dir / "modlist.txt").read_text(encoding="utf-8", errors="ignore").splitlines()
                if l.startswith("+") and not l.endswith("_separator")
            ]
            for m in enabled_mods:
                mdir = self.mods_root / m
                if mdir.is_dir():
                    for f in mdir.iterdir():
                        if f.is_file() and f.suffix.lower() in (".esm", ".esp", ".esl"):
                            plugin_to_path.setdefault(f.name.lower(), f)

        plugins_file = self.plugins_txt
        if plugins_file is None and self.profile_dir is not None:
            cand = self.profile_dir / "plugins.txt"
            if cand.is_file():
                plugins_file = cand
        if plugins_file is None:
            local_app = Path.home() / "AppData" / "Local" / "Fallout4" / "plugins.txt"
            if local_app.is_file():
                plugins_file = local_app

        ordered: list[str] = list(OFFICIAL_MASTERS)
        seen = {x.lower() for x in ordered}
        if plugins_file is not None and plugins_file.is_file():
            for l in plugins_file.read_text(encoding="utf-8", errors="ignore").splitlines():
                s = l.strip()
                if s.startswith("*"):
                    pn = s[1:]
                    if pn.lower() not in seen:
                        ordered.append(pn)
                        seen.add(pn.lower())

        full_idx = 0
        light_idx = 0
        for pname in ordered:
            p = plugin_to_path.get(pname.lower()) or (self.data_root / pname if (self.data_root / pname).is_file() else None)
            if not p:
                continue
            masters, is_esl = parse_tes4_info(p)
            self.plugin_masters[pname.lower()] = masters
            if is_esl:
                slot = 0xFE000000 | (light_idx << 12)
                light_idx += 1
            else:
                slot = full_idx << 24
                full_idx += 1
            self.plugin_slot[pname.lower()] = slot
            self.plugins.append((pname, p, is_esl, slot))
        if "fallout4.esm" not in self.plugin_slot:
            print(
                f"[WARN] Fallout4.esm not found in data_root='{self.data_root}'! "
                "Pass --data-dir pointing to your Fallout 4\\Data folder.",
                flush=True,
            )

    def resolve_formid(self, plugin_lower: str, raw_fid: int) -> int:
        if raw_fid == 0:
            return 0
        masters = self.plugin_masters.get(plugin_lower, [])
        mod_idx = (raw_fid >> 24) & 0xFF
        if mod_idx < len(masters):
            target = masters[mod_idx]
            slot = self.plugin_slot.get(target)
            if slot is None:
                return raw_fid
        else:
            slot = self.plugin_slot.get(plugin_lower, 0)
        if slot >= 0xFE000000:
            return slot | (raw_fid & 0x00000FFF)
        return slot | (raw_fid & 0x00FFFFFF)


def load_gras_and_ltex(lo: LoadOrder) -> tuple[dict[int, GrassRecord], dict[int, LandTextureRecord]]:
    gras_map: dict[int, GrassRecord] = {}
    ltex_map: dict[int, LandTextureRecord] = {}

    for pname, path, _is_esl, _slot in lo.plugins:
        pk = pname.lower()
        with path.open("rb") as fh:
            hdr = fh.read(24)
            if len(hdr) < 24 or hdr[:4] != b"TES4":
                continue
            fh.seek(struct.unpack_from("<I", hdr, 4)[0], 1)
            fsize = path.stat().st_size
            while fh.tell() < fsize:
                gh = fh.read(24)
                if len(gh) < 24 or gh[:4] != b"GRUP":
                    break
                gsize = struct.unpack_from("<I", gh, 4)[0]
                glabel = gh[8:12]
                g_end = fh.tell() + gsize - 24
                if glabel not in (b"GRAS", b"LTEX"):
                    fh.seek(g_end)
                    continue
                while fh.tell() < g_end:
                    rh = fh.read(24)
                    if len(rh) < 24:
                        break
                    rtype = rh[:4]
                    rsize = struct.unpack_from("<I", rh, 4)[0]
                    rflags = struct.unpack_from("<I", rh, 8)[0]
                    rfid = lo.resolve_formid(pk, struct.unpack_from("<I", rh, 12)[0])
                    rdata = fh.read(rsize)
                    compressed = bool(rflags & 0x00040000)

                    if rtype == b"GRAS":
                        rec = GrassRecord(form_id=rfid)
                        for sig, payload in iter_subrecords(rdata, compressed):
                            if sig == b"EDID":
                                rec.edid = payload.rstrip(b"\x00").decode("utf-8", errors="ignore")
                            elif sig == b"MODL":
                                rec.model_path = payload.rstrip(b"\x00").decode("utf-8", errors="ignore")
                            elif sig == b"DATA" and len(payload) >= 32:
                                rec.density = payload[0]
                                rec.min_slope = payload[1]
                                rec.max_slope = payload[2]
                                rec.units_from_water = struct.unpack_from("<H", payload, 4)[0]
                                rec.units_from_water_type = struct.unpack_from("<I", payload, 8)[0]
                                rec.pos_range, rec.height_range, rec.color_range, rec.wave_period = struct.unpack_from("<4f", payload, 12)
                                rec.flags = payload[28]
                        gras_map[rfid] = rec
                    elif rtype == b"LTEX":
                        rec = LandTextureRecord(form_id=rfid)
                        for sig, payload in iter_subrecords(rdata, compressed):
                            if sig == b"EDID":
                                rec.edid = payload.rstrip(b"\x00").decode("utf-8", errors="ignore")
                            elif sig == b"GNAM" and len(payload) == 4:
                                gf = lo.resolve_formid(pk, struct.unpack_from("<I", payload, 0)[0])
                                if gf:
                                    rec.grass_ids.append(gf)
                        ltex_map[rfid] = rec
    return gras_map, ltex_map


# Substrings in STAT/SCOL/MSTT EditorIDs that should NOT exclude grass (foliage, FX, markers, water, terrain shells)
OBJECT_EXCLUDE_SKIP_SUBSTRINGS = (
    "tree", "bush", "shrub", "vine", "fern", "ivy", "grass", "weed", "hedge",
    "flower", "plant", "leaf", "leaves", "branch", "log", "stump", "root",
    "water", "puddle", "decal", "fx", "light", "fog", "mist", "smoke", "dust",
    "marker", "trigger", "border", "lod", "landscape", "terrain", "dirt",
    "mud", "gravel", "cliff", "boulder", "rock", "rubblepile", "trash", "leafpile",
    "sky", "cloud", "horizon", "backdrop",
)


@dataclass
class StaticBound:
    """Local-space OBND bounding box for STAT/SCOL/MSTT records."""
    min_x: float
    min_y: float
    min_z: float
    max_x: float
    max_y: float
    max_z: float


@dataclass
class ExclusionBox:
    """World-space oriented 2D footprint + Z span for fast grass culling."""
    cx: float
    cy: float
    min_z: float
    max_z: float
    hx: float
    hy: float
    cos_rz: float
    sin_rz: float


def load_static_bounds(lo: LoadOrder) -> dict[int, StaticBound]:
    """Scan STAT, SCOL, and MSTT records for eligible OBND exclusion boxes."""
    bounds: dict[int, StaticBound] = {}
    for pname, path, _is_esl, _slot in lo.plugins:
        pk = pname.lower()
        with path.open("rb") as fh:
            hdr = fh.read(24)
            if len(hdr) < 24 or hdr[:4] != b"TES4":
                continue
            fh.seek(struct.unpack_from("<I", hdr, 4)[0], 1)
            fsize = path.stat().st_size
            while fh.tell() < fsize:
                gh = fh.read(24)
                if len(gh) < 24 or gh[:4] != b"GRUP":
                    break
                gsize = struct.unpack_from("<I", gh, 4)[0]
                glabel = gh[8:12]
                g_end = fh.tell() + gsize - 24
                if glabel not in (b"STAT", b"SCOL", b"MSTT"):
                    fh.seek(g_end)
                    continue
                while fh.tell() < g_end:
                    rh = fh.read(24)
                    if len(rh) < 24:
                        break
                    rtype = rh[:4]
                    rsize = struct.unpack_from("<I", rh, 4)[0]
                    rflags = struct.unpack_from("<I", rh, 8)[0]
                    rfid = lo.resolve_formid(pk, struct.unpack_from("<I", rh, 12)[0])
                    rdata = fh.read(rsize)
                    if rtype not in (b"STAT", b"SCOL", b"MSTT"):
                        continue
                    edid = ""
                    obnd: tuple[int, int, int, int, int, int] | None = None
                    for sig, payload in iter_subrecords(rdata, bool(rflags & 0x00040000)):
                        if sig == b"EDID":
                            edid = payload.rstrip(b"\x00").decode("utf-8", errors="ignore").lower()
                        elif sig == b"OBND" and len(payload) >= 12:
                            obnd = struct.unpack_from("<6h", payload, 0)
                    if obnd is None:
                        continue
                    if edid and any(tok in edid for tok in OBJECT_EXCLUDE_SKIP_SUBSTRINGS):
                        bounds.pop(rfid, None)
                        continue
                    min_x, min_y, min_z, max_x, max_y, max_z = obnd
                    sx = max_x - min_x
                    sy = max_y - min_y
                    sz = max_z - min_z
                    # Skip tiny clutter (<56u footprint), paper-thin planes, and massive backdrop shells
                    if max(sx, sy) < 56 or min(sx, sy) > 8192 or sz < 4:
                        bounds.pop(rfid, None)
                        continue
                    bounds[rfid] = StaticBound(
                        float(min_x), float(min_y), float(min_z),
                        float(max_x), float(max_y), float(max_z),
                    )
    return bounds


def collect_static_exclusions(
    lo: LoadOrder,
    target_worlds: list[str],
    static_bounds: dict[int, StaticBound],
    margin: float = 8.0,
) -> dict[str, dict[tuple[int, int], list[ExclusionBox]]]:
    """Collect winning placed REFR footprints bucketed by overlapped cell (x, y)."""
    targets_map = {w.lower(): w for w in target_worlds}
    out: dict[str, dict[tuple[int, int], list[ExclusionBox]]] = {w: {} for w in target_worlds}
    winning_refs: dict[str, dict[int, tuple[int, ExclusionBox]]] = {w: {} for w in target_worlds}

    def walk_refs(fh, end_pos: int, pk: str, wname: str, w_refs: dict[int, tuple[int, ExclusionBox]]):
        while fh.tell() < end_pos:
            hdr = fh.read(24)
            if len(hdr) < 24:
                break
            rt = hdr[:4]
            sz = struct.unpack_from("<I", hdr, 4)[0]
            if rt == b"GRUP":
                gtype = struct.unpack_from("<I", hdr, 12)[0]
                g_end = fh.tell() + sz - 24
                if gtype in (4, 5, 6, 8, 9, 10):
                    walk_refs(fh, g_end, pk, wname, w_refs)
                else:
                    fh.seek(g_end)
            elif rt == b"REFR":
                rflags = struct.unpack_from("<I", hdr, 8)[0]
                rfid = lo.resolve_formid(pk, struct.unpack_from("<I", hdr, 12)[0])
                # Skip deleted (0x20) or initially disabled (0x800) refs
                if rflags & 0x00000820:
                    w_refs.pop(rfid, None)
                    fh.seek(sz, 1)
                    continue
                rdata = fh.read(sz)
                base_fid = 0
                pos_rot: tuple[float, ...] | None = None
                scale = 1.0
                for sig, payload in iter_subrecords(rdata, bool(rflags & 0x00040000)):
                    if sig == b"NAME" and len(payload) == 4:
                        base_fid = lo.resolve_formid(pk, struct.unpack_from("<I", payload, 0)[0])
                    elif sig == b"DATA" and len(payload) >= 24:
                        pos_rot = struct.unpack_from("<6f", payload, 0)
                    elif sig == b"XSCL" and len(payload) >= 4:
                        s_val = struct.unpack_from("<f", payload, 0)[0]
                        if math.isfinite(s_val) and 0.05 <= s_val <= 20.0:
                            scale = s_val
                sb = static_bounds.get(base_fid)
                if sb is None or pos_rot is None:
                    w_refs.pop(rfid, None)
                    continue
                px, py, pz, _rx, _ry, rz = pos_rot
                lx0 = (sb.min_x + sb.max_x) * 0.5 * scale
                ly0 = (sb.min_y + sb.max_y) * 0.5 * scale
                hx = (sb.max_x - sb.min_x) * 0.5 * scale + margin
                hy = (sb.max_y - sb.min_y) * 0.5 * scale + margin
                cos_r = math.cos(-rz)
                sin_r = math.sin(-rz)
                # Rotate local center offset by +rz into world space
                cos_p = math.cos(rz)
                sin_p = math.sin(rz)
                cx = px + lx0 * cos_p - ly0 * sin_p
                cy = py + lx0 * sin_p + ly0 * cos_p
                box = ExclusionBox(
                    cx=cx, cy=cy,
                    min_z=pz + sb.min_z * scale,
                    max_z=pz + sb.max_z * scale,
                    hx=hx, hy=hy,
                    cos_rz=cos_r, sin_rz=sin_r,
                )
                w_refs[rfid] = (base_fid, box)
            else:
                fh.seek(sz, 1)

    for pname, path, _is_esl, _slot in lo.plugins:
        pk = pname.lower()
        with path.open("rb") as fh:
            hdr = fh.read(24)
            if len(hdr) < 24 or hdr[:4] != b"TES4":
                continue
            fh.seek(struct.unpack_from("<I", hdr, 4)[0], 1)
            fsize = path.stat().st_size
            while fh.tell() < fsize:
                gh = fh.read(24)
                if len(gh) < 24 or gh[:4] != b"GRUP":
                    break
                gsize = struct.unpack_from("<I", gh, 4)[0]
                glabel = gh[8:12]
                g_end = fh.tell() + gsize - 24
                if glabel != b"WRLD":
                    fh.seek(g_end)
                    continue
                cur_wname: str | None = None
                while fh.tell() < g_end:
                    rh = fh.read(24)
                    if len(rh) < 24:
                        break
                    rtype = rh[:4]
                    rsize = struct.unpack_from("<I", rh, 4)[0]
                    if rtype == b"WRLD":
                        rflags = struct.unpack_from("<I", rh, 8)[0]
                        rdata = fh.read(rsize)
                        edid = ""
                        for sig, payload in iter_subrecords(rdata, bool(rflags & 0x00040000)):
                            if sig == b"EDID":
                                edid = payload.rstrip(b"\x00").decode("utf-8", errors="ignore").lower()
                        cur_wname = targets_map.get(edid)
                    elif rtype == b"GRUP":
                        cg_end = fh.tell() + rsize - 24
                        if cur_wname:
                            walk_refs(fh, cg_end, pk, cur_wname, winning_refs[cur_wname])
                        else:
                            fh.seek(cg_end)
                    else:
                        fh.seek(rsize, 1)

    # Bucket winning boxes into every overlapped cell
    for wname, w_refs in winning_refs.items():
        buckets = out[wname]
        for _base_fid, b in w_refs.values():
            ex = abs(b.hx * b.cos_rz) + abs(b.hy * b.sin_rz)
            ey = abs(b.hx * b.sin_rz) + abs(b.hy * b.cos_rz)
            min_cx = int(math.floor((b.cx - ex) / CELL_SIZE))
            max_cx = int(math.floor((b.cx + ex) / CELL_SIZE))
            min_cy = int(math.floor((b.cy - ey) / CELL_SIZE))
            max_cy = int(math.floor((b.cy + ey) / CELL_SIZE))
            for bx in range(min_cx, max_cx + 1):
                for by in range(min_cy, max_cy + 1):
                    buckets.setdefault((bx, by), []).append(b)
    return out


def point_in_exclusions(wx: float, wy: float, pz: float, boxes: list[ExclusionBox] | None, z_pad: float = 24.0) -> bool:
    if not boxes:
        return False
    for b in boxes:
        if pz < b.min_z - z_pad or pz > b.max_z + z_pad:
            continue
        dx = wx - b.cx
        dy = wy - b.cy
        lx = dx * b.cos_rz - dy * b.sin_rz
        if abs(lx) > b.hx:
            continue
        ly = dx * b.sin_rz + dy * b.cos_rz
        if abs(ly) <= b.hy:
            return True
    return False


def decode_land_record(data: bytes, compressed: bool, pk: str, lo: LoadOrder, cx: int, cy: int, water_h: float) -> LandData:
    land = LandData(cell_x=cx, cell_y=cy, water_height=water_h)
    cur_alpha_quad: int | None = None

    for sig, payload in iter_subrecords(data, compressed):
        if sig == b"VHGT" and len(payload) >= 4 + 33 * 33:
            offset = struct.unpack_from("<f", payload, 0)[0] * 8.0
            grid = [[0.0] * GRID_VERTS for _ in range(GRID_VERTS)]
            row_base = offset
            idx = 4
            for y in range(GRID_VERTS):
                d = struct.unpack_from("<b", payload, idx)[0] * 8.0
                idx += 1
                row_base += d
                col_h = row_base
                grid[y][0] = col_h
                for x in range(1, GRID_VERTS):
                    dx = struct.unpack_from("<b", payload, idx)[0] * 8.0
                    idx += 1
                    col_h += dx
                    grid[y][x] = col_h
            land.heights = grid
        elif sig == b"VNML" and len(payload) >= 33 * 33 * 3:
            norms = [[(0.0, 0.0, 1.0)] * GRID_VERTS for _ in range(GRID_VERTS)]
            idx = 0
            for y in range(GRID_VERTS):
                for x in range(GRID_VERTS):
                    nx, ny, nz = struct.unpack_from("<3b", payload, idx)
                    idx += 3
                    ln = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
                    norms[y][x] = (nx / ln, ny / ln, nz / ln)
            land.normals = norms
        elif sig == b"BTXT" and len(payload) >= 8:
            ltex_fid = lo.resolve_formid(pk, struct.unpack_from("<I", payload, 0)[0])
            quad = payload[4]
            land.base_tex[quad] = ltex_fid
        elif sig == b"ATXT" and len(payload) >= 8:
            cur_alpha_ltex = lo.resolve_formid(pk, struct.unpack_from("<I", payload, 0)[0])
            cur_alpha_quad = payload[4]
            land.alpha_layers.setdefault(cur_alpha_quad, []).append((cur_alpha_ltex, {}))
        elif sig == b"VTXT" and cur_alpha_quad is not None and land.alpha_layers.get(cur_alpha_quad):
            weights = land.alpha_layers[cur_alpha_quad][-1][1]
            for off in range(0, len(payload) - 7, 8):
                pos_idx = struct.unpack_from("<H", payload, off)[0]
                opacity = struct.unpack_from("<f", payload, off + 4)[0]
                weights[pos_idx] = opacity
    return land


@dataclass
class LandRef:
    plugin_idx: int
    file_offset: int
    size: int
    compressed: bool
    water_height: float
    cell_x: int
    cell_y: int


def collect_winning_land_refs(
    lo: LoadOrder,
    target_worlds: list[str],
    cell_filter: tuple[int, int] | None = None,
) -> dict[str, dict[tuple[int, int], LandRef]]:
    """Single-pass scan storing only tiny file-offset pointers (~1 MB RAM instead of 10+ GB!)."""
    targets_map = {w.lower(): w for w in target_worlds}
    collected: dict[str, dict[tuple[int, int], LandRef]] = {w: {} for w in target_worlds}
    default_water: dict[str, float] = {w: -1e9 for w in target_worlds}

    def walk(fh, end_pos: int, pidx: int, wname: str, cur_xy: tuple[int, int] | None, cur_water: float):
        xy = cur_xy
        wh = cur_water
        w_default = default_water.get(wname, -1e9)
        while fh.tell() < end_pos:
            hdr = fh.read(24)
            if len(hdr) < 24:
                break
            rt = hdr[:4]
            sz = struct.unpack_from("<I", hdr, 4)[0]
            if rt == b"GRUP":
                gtype = struct.unpack_from("<I", hdr, 12)[0]
                g_end = fh.tell() + sz - 24
                if gtype in (4, 5, 6, 9):
                    walk(fh, g_end, pidx, wname, xy, wh)
                else:
                    fh.seek(g_end)
            elif rt == b"CELL":
                flags = struct.unpack_from("<I", hdr, 8)[0]
                cdata = fh.read(sz)
                found_xy = None
                cell_wh = w_default
                for sig, payload in iter_subrecords(cdata, bool(flags & 0x00040000)):
                    if sig == b"XCLC" and len(payload) >= 8:
                        found_xy = struct.unpack_from("<ii", payload, 0)
                    elif sig == b"XCLW" and len(payload) >= 4:
                        val = struct.unpack_from("<f", payload, 0)[0]
                        if math.isfinite(val) and abs(val) < 1e8:
                            cell_wh = val
                xy = found_xy
                wh = cell_wh
            elif rt == b"LAND":
                data_off = fh.tell()
                if xy is not None and (cell_filter is None or xy == cell_filter):
                    flags = struct.unpack_from("<I", hdr, 8)[0]
                    collected[wname][xy] = LandRef(
                        plugin_idx=pidx,
                        file_offset=data_off,
                        size=sz,
                        compressed=bool(flags & 0x00040000),
                        water_height=wh,
                        cell_x=xy[0],
                        cell_y=xy[1],
                    )
                fh.seek(sz, 1)
            else:
                fh.seek(sz, 1)

    for pidx, (pname, path, _is_esl, _slot) in enumerate(lo.plugins):
        with path.open("rb") as fh:
            hdr = fh.read(24)
            if len(hdr) < 24 or hdr[:4] != b"TES4":
                continue
            fh.seek(struct.unpack_from("<I", hdr, 4)[0], 1)
            fsize = path.stat().st_size
            while fh.tell() < fsize:
                gh = fh.read(24)
                if len(gh) < 24 or gh[:4] != b"GRUP":
                    break
                gsize = struct.unpack_from("<I", gh, 4)[0]
                glabel = gh[8:12]
                g_end = fh.tell() + gsize - 24
                if glabel != b"WRLD":
                    fh.seek(g_end)
                    continue
                cur_wname: str | None = None
                while fh.tell() < g_end:
                    rh = fh.read(24)
                    if len(rh) < 24:
                        break
                    rtype = rh[:4]
                    rsize = struct.unpack_from("<I", rh, 4)[0]
                    if rtype == b"WRLD":
                        rflags = struct.unpack_from("<I", rh, 8)[0]
                        rdata = fh.read(rsize)
                        edid = ""
                        dn_water: float | None = None
                        for sig, payload in iter_subrecords(rdata, bool(rflags & 0x00040000)):
                            if sig == b"EDID":
                                edid = payload.rstrip(b"\x00").decode("utf-8", errors="ignore").lower()
                            elif sig == b"DNAM" and len(payload) >= 8:
                                wh_val = struct.unpack_from("<f", payload, 4)[0]
                                if math.isfinite(wh_val) and abs(wh_val) < 1e8:
                                    dn_water = wh_val
                        cur_wname = targets_map.get(edid)
                        if cur_wname and dn_water is not None:
                            default_water[cur_wname] = dn_water
                    elif rtype == b"GRUP":
                        cg_end = fh.tell() + rsize - 24
                        if cur_wname:
                            walk(fh, cg_end, pidx, cur_wname, None, default_water[cur_wname])
                        else:
                            fh.seek(cg_end)
                    else:
                        fh.seek(rsize, 1)
    return collected


def build_normal_aligned_rotation(normal: tuple[float, float, float], yaw: float) -> tuple[float, ...]:
    nx, ny, nz = normal
    fx, fy, fz = math.cos(yaw), math.sin(yaw), 0.0
    rx = fy * nz - fz * ny
    ry = fz * nx - fx * nz
    rz = fx * ny - fy * nx
    rl = math.sqrt(rx * rx + ry * ry + rz * rz)
    if rl < 1e-5:
        rx, ry, rz = 1.0, 0.0, 0.0
    else:
        rx, ry, rz = rx / rl, ry / rl, rz / rl
    ux = ny * rz - nz * ry
    uy = nz * rx - nx * rz
    uz = nx * ry - ny * rx
    return (rx, ry, rz, ux, uy, uz, nx, ny, nz)


def f16_anchor(coord: float) -> float:
    """Fallout 4 truncates float16 grass instance origins toward zero in 12-cell (49,152-unit) blocks."""
    block = 12.0 * CELL_SIZE
    return math.trunc(coord / block) * block


def pack_instance(px: float, py: float, pz: float, scale: float, r: tuple[float, ...], bias: float = -0.1488) -> bytes:
    lx = px - f16_anchor(px)
    ly = py - f16_anchor(py)
    lz = max(-65000.0, min(65000.0, pz))
    return struct.pack(
        "<16e",
        lx, ly, lz, scale,
        r[0], r[1], r[2], r[7],
        r[3], r[4], r[5], r[8],
        r[6], bias, 0.0, 0.0,
    )


def sample_land(land: LandData, lx: float, ly: float) -> tuple[float, tuple[float, float, float]]:
    gx = max(0.0, min(GRID_VERTS - 1.001, (lx / CELL_SIZE) * (GRID_VERTS - 1)))
    gy = max(0.0, min(GRID_VERTS - 1.001, (ly / CELL_SIZE) * (GRID_VERTS - 1)))
    ix, iy = int(gx), int(gy)
    tx, ty = gx - ix, gy - iy

    h = land.heights
    assert h is not None
    z00, z10 = h[iy][ix], h[iy][ix + 1]
    z01, z11 = h[iy + 1][ix], h[iy + 1][ix + 1]
    z = (z00 * (1 - tx) + z10 * tx) * (1 - ty) + (z01 * (1 - tx) + z11 * tx) * ty

    n = land.normals
    if n:
        n00, n10 = n[iy][ix], n[iy][ix + 1]
        n01, n11 = n[iy + 1][ix], n[iy + 1][ix + 1]
        nx = (n00[0] * (1 - tx) + n10[0] * tx) * (1 - ty) + (n01[0] * (1 - tx) + n11[0] * tx) * ty
        ny = (n00[1] * (1 - tx) + n10[1] * tx) * (1 - ty) + (n01[1] * (1 - tx) + n11[1] * tx) * ty
        nz = (n00[2] * (1 - tx) + n10[2] * tx) * (1 - ty) + (n01[2] * (1 - tx) + n11[2] * tx) * ty
        ln = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
        return z, (nx / ln, ny / ln, nz / ln)
    return z, (0.0, 0.0, 1.0)


def passes_water_filter(
    pz: float,
    water_h: float,
    gr: GrassRecord,
    water_margin: float = 24.0,
    skip_underwater: bool = True,
) -> bool:
    if water_h <= -1e8:
        return True
    diff = pz - water_h
    ufw = float(gr.units_from_water)
    wtype = gr.units_from_water_type
    # Fallout 4 GRAS water types:
    # 0=AboveAtLeast, 1=AboveAtMost, 2=BelowAtLeast, 3=BelowAtMost,
    # 4=EitherAtLeast, 5=EitherAtMost, 6=EitherAtLeast(alt), 7=AboveOrBelow/Ignore
    if skip_underwater and diff < water_margin:
        return False
    if wtype == 0:
        return diff >= max(ufw, water_margin if skip_underwater else 0.0)
    if wtype == 1:
        lo = water_margin if skip_underwater else 0.0
        return lo <= diff <= ufw
    if wtype == 2:
        return False if skip_underwater else (diff <= -ufw)
    if wtype == 3:
        return False if skip_underwater else (-ufw <= diff <= 0.0)
    if wtype in (4, 6):
        return (diff >= max(ufw, water_margin)) if skip_underwater else (abs(diff) >= ufw)
    if wtype == 5:
        return (water_margin <= diff <= ufw) if skip_underwater else (abs(diff) <= ufw)
    if wtype == 7:
        return (diff >= water_margin) if skip_underwater else True
    return diff >= (water_margin if skip_underwater else 0.0)


def compute_vertex_ltex_weights(land: LandData, q: int, vx: int, vy: int) -> dict[int, float]:
    """Compute normalized LTEX blend weights at quadrant vertex (vx, vy) in [0..16]."""
    weights: dict[int, float] = {}
    base_fid = land.base_tex.get(q)
    if base_fid:
        weights[base_fid] = 1.0
    v_idx = vy * QUAD_VERTS + vx
    for ltex_fid, alpha_map in land.alpha_layers.get(q, []):
        a = alpha_map.get(v_idx, 0.0)
        if a <= 0.001:
            continue
        inv = 1.0 - a
        for k in list(weights.keys()):
            weights[k] *= inv
        weights[ltex_fid] = weights.get(ltex_fid, 0.0) + a
    return weights


def gid_filename(world: str, x: int, y: int) -> str:
    return f"{world}x{x:04d}y{y:04d}.gid"


def generate_cell_gid(
    land: LandData,
    gras_map: dict[int, GrassRecord],
    ltex_map: dict[int, LandTextureRecord],
    min_grass_size: int = 20,
    max_grass_types: int = 4,
    density_mult: float = 1.0,
    water_margin: float = 24.0,
    skip_underwater: bool = True,
    exclusions: list[ExclusionBox] | None = None,
    stats: dict[str, int] | None = None,
) -> bytes:
    if land.heights is None:
        return struct.pack("<I", 0)

    cell_origin_x = land.cell_x * CELL_SIZE
    cell_origin_y = land.cell_y * CELL_SIZE
    half = CELL_SIZE / 2.0
    spacing = max(10.0, float(min_grass_size) / max(0.25, density_mult))

    buckets: dict[int, dict[int, list[tuple[float, float, float, float, tuple[float, ...]]]]] = {}

    for q in range(4):
        if q not in land.base_tex and q not in land.alpha_layers:
            continue

        qx_off = (q % 2) * half
        qy_off = (q // 2) * half

        # Track unique grass types allowed in this quadrant (respecting max_grass_types)
        quad_grass_cap: list[int] = []
        seen_ltex: list[int] = []
        if q in land.base_tex:
            seen_ltex.append(land.base_tex[q])
        for lf, _ in land.alpha_layers.get(q, []):
            if lf not in seen_ltex:
                seen_ltex.append(lf)
        has_any_grass = False
        for lf in seen_ltex:
            lt = ltex_map.get(lf)
            if lt and lt.grass_ids:
                has_any_grass = True
                break
        if not has_any_grass:
            continue

        seed_int = int.from_bytes(
            hashlib.md5(f"{land.cell_x},{land.cell_y},{q}".encode()).digest()[:8], "little"
        )
        rng = random.Random(seed_int)

        steps = max(1, int(half / spacing))
        for sy in range(steps):
            for sx in range(steps):
                qx_local = (sx + rng.random()) * spacing
                qy_local = (sy + rng.random()) * spacing
                lx = qx_off + qx_local
                ly = qy_off + qy_local

                # Nearest vertex in 17x17 quadrant for texture alpha weighting
                vx = min(QUAD_VERTS - 1, max(0, int(round((qx_local / half) * (QUAD_VERTS - 1)))))
                vy = min(QUAD_VERTS - 1, max(0, int(round((qy_local / half) * (QUAD_VERTS - 1)))))
                tex_w = compute_vertex_ltex_weights(land, q, vx, vy)
                if not tex_w:
                    continue

                # Accumulate grass weights from painted textures
                grass_weights: dict[int, float] = {}
                for lfid, wt in tex_w.items():
                    if wt < 0.05:
                        continue
                    lt = ltex_map.get(lfid)
                    if not lt or not lt.grass_ids:
                        continue
                    for gf in lt.grass_ids:
                        if gf in gras_map and gras_map[gf].model_path:
                            grass_weights[gf] = grass_weights.get(gf, 0.0) + wt
                if not grass_weights:
                    continue

                pz, normal = sample_land(land, lx, ly)
                slope_deg = math.degrees(math.acos(max(-1.0, min(1.0, normal[2]))))
                wx = cell_origin_x + lx
                wy = cell_origin_y + ly

                if exclusions and point_in_exclusions(wx, wy, pz, exclusions):
                    if stats is not None:
                        stats["object_culled"] = stats.get("object_culled", 0) + 1
                    continue

                for gf, wt in grass_weights.items():
                    if gf not in quad_grass_cap:
                        if len(quad_grass_cap) >= max_grass_types:
                            continue
                        quad_grass_cap.append(gf)
                    gr = gras_map[gf]
                    if slope_deg < gr.min_slope or slope_deg > gr.max_slope:
                        continue
                    if not passes_water_filter(pz, land.water_height, gr, water_margin=water_margin, skip_underwater=skip_underwater):
                        if stats is not None:
                            stats["water_culled"] = stats.get("water_culled", 0) + 1
                        continue
                    # Weighted density roll
                    if rng.random() * 100.0 > (gr.density * min(1.0, wt)):
                        continue
                    scale = max(0.25, 1.0 + (rng.random() * 2.0 - 1.0) * gr.height_range)
                    yaw = rng.random() * math.tau
                    rot = build_normal_aligned_rotation(normal, yaw)
                    buckets.setdefault(gf, {}).setdefault(q, []).append((wx, wy, pz, scale, rot))

    if not buckets:
        return b""

    out = bytearray()
    out += struct.pack("<I", len(buckets))
    for gf, quads in buckets.items():
        gr = gras_map[gf]
        raw_path = gr.model_path.encode("ascii", errors="ignore") + b"\x00"
        out += struct.pack("<I", len(raw_path))
        out += raw_path
        # Verified 6/6 against engine-written .gid: this float is GRAS.DATA.wave_period
        wave = gr.wave_period if gr.wave_period > 0 else 10.0
        out += struct.pack("<fI", wave, gf & 0xFFFFFFFF)
        # Verified 8/8 against engine-written .gid: 3 booleans matching GRAS.flags bits 0, 1, 2
        out += bytes((
            1 if (gr.flags & 0x01) else 0,
            1 if (gr.flags & 0x02) else 0,
            1 if (gr.flags & 0x04) else 0,
        ))
        out += struct.pack("<I", len(quads))
        for q_idx in sorted(quads.keys()):
            insts = quads[q_idx]
            packed = bytearray()
            wxs: list[float] = []
            wys: list[float] = []
            wzs: list[float] = []
            for wx, wy, pz, scale, rot in insts:
                rec = pack_instance(wx, wy, pz, scale, rot)
                packed += rec
                qx_v, qy_v, qz_v = struct.unpack_from("<3e", rec, 0)
                wxs.append(qx_v + f16_anchor(wx))
                wys.append(qy_v + f16_anchor(wy))
                wzs.append(qz_v)
            # Quad AABB is in WORLD coordinates (not anchor-shifted local float16 space),
            # with exactly +30.0 padding on every axis around quantized instance bounds.
            cx = (min(wxs) + max(wxs)) * 0.5
            cy = (min(wys) + max(wys)) * 0.5
            cz = (min(wzs) + max(wzs)) * 0.5
            hx = (max(wxs) - min(wxs)) * 0.5 + 30.0
            hy = (max(wys) - min(wys)) * 0.5 + 30.0
            hz = (max(wzs) - min(wzs)) * 0.5 + 30.0
            out += struct.pack("<6fIII", cx, cy, cz, hx, hy, hz, 0, len(insts), 16)
            out += packed
    return bytes(out)


def apply_season_rules(
    gras_map: dict[int, GrassRecord],
    season_key: str,
    rules_path: Path | None,
) -> tuple[dict[int, GrassRecord], int]:
    """Filter GRAS records using optional per-season allow/exclude glob rules."""
    if rules_path is None or not rules_path.is_file():
        return gras_map, 0
    try:
        raw = json.loads(rules_path.read_text(encoding="utf-8-sig"))
    except Exception as exc:
        print(f"[RULES] Warning: failed reading {rules_path}: {exc}", flush=True)
        return gras_map, 0
    cfg = raw.get(season_key)
    if not isinstance(cfg, dict):
        return gras_map, 0
    allow = [str(p).lower() for p in cfg.get("allow", []) if p]
    exclude = [str(p).lower() for p in cfg.get("exclude", []) if p]
    if not allow and not exclude:
        return gras_map, 0

    filtered: dict[int, GrassRecord] = {}
    removed = 0
    for fid, gr in gras_map.items():
        edid = (gr.edid or "").lower()
        stem = Path(gr.model_path or "").stem.lower()
        name = Path(gr.model_path or "").name.lower()
        keys = (edid, stem, name)
        if allow and not any(fnmatch.fnmatch(k, pat) for k in keys for pat in allow):
            removed += 1
            continue
        if exclude and any(fnmatch.fnmatch(k, pat) for k in keys for pat in exclude):
            removed += 1
            continue
        filtered[fid] = gr
    return filtered, removed


def append_benchmark_log(
    log_path: Path,
    season_name: str,
    worlds: list[str],
    num_plugins: int,
    total_cells: int,
    written: int,
    empty: int,
    skipped: int,
    water_culled: int,
    object_culled: int,
    density_mult: float,
    min_grass_size: int,
    total_s: float,
) -> None:
    try:
        log_path.parent.mkdir(parents=True, exist_ok=True)
        ts = datetime.datetime.now().strftime("%Y-%m-%dT%H:%M:%S")
        row = (
            f"{ts} | season={season_name} | worlds={','.join(worlds)} | plugins={num_plugins} | "
            f"cells={total_cells} | written={written} | empty={empty} | skipped={skipped} | "
            f"water_culled={water_culled} | object_culled={object_culled} | "
            f"density={density_mult:.2f}x | minGrass={min_grass_size} | total_s={total_s:.1f}\n"
        )
        with log_path.open("a", encoding="utf-8") as fh:
            fh.write(row)
    except Exception:
        pass


def write_progress(path: Path, status: str, season: str, world: str, done: int, total: int, written: int) -> None:
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(
            json.dumps(
                {
                    "status": status,
                    "season": season,
                    "seasonsEnabled": season.lower() != "flat",
                    "worldspace": world,
                    "done": done,
                    "total": total,
                    "cachedFiles": written,
                    "memoryGB": 0.0,
                    "updatedAt": int(time.time()),
                },
                indent=2,
            ),
            encoding="utf-8",
        )
    except Exception:
        pass


def main() -> int:
    ap = argparse.ArgumentParser(description="Clean-room offline Fallout 4 .gid grass cache generator v0.2.0")
    ap.add_argument("--profile", default="", help="MO2 profile folder (auto-resolves mods/ and plugins.txt)")
    ap.add_argument("--mods-root", default="", help="Optional override for MO2 mods/ directory")
    ap.add_argument("--data-dir", default="", help="Fallout 4 Data directory (for Vortex/manual/non-MO2 installs)")
    ap.add_argument("--plugins-txt", default="", help="Optional override for plugins.txt (defaults to profile or AppData/Local/Fallout4)")
    ap.add_argument("--worldspaces", default="Commonwealth,NukaWorld,DLC03FarHarbor,DiamondCity")
    ap.add_argument("--season", default="Autumn", help="Winter|Spring|Summer|Autumn|Flat")
    ap.add_argument("--out-root", default=str(DEFAULT_OUT_ROOT))
    ap.add_argument("--progress-file", default=str(DEFAULT_PROGRESS))
    ap.add_argument("--min-grass-size", type=int, default=20)
    ap.add_argument("--density-mult", type=float, default=1.0, help="Density multiplier (1.0=default spacing=iMinGrassSize, >1.0 denser)")
    ap.add_argument("--max-grass-types", type=int, default=0, help="0 = use season default (Seasons Change)")
    ap.add_argument("--water-margin", type=float, default=24.0, help="Keep grass at least N units above water height (default 24.0)")
    ap.add_argument("--allow-underwater", action="store_true", help="Include underwater/shoreline grass types (e.g. kelp/river grass)")
    ap.add_argument("--object-margin", type=float, default=8.0, help="Padding around static object exclusion boxes (default 8.0)")
    ap.add_argument("--no-object-exclude", action="store_true", help="Disable static object exclusion (No Grass In Objects)")
    ap.add_argument("--season-rules", default="", help="Optional path to season_rules.json (auto-loads next to script if present)")
    ap.add_argument("--benchmark-log", default="", help="Optional path to persistent GrassCacheBusters-Benchmark.log")
    ap.add_argument("--cell", nargs=2, type=int, metavar=("X", "Y"), help="Optional single-cell mode")
    ap.add_argument("--skip-existing", action="store_true")
    args = ap.parse_args()

    t0 = time.time()
    season_name = args.season
    season_key = season_name.lower()
    max_types = args.max_grass_types if args.max_grass_types > 0 else SEASON_MAX_GRASS.get(season_key, 4)

    out_dir = Path(args.out_root) if season_key == "flat" else Path(args.out_root) / season_name
    out_dir.mkdir(parents=True, exist_ok=True)
    prog_path = Path(args.progress_file)

    worlds = [w.strip() for w in args.worldspaces.split(",") if w.strip()]
    profile_path = Path(args.profile) if args.profile else (DEFAULT_PROFILE if not args.data_dir else None)
    mods_root = Path(args.mods_root) if args.mods_root else None
    data_root = Path(args.data_dir) if args.data_dir else None
    plugins_txt = Path(args.plugins_txt) if args.plugins_txt else None
    lo = LoadOrder(profile_path, mods_root=mods_root, data_root=data_root, plugins_txt=plugins_txt)
    print(f"[LO] Loaded {len(lo.plugins)} plugins | season={season_name} (maxGrassTypes={max_types}, minGrassSize={args.min_grass_size}, densityMult={args.density_mult:.2f}x)", flush=True)

    gras_map, ltex_map = load_gras_and_ltex(lo)
    rules_path = Path(args.season_rules) if args.season_rules else (Path(__file__).resolve().parent / "season_rules.json")
    gras_map, rules_removed = apply_season_rules(gras_map, season_key, rules_path)
    if rules_removed > 0:
        print(f"[RULES] season={season_name} | filtered={rules_removed} GRAS types via {rules_path.name}", flush=True)
    print(f"[RECORDS] GRAS={len(gras_map)} | LTEX={len(ltex_map)}", flush=True)

    cell_filter = tuple(args.cell) if args.cell else None
    print(f"[SCAN] Scanning LAND pointers across {worlds}...", flush=True)
    all_refs = collect_winning_land_refs(lo, worlds, cell_filter=cell_filter)

    total_cells = sum(len(v) for v in all_refs.values())
    print(f"[SCAN] Indexed {total_cells:,} winning LAND records in {time.time() - t0:.1f}s (streaming mode, low RAM)", flush=True)

    all_exclusions: dict[str, dict[tuple[int, int], list[ExclusionBox]]] = {}
    if not args.no_object_exclude:
        t_obj = time.time()
        static_bounds = load_static_bounds(lo)
        all_exclusions = collect_static_exclusions(lo, worlds, static_bounds, margin=args.object_margin)
        total_boxes = sum(len(b) for wm in all_exclusions.values() for b in wm.values())
        print(f"[EXCL] Indexed {len(static_bounds):,} STAT/SCOL/MSTT bounds -> {total_boxes:,} cell-bucketed footprints in {time.time() - t_obj:.1f}s", flush=True)

    done = 0
    written = 0
    skipped = 0
    empty = 0
    stats: dict[str, int] = {"water_culled": 0, "object_culled": 0}
    skip_underwater = not args.allow_underwater
    t_gen = time.time()
    open_files: dict[int, object] = {}

    try:
        for wname in worlds:
            refs = all_refs.get(wname, {})
            for (cx, cy), ref in sorted(refs.items()):
                done += 1
                out_file = out_dir / gid_filename(wname, cx, cy)
                if args.skip_existing and out_file.is_file():
                    skipped += 1
                else:
                    fh = open_files.get(ref.plugin_idx)
                    if fh is None:
                        fh = lo.plugins[ref.plugin_idx][1].open("rb")
                        open_files[ref.plugin_idx] = fh
                    fh.seek(ref.file_offset)
                    ldata = fh.read(ref.size)
                    pk = lo.plugins[ref.plugin_idx][0].lower()
                    land = decode_land_record(ldata, ref.compressed, pk, lo, ref.cell_x, ref.cell_y, ref.water_height)
                    cell_excl = all_exclusions.get(wname, {}).get((cx, cy))
                    gid = generate_cell_gid(
                        land,
                        gras_map,
                        ltex_map,
                        args.min_grass_size,
                        max_types,
                        args.density_mult,
                        water_margin=args.water_margin,
                        skip_underwater=skip_underwater,
                        exclusions=cell_excl,
                        stats=stats,
                    )
                    if gid:
                        out_file.write_bytes(gid)
                        written += 1
                    else:
                        empty += 1

                if done % 250 == 0 or done == total_cells:
                    elapsed_gen = max(0.001, time.time() - t_gen)
                    rate = done / elapsed_gen
                    eta = (total_cells - done) / max(1.0, rate)
                    print(
                        f"[GEN] {wname} ({cx},{cy}) | {done:,}/{total_cells:,} ({done * 100.0 / max(1, total_cells):.1f}%) | "
                        f"written={written:,} empty={empty:,} skipped={skipped:,} | {rate:.0f} cells/s | ETA {eta:.0f}s",
                        flush=True,
                    )
                    write_progress(prog_path, "generating", season_name, wname, done, total_cells, written)
    finally:
        for fh in open_files.values():
            try:
                fh.close()
            except Exception:
                pass

    elapsed = time.time() - t0
    print(
        f"[DONE] season={season_name} | written={written:,} empty={empty:,} skipped={skipped:,} "
        f"water_culled={stats['water_culled']:,} object_culled={stats['object_culled']:,} | total_time={elapsed:.1f}s -> {out_dir}",
        flush=True,
    )
    bench_path = Path(args.benchmark_log) if args.benchmark_log else (prog_path.parent / "GrassCacheBusters-Benchmark.log")
    append_benchmark_log(
        bench_path,
        season_name=season_name,
        worlds=worlds,
        num_plugins=len(lo.plugins),
        total_cells=total_cells,
        written=written,
        empty=empty,
        skipped=skipped,
        water_culled=stats["water_culled"],
        object_culled=stats["object_culled"],
        density_mult=args.density_mult,
        min_grass_size=args.min_grass_size,
        total_s=elapsed,
    )
    write_progress(prog_path, "done", season_name, "", done, total_cells, written)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
