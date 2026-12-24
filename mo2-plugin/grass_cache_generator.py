"""
Mod Organizer 2 plugin: Season Grass Cache Generator (Offline v0.2.0)

Drop into `<MO2_Root>/plugins/grass_cache_generator.py`.
Appears under Tools -> Season Grass Cache Generator.

Runs the clean-room offline generator (offline_gen.py) directly against the active
MO2 profile — NO Fallout4.exe launch, NO GPU, NO crashes, optional Seasons routing!
"""

from __future__ import annotations

import json
import os
import queue
import shutil
import subprocess
import threading
from pathlib import Path

import mobase
from PyQt6.QtCore import Qt, QTimer
from PyQt6.QtGui import QIcon
from PyQt6.QtWidgets import (
    QCheckBox,
    QDialog,
    QFormLayout,
    QGroupBox,
    QHBoxLayout,
    QLabel,
    QListWidget,
    QListWidgetItem,
    QMessageBox,
    QPlainTextEdit,
    QProgressBar,
    QPushButton,
    QSlider,
    QSpinBox,
    QVBoxLayout,
)

PLUGIN_NAME = "Grass Cache Busters"
DEFAULT_SEASONS = ["Winter", "Spring", "Summer", "Autumn"]
_HERE = Path(__file__).resolve().parent


DEFAULT_FALLBACK_WORLDS = ["Commonwealth", "NukaWorld", "DLC03FarHarbor", "DiamondCity"]


def _detect_f4se_dir() -> Path:
    """Resolve My Games\\Fallout4\\F4SE via env/USERPROFILE/OneDrive (handles custom docs)."""
    candidates: list[Path] = []
    if os.environ.get("F4_DOCS_DIR"):
        candidates.append(Path(os.environ["F4_DOCS_DIR"]) / "My Games" / "Fallout4" / "F4SE")
    candidates.extend([
        Path.home() / "Documents" / "My Games" / "Fallout4" / "F4SE",
        Path.home() / "OneDrive" / "Documents" / "My Games" / "Fallout4" / "F4SE",
        Path(r"S:\Documents\My Games\Fallout4\F4SE"),
    ])
    # Prefer the first dir that already contains the manifest
    for cand in candidates:
        if (cand / "GrassWorldspaces-Manifest.json").is_file():
            return cand
    for cand in candidates:
        if cand.is_dir():
            return cand
    return Path.home() / "Documents" / "My Games" / "Fallout4" / "F4SE"


def _find_python() -> list[str] | None:
    """Locate a real Python 3 executable (skips Windows Store App Execution Alias stubs)."""
    cand = shutil.which("python")
    if cand and "windowsapps" not in cand.lower():
        return [cand]
    cand = shutil.which("python3")
    if cand and "windowsapps" not in cand.lower():
        return [cand]
    py_launcher = shutil.which("py")
    if py_launcher and "windowsapps" not in py_launcher.lower():
        return [py_launcher, "-3"]
    for root in (
        Path(os.environ.get("LOCALAPPDATA", "")) / "Programs" / "Python",
        Path(r"C:\Program Files"),
        Path(r"C:\\"),
    ):
        if root.is_dir():
            for exe in sorted(root.glob("Python3*/python.exe"), reverse=True):
                if exe.is_file():
                    return [str(exe)]
    return None


def _find_offline_gen() -> Path:
    for cand in (
        _HERE / "offline_gen.py",
        _HERE / "grass_cache_busters" / "offline_gen.py",
        Path(r"G:\Repositories\GrassCacheBusters\offline_gen.py"),
        Path(r"G:\Repositories\SeasonGrassCache\offline_gen.py"),
    ):
        if cand.is_file():
            return cand
    return _HERE / "offline_gen.py"


DEFAULT_F4SE_DIR = _detect_f4se_dir()
DEFAULT_MANIFEST = DEFAULT_F4SE_DIR / "GrassWorldspaces-Manifest.json"
PROGRESS_FILE = DEFAULT_F4SE_DIR / "SeasonGrassCache-Progress.json"
OFFLINE_GEN_SCRIPT = _find_offline_gen()
DEFAULT_OUT_ROOT = Path(r"E:\MO2 Fallout 4\mods\Cache - Grass\Grass")


def _default_world_checked(editor_id: str) -> bool:
    low = editor_id.lower()
    if low.startswith("test"):
        return False
    if low in ("nukaworldamphitheater", "sanctuaryhillsworld"):
        return False
    return True


class GrassCacheDialog(QDialog):
    def __init__(self, organizer: mobase.IOrganizer, parent=None) -> None:
        super().__init__(parent)
        self._organizer = organizer
        self._out_root = self._detect_out_root()
        self.setWindowTitle(f"{PLUGIN_NAME} (Offline v1.0.0)")
        self.resize(700, 560)

        self._running = False
        self._season_queue: list[str] = []
        self._current_season: str | None = None
        self._proc: subprocess.Popen[str] | None = None
        self._log_queue: queue.Queue[str] = queue.Queue()
        self._reader_thread: threading.Thread | None = None

        self._timer = QTimer(self)
        self._timer.setInterval(250)
        self._timer.timeout.connect(self._on_tick)

        self._build_ui()
        self._load_manifest()
        self._refresh_status_label()

    def _build_ui(self) -> None:
        root = QVBoxLayout(self)

        # Seasons group
        seasons_box = QGroupBox("Seasons (Optional)")
        s_layout = QVBoxLayout(seasons_box)
        self.chk_use_seasons = QCheckBox("Enable seasonal cache folders (Data\\Grass\\<Season>\\)")
        self.chk_use_seasons.setChecked(True)
        self.chk_use_seasons.toggled.connect(self._on_seasons_toggled)
        s_layout.addWidget(self.chk_use_seasons)

        row = QHBoxLayout()
        self.season_checks: dict[str, QCheckBox] = {}
        for name in DEFAULT_SEASONS:
            chk = QCheckBox(name)
            chk.setChecked(name == "Autumn")
            self.season_checks[name] = chk
            row.addWidget(chk)
        row.addStretch()
        s_layout.addLayout(row)
        root.addWidget(seasons_box)

        # Worldspaces group
        ws_box = QGroupBox("Worldspaces (from GrassWorldspaces-Manifest.json)")
        ws_layout = QVBoxLayout(ws_box)
        self.ws_list = QListWidget()
        ws_layout.addWidget(self.ws_list)
        ws_btns = QHBoxLayout()
        btn_refresh = QPushButton("Refresh Manifest")
        btn_refresh.clicked.connect(self._load_manifest)
        ws_btns.addWidget(btn_refresh)
        btn_all = QPushButton("Select Playable")
        btn_all.clicked.connect(self._select_playable)
        ws_btns.addWidget(btn_all)
        ws_btns.addStretch()
        ws_layout.addLayout(ws_btns)
        root.addWidget(ws_box)

        # Options
        opt_box = QGroupBox("Offline Generator Settings")
        form = QFormLayout(opt_box)
        self.spin_min_grass = QSpinBox()
        self.spin_min_grass.setRange(5, 100)
        self.spin_min_grass.setValue(20)
        self.spin_min_grass.valueChanged.connect(self._update_density_label)
        form.addRow("iMinGrassSize:", self.spin_min_grass)

        dens_row = QHBoxLayout()
        self.slider_density = QSlider(Qt.Orientation.Horizontal)
        self.slider_density.setRange(50, 200)  # 0.50x .. 2.00x
        self.slider_density.setSingleStep(5)
        self.slider_density.setPageStep(10)
        self.slider_density.setValue(100)
        self.slider_density.valueChanged.connect(self._update_density_label)
        self.lbl_density = QLabel("1.00x (spacing 20.0)")
        self.lbl_density.setMinimumWidth(145)
        dens_row.addWidget(self.slider_density, 1)
        dens_row.addWidget(self.lbl_density)
        form.addRow("Density:", dens_row)

        self.chk_skip_existing = QCheckBox("Skip existing .gid files")
        self.chk_skip_existing.setChecked(False)
        form.addRow("Incremental:", self.chk_skip_existing)
        root.addWidget(opt_box)

        # Progress
        self.lbl_status = QLabel("Idle — Ready (no game launch required)")
        root.addWidget(self.lbl_status)
        self.progress = QProgressBar()
        self.progress.setRange(0, 100)
        self.progress.setValue(0)
        root.addWidget(self.progress)

        self.log_view = QPlainTextEdit()
        self.log_view.setReadOnly(True)
        self.log_view.setMaximumBlockCount(500)
        root.addWidget(self.log_view)

        # Action buttons
        btns = QHBoxLayout()
        self.btn_start = QPushButton("Start Generation")
        self.btn_start.clicked.connect(self._on_start)
        btns.addWidget(self.btn_start)

        self.btn_stop = QPushButton("Stop")
        self.btn_stop.setEnabled(False)
        self.btn_stop.clicked.connect(self._on_stop)
        btns.addWidget(self.btn_stop)

        btn_out = QPushButton("Open Cache - Grass Folder")
        btn_out.clicked.connect(self._open_out_folder)
        btns.addWidget(btn_out)

        btns.addStretch()
        btn_close = QPushButton("Close")
        btn_close.clicked.connect(self.close)
        btns.addWidget(btn_close)
        root.addLayout(btns)

    def _update_density_label(self) -> None:
        mult = self.slider_density.value() / 100.0
        spacing = max(10.0, float(self.spin_min_grass.value()) / max(0.25, mult))
        self.lbl_density.setText(f"{mult:.2f}x (spacing {spacing:.1f})")

    def _on_seasons_toggled(self, checked: bool) -> None:
        for chk in self.season_checks.values():
            chk.setEnabled(checked)

    def _load_manifest(self) -> None:
        self.ws_list.clear()
        if not DEFAULT_MANIFEST.is_file():
            self._append_log(f"[INFO] Manifest not found at {DEFAULT_MANIFEST} — using default playable worldspaces.")
            self._append_log("[INFO] Run WorldspacesWithGrass_FO4.pas in xEdit to add modded/custom worldspaces.")
            for edid in DEFAULT_FALLBACK_WORLDS:
                item = QListWidgetItem(f"{edid}  —  (default fallback)")
                item.setData(Qt.ItemDataRole.UserRole, edid)
                item.setFlags(item.flags() | Qt.ItemFlag.ItemIsUserCheckable)
                item.setCheckState(Qt.CheckState.Checked)
                self.ws_list.addItem(item)
            return
        try:
            data = json.loads(DEFAULT_MANIFEST.read_text(encoding="utf-8"))
        except Exception as exc:
            self._append_log(f"[ERROR] Failed reading manifest: {exc}")
            return
        for entry in data:
            edid = entry.get("editorId", "")
            land = entry.get("landCells", 0)
            bounds = f"[{entry.get('minX')}..{entry.get('maxX')}, {entry.get('minY')}..{entry.get('maxY')}]"
            item = QListWidgetItem(f"{edid}  —  {land:,} LAND cells  {bounds}")
            item.setData(Qt.ItemDataRole.UserRole, edid)
            item.setFlags(item.flags() | Qt.ItemFlag.ItemIsUserCheckable)
            item.setCheckState(Qt.CheckState.Checked if _default_world_checked(edid) else Qt.CheckState.Unchecked)
            self.ws_list.addItem(item)
        self._append_log(f"[INFO] Loaded {len(data)} worldspaces from manifest.")

    def _select_playable(self) -> None:
        for i in range(self.ws_list.count()):
            item = self.ws_list.item(i)
            edid = str(item.data(Qt.ItemDataRole.UserRole))
            item.setCheckState(Qt.CheckState.Checked if _default_world_checked(edid) else Qt.CheckState.Unchecked)

    def _selected_worldspaces(self) -> list[str]:
        out: list[str] = []
        for i in range(self.ws_list.count()):
            item = self.ws_list.item(i)
            if item.checkState() == Qt.CheckState.Checked:
                out.append(str(item.data(Qt.ItemDataRole.UserRole)))
        return out

    def _append_log(self, msg: str) -> None:
        self.log_view.appendPlainText(msg)

    def _detect_out_root(self) -> Path:
        try:
            mods_dir = Path(self._organizer.modsPath())
            for name in ("Cache - Grass", "Grass Cache Busters - Output"):
                cand = mods_dir / name / "Grass"
                if cand.is_dir():
                    return cand
            return mods_dir / "Cache - Grass" / "Grass"
        except Exception:
            return DEFAULT_OUT_ROOT

    def _open_out_folder(self) -> None:
        if self._out_root.is_dir():
            os.startfile(str(self._out_root))

    def _profile_path(self) -> str:
        return str(Path(self._organizer.profilePath()))

    def _pump_stdout(self, proc: subprocess.Popen[str]) -> None:
        if not proc.stdout:
            return
        try:
            for line in proc.stdout:
                if line:
                    self._log_queue.put(line.rstrip("\r\n"))
        except Exception:
            pass

    def _launch_current(self) -> None:
        if not self._current_season:
            return
        # Reset stale progress JSON immediately so UI never flashes previous "done"
        try:
            PROGRESS_FILE.parent.mkdir(parents=True, exist_ok=True)
            PROGRESS_FILE.write_text(
                json.dumps(
                    {
                        "status": "scanning",
                        "season": self._current_season,
                        "worldspace": "",
                        "done": 0,
                        "total": 0,
                        "cachedFiles": 0,
                    }
                ),
                encoding="utf-8",
            )
        except Exception:
            pass
        worlds = self._selected_worldspaces()
        py_cmd = _find_python()
        if not py_cmd:
            self._append_log("[ERROR] Python 3 not found. Install Python 3.10+ from https://www.python.org/downloads/ (check 'Add Python to PATH').")
            QMessageBox.critical(
                self,
                PLUGIN_NAME,
                "Python 3 executable not found (the Microsoft Store alias stub is not real Python).\n\n"
                "Please install Python 3.10+ from python.org and check 'Add python.exe to PATH', "
                "then restart MO2 and try again.",
            )
            self._on_stop()
            return
        cmd = [
            *py_cmd,
            "-u",
            str(OFFLINE_GEN_SCRIPT),
            "--profile", self._profile_path(),
            "--worldspaces", ",".join(worlds),
            "--season", self._current_season,
            "--out-root", str(self._out_root),
            "--progress-file", str(PROGRESS_FILE),
            "--min-grass-size", str(self.spin_min_grass.value()),
            "--density-mult", f"{self.slider_density.value() / 100.0:.2f}",
        ]
        try:
            mods_path = self._organizer.modsPath()
            if mods_path:
                cmd.extend(["--mods-root", str(mods_path)])
        except Exception:
            pass
        try:
            data_dir = self._organizer.managedGame().dataDirectory().absolutePath()
            if data_dir:
                cmd.extend(["--data-dir", str(data_dir)])
        except Exception:
            pass
        if self.chk_skip_existing.isChecked():
            cmd.append("--skip-existing")
        self.lbl_status.setText(f"scanning | {self._current_season} | (0/0) | written=0")
        self._append_log(f"[RUN] Season={self._current_season} | Profile={self._organizer.profileName()} | Python={' '.join(py_cmd)}")
        try:
            self._proc = subprocess.Popen(
                cmd,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                encoding="utf-8",
                errors="replace",
                bufsize=1,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            )
        except Exception as exc:
            self._append_log(f"[ERROR] Failed to launch Python: {exc}")
            QMessageBox.critical(self, PLUGIN_NAME, f"Failed to launch Python:\n{exc}")
            self._on_stop()
            return
        self._reader_thread = threading.Thread(target=self._pump_stdout, args=(self._proc,), daemon=True)
        self._reader_thread.start()

    def _on_start(self) -> None:
        if not OFFLINE_GEN_SCRIPT.is_file():
            QMessageBox.critical(self, PLUGIN_NAME, f"Generator script not found:\n{OFFLINE_GEN_SCRIPT}")
            return
        worlds = self._selected_worldspaces()
        if not worlds:
            QMessageBox.warning(self, PLUGIN_NAME, "Select at least one worldspace.")
            return

        if self.chk_use_seasons.isChecked():
            queue = [name for name in DEFAULT_SEASONS if self.season_checks[name].isChecked()]
            if not queue:
                QMessageBox.warning(self, PLUGIN_NAME, "Select at least one season (or uncheck seasonal mode).")
                return
        else:
            queue = ["Flat"]

        self._season_queue = queue
        self._current_season = self._season_queue.pop(0)
        self._running = True
        self.btn_start.setEnabled(False)
        self.btn_stop.setEnabled(True)
        self.progress.setValue(0)
        self._launch_current()
        self._timer.start()

    def _on_stop(self) -> None:
        self._running = False
        self._timer.stop()
        if self._proc and self._proc.poll() is None:
            self._proc.terminate()
        self._proc = None
        self.btn_start.setEnabled(True)
        self.btn_stop.setEnabled(False)
        self.lbl_status.setText("Stopped")
        self._append_log("[STOP] Generation stopped by user.")

    def _refresh_status_label(self) -> None:
        if not self._running:
            return
        if PROGRESS_FILE.is_file():
            try:
                p = json.loads(PROGRESS_FILE.read_text(encoding="utf-8"))
                status = p.get("status", "idle")
                season = p.get("season", "?")
                ws = p.get("worldspace", "")
                done = int(p.get("done", 0))
                total = int(p.get("total", 0))
                cached = int(p.get("cachedFiles", 0))
                if total > 0:
                    self.progress.setValue(int(min(100, (done * 100) / total)))
                self.lbl_status.setText(f"{status} | {season} | {ws} ({done:,}/{total:,}) | written={cached:,}")
            except Exception:
                pass

    def _on_tick(self) -> None:
        if not self._running:
            return

        # Drain live stdout lines streamed by reader thread
        for _ in range(100):
            try:
                line = self._log_queue.get_nowait()
                if line.strip():
                    self._append_log(line)
            except queue.Empty:
                break

        self._refresh_status_label()

        if self._proc:
            rc = self._proc.poll()
            if rc is not None:
                if self._reader_thread:
                    self._reader_thread.join(timeout=1.0)
                while True:
                    try:
                        line = self._log_queue.get_nowait()
                        if line.strip():
                            self._append_log(line)
                    except queue.Empty:
                        break
                self._proc = None
                if rc != 0:
                    self._append_log(f"[ERROR] offline_gen.py exited with code {rc}")
                    self._on_stop()
                    return
                if self._season_queue:
                    self._current_season = self._season_queue.pop(0)
                    self._append_log(f"[NEXT] Advancing to season: {self._current_season}")
                    self._launch_current()
                else:
                    self._running = False
                    self._timer.stop()
                    self.btn_start.setEnabled(True)
                    self.btn_stop.setEnabled(False)
                    self.progress.setValue(100)
                    self.lbl_status.setText("All selected seasons complete!")
                    self._append_log("[DONE] All selected seasons completed.")


class GrassCacheGeneratorTool(mobase.IPluginTool):
    def __init__(self) -> None:
        super().__init__()
        self._organizer: mobase.IOrganizer | None = None
        self._dialog: GrassCacheDialog | None = None

    def init(self, organizer: mobase.IOrganizer) -> bool:
        self._organizer = organizer
        return True

    def name(self) -> str:
        return PLUGIN_NAME

    def author(self) -> str:
        return "Allison Payne"

    def description(self) -> str:
        return "Clean-room offline Fallout 4 grass cache generator with optional seasonal routing."

    def version(self) -> mobase.VersionInfo:
        return mobase.VersionInfo(0, 2, 0, mobase.ReleaseType.ALPHA)

    def isActive(self) -> bool:
        return True

    def settings(self) -> list[mobase.PluginSetting]:
        return []

    def displayName(self) -> str:
        return PLUGIN_NAME

    def tooltip(self) -> str:
        return "Open the Season Grass Cache Generator (Offline)"

    def icon(self) -> QIcon:
        return QIcon()

    def display(self) -> None:
        if self._organizer is None:
            return
        if self._dialog is None:
            self._dialog = GrassCacheDialog(self._organizer, self._parentWidget())
        self._dialog.show()
        self._dialog.raise_()
        self._dialog.activateWindow()


def createPlugin() -> mobase.IPlugin:
    return GrassCacheGeneratorTool()
