#!/usr/bin/env python3
"""The test suite: runs the built game without a window through a list of cases and compares it with what it must come to.

    python scripts/mkw100/run_tests.py quick                       the short round, for every change
    python scripts/mkw100/run_tests.py full                        the long round, for a release (hours)
    python scripts/mkw100/run_tests.py --only lap-100              one case, or several: --only lap-100 online
    python scripts/mkw100/run_tests.py --list                      every case, what it is for and how long it takes

It needs a game that is built and the files of your own disc; by default it takes the play folder of this checkout. Other games are
optional, and cases that need them are shown as skipped without them:

    --game play  --rr play-rr  --if play-if  --rr-if play-rr-if    a play folder, a build folder or the program itself
    --data DATA                                                    the game's files, when the game's settings do not name them

It works on copies in build-tests/ and never touches your settings, saves or videos. At the first crash it stops and runs that one case
again, alone. The report is build-tests/runs/<time>/report.md, made to be pasted into a pull request: no names, no folders of your PC.

Exit codes: 0 nothing failed, 1 something failed, 2 the suite could not run, 3 the drive went away.
docs/mkw100/test-suite.md has the rest: how to add a case, where the expected values come from, what "new value" means.
"""
from __future__ import annotations

import argparse
import functools
import getpass
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path

from suite import cases as kinds
from suite import system
from suite.cases import FAILED, KNOWN, LOOK, NEW, PASSED, SKIPPED, Game, Outcome, Verdict

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
CASES = HERE / "suite" / "cases.json"
VALUES = HERE / "suite" / "values.json"
PROGRAMS = {"base": ("WiiCompiled",), "rr": ("RetroRewind",), "if": ("ItemFever",), "rr-if": ("RetroRewindItemFever",)}
TITLES = {"base": "the game", "rr": "Retro Rewind", "if": "Item Fever", "rr-if": "Retro Rewind + Item Fever"}
MOD_SETTINGS = Path("shared2/Pulsar/RetroRewind6/RRGameSettings.pul")
MOD_SETTINGS_FIRST = 0x2C  # setting i of a mod_settings entry is byte 0x2C + i
LOG_LINES = 15


# --- The games and the copies they run in

@dataclass
class Build:
    """A built game: its program, the folder with its other files, and the folders its settings name."""
    kind: str
    program: Path
    files: Path
    paths: dict[str, object]
    version: str
    digest: str


def read_paths(config: Path) -> dict[str, object]:
    """[paths] of a Config.toml."""
    if not config.is_file():
        return {}
    import tomllib
    try:
        return dict(tomllib.loads(config.read_text(encoding="utf-8-sig")).get("paths", {}))
    except (tomllib.TOMLDecodeError, UnicodeDecodeError):
        return {}


def find_build(kind: str, given: Path, files: Path | None, data: Path | None) -> Build:
    given = given.expanduser().resolve()
    program = given if given.is_file() else system.program_in(given, PROGRAMS[kind])
    if not program:
        raise SystemExit(f"no {PROGRAMS[kind][0]} in {given}")
    files = files.expanduser().resolve() if files else program.parent
    if not (files / "dsp_coef.bin").is_file():
        raise SystemExit(f"{files} has only the program: give the play folder with the rest as well (--files for --game)")
    paths = {k: v for k, v in read_paths(files / "UserData" / "Config.toml").items() if k.endswith("_root") or k == "overlay_roots"}
    paths.pop("nand_root", None)
    if data:
        paths["dvd_root"] = data.expanduser().resolve().as_posix()
    elif "dvd_root" not in paths and (REPO / "Assets" / "DATA").is_dir():
        paths["dvd_root"] = (REPO / "Assets" / "DATA").as_posix()
    if "dvd_root" not in paths or not Path(str(paths["dvd_root"])).is_dir():
        raise SystemExit("the game's files were not found: give their folder with --data (the one with the folders files and sys)")
    note = files / "version.txt"
    version = note.read_text(encoding="utf-8", errors="replace").strip() if note.is_file() and program.parent == files else ""
    return Build(kind, program, files, paths, version, hashlib.sha256(program.read_bytes()).hexdigest()[:12])


class Stage:
    """A folder of the suite's own with a copy of the game, used by one game at a time. Only its shader cache stays from game to game."""

    def __init__(self, folder: Path, build: Build):
        self.folder, self.build, self.data = folder, build, folder / "UserData"
        self.program = folder / (PROGRAMS[build.kind][0] + build.program.suffix)  # the name by which others see that a test runs
        folder.mkdir(parents=True, exist_ok=True)
        system.copy_if_newer(build.program, self.program)
        for source in build.files.iterdir():
            if source.is_file() and (source.suffix.lower() in system.LIBRARIES or ".so." in source.name or source.name in system.FILES):
                system.copy_if_newer(source, folder / source.name)
            elif source.name in system.FOLDERS and source.is_dir():
                for file in (f for f in source.rglob("*") if f.is_file()):
                    system.copy_if_newer(file, folder / source.name / file.relative_to(source))
            elif source.name in system.MOD_FOLDERS and source.is_dir():
                system.link_folder(source, folder / source.name)
        (folder / "portable.txt").write_text("1\n")
        self.data.mkdir(exist_ok=True)

    def prepare(self, game: Game, seed: Path, mod_settings: Path, shaders: Path) -> None:
        nand = self.data / "NAND"
        for entry in list(self.data.iterdir()):
            if entry.name == "Cache" and not game.cold or game.save == "keep" and entry.name in ("NAND", "SaveStates"):
                continue
            system.remove_folder(entry) if entry.is_dir() else entry.unlink()
        if not game.cold and not (self.data / "Cache").exists() and shaders.is_dir():
            shutil.copytree(shaders, self.data / "Cache")
        if game.save == "seed":
            shutil.copytree(seed, nand)
        nand.mkdir(exist_ok=True)
        if game.mod_settings is not None and mod_settings.is_file():
            content = bytearray(mod_settings.read_bytes())
            for index, value in game.mod_settings.items():
                content[MOD_SETTINGS_FIRST + index] = value
            (nand / MOD_SETTINGS).parent.mkdir(parents=True, exist_ok=True)
            (nand / MOD_SETTINGS).write_bytes(content)
        (self.data / "Config.toml").write_text(self.config(game, nand), encoding="utf-8", newline="\n")

    def config(self, game: Game, nand: Path) -> str:
        """Every game gets these settings and no others, so that a result never depends on somebody's own."""
        def line(key: str, value: object) -> str:
            return f"{key} = {json.dumps(value, ensure_ascii=False)}"  # for these values JSON and TOML write the same
        local = {"unlock_all": True, "instant_boxes": True, "defaults_seen": 2, **{k: v for k, v in game.settings.items() if "." not in k}}
        video = {k.removeprefix("video."): v for k, v in game.settings.items() if k.startswith("video.")}
        return "\n".join(["[paths]", *(line(k, v) for k, v in self.build.paths.items()), line("nand_root", nand.as_posix()),
                          "", "[network]", "enabled = false", "", "[discord]", "enabled = false", "", "[audio]", "volume = 0.0",
                          "", "[video]", *(line(k, v) for k, v in video.items()),
                          "", "[local_vs]", *(line(k, v) for k, v in local.items() if v is not None), ""])


# --- A running case

@dataclass
class Running:
    game: Game
    stage: Stage
    process: subprocess.Popen
    logs: tuple[Path, Path]
    started: float
    outcome: Outcome | None = None
    read: list[int] = field(default_factory=lambda: [0, 0])
    next_picture: float = 0


@dataclass
class Result:
    case: dict
    verdict: Verdict
    seconds: float = 0
    logs: tuple[Path, ...] = ()
    again: Verdict | None = None
    began: float = 0  # seconds after the start of the round


class Suite:
    def __init__(self, options: argparse.Namespace, builds: dict[str, Build], values: dict, folder: Path):
        self.options, self.builds, self.values, self.folder = options, builds, values, folder
        self.work: Path = options.work
        self.seed: Path = options.save or self.work / "save"
        self.stages: dict[tuple[str, int], Stage] = {}
        self.taken: set[tuple[str, int]] = set()
        self.no_save: set[str] = set()  # games that were asked for a save and made none
        self.processes: dict[int, subprocess.Popen] = {}
        self.started = time.monotonic()

    def say(self, text: str) -> None:
        minutes, seconds = divmod(int(time.monotonic() - self.started), 60)
        print(f"{minutes:3d}:{seconds:02d}  {text}", flush=True)

    def mod_settings(self, kind: str) -> Path:
        return self.work / f"settings-{kind}.pul"

    def shaders(self, kind: str) -> Path:
        return self.work / f"shaders-{kind}"

    def best_shaders(self, kind: str) -> Path:
        """Its own, else those of another build: most are the same, and a game makes the missing ones."""
        return next((self.shaders(k) for k in (kind, *PROGRAMS) if self.shaders(k).is_dir()), self.shaders(kind))

    def has_save(self) -> bool:
        return any(self.seed.rglob("rksys.dat")) if self.seed.is_dir() else False

    def take_stage(self, kind: str) -> tuple[str, int]:
        number = next(n for n in range(1, 100) if (kind, n) not in self.taken)
        key = (kind, number)
        self.taken.add(key)
        if key not in self.stages:
            self.stages[key] = Stage(self.work / "stages" / f"{kind}-{number}", self.builds[kind])
        return key

    def needed(self, build: Build) -> list[Path]:
        return [self.work, build.program, Path(str(build.paths["dvd_root"]))]

    def launch(self, name: str, game: Game, stage: Stage) -> Running:
        if game.build:
            kind, play = game.build
            stage = Stage(self.work / "stages" / f"{kind}-installed", find_build(kind, play, None, Path(str(stage.build.paths["dvd_root"]))))
        if game.base and stage.build.kind != "base" and "base" in self.builds:
            stage = Stage(self.work / "stages" / "base-save", self.builds["base"])
        if not game.command:
            stage.prepare(game, self.seed, self.mod_settings(stage.build.kind), self.best_shaders(stage.build.kind))
        base = self.folder / (f"{name}.{game.label}" if game.label else name)
        logs = (Path(f"{base}.out.txt"), Path(f"{base}.err.txt"))
        environment = {k: v for k, v in os.environ.items() if not k.upper().startswith(("MKW100_", "MKW_"))}
        environment.update({"WIICOMPILED_NO_FATAL_POPUP": "1", **self.options.environment, **game.environment})
        if game.paths:
            environment.update({"MKW100_TEST_POSITIONS": "1", "MKW100_TEST_POSITIONS_FILE": f"{base}.paths.bin"})
        command, folder = (game.command, self.work) if game.command else ([str(stage.program), *game.arguments], stage.folder)
        process = system.start(command, folder, environment, *logs)
        self.processes[process.pid] = process
        return Running(game, stage, process, logs, time.monotonic())

    def reached(self, running: Running) -> bool:
        """What it was to run until is there: a file that is no longer being written, or something in the new lines of its log."""
        if running.game.until_mod_settings:
            file = running.stage.data / "NAND" / MOD_SETTINGS
            return file.is_file() and file.stat().st_size > MOD_SETTINGS_FIRST and time.time() - file.stat().st_mtime > 2
        for i, log in enumerate(running.logs):
            with log.open("rb") as file:
                file.seek(running.read[i])
                new = file.read()
            new = new[:new.rfind(b"\n") + 1]
            running.read[i] += len(new)
            if new and re.search(running.game.until, new.decode("utf-8", "replace")):
                return True
        return False

    def watch(self, running: Running) -> bool:
        """True once the game has ended, by itself or because it had to."""
        code = running.process.poll()
        seconds = time.monotonic() - running.started
        if code is None and (wish := running.game.pictures) and max(wish["from"], running.next_picture) <= seconds <= wish["to"]:
            system.picture(running.process.pid, Path(str(running.logs[0]).replace(".out.txt", f".{int(seconds):03d}.png")))
            running.next_picture = seconds + wish["every"]
        reached = bool(running.game.until or running.game.until_mod_settings) and self.reached(running)
        late = code is None and not reached and seconds > running.game.minutes * 60 * self.options.patience
        if code is None and not reached and not late:
            return False
        if code is None:
            system.stop(running.process)
        self.processes.pop(running.process.pid, None)
        text = "\n".join(log.read_text(encoding="utf-8", errors="replace") for log in running.logs)
        gone = system.drive_gone(code, *self.needed(running.stage.build))
        saved = not running.game.command and any((running.stage.data / "NAND").rglob("rksys.dat"))
        running.outcome = Outcome(code, seconds, text, late, reached, gone, saved, system.ending(code), running.logs,
                                  Path(str(running.logs[0]).replace(".out.txt", ".paths.bin")) if running.game.paths else None)
        if not gone and not running.game.command:
            self.keep(running)
        return True

    def keep(self, running: Running) -> None:
        """The first shader cache, save and settings file that a game makes serve all later cases."""
        nand, shaders = running.stage.data / "NAND", self.shaders(running.stage.build.kind)
        if running.outcome.code is not None and not shaders.exists() and (running.stage.data / "Cache").is_dir():
            shutil.copytree(running.stage.data / "Cache", shaders)
        if running.game.save == "empty" and not self.options.save and not self.has_save() and any(nand.rglob("rksys.dat")):
            system.remove_folder(self.seed)
            shutil.copytree(nand, self.seed)
        settings = self.mod_settings(running.stage.build.kind)
        if not settings.exists() and running.game.mod_settings is None and (nand / MOD_SETTINGS).is_file():
            shutil.copy2(nand / MOD_SETTINGS, settings)

    # --- The round

    def judge(self, case: dict, verdict: Verdict) -> Verdict:
        """Compares with values.json, and turns a fault that is known into one."""
        if verdict.status == PASSED and case.get("values", True):
            entry = self.values.get(case.get("same_as", case["name"]), {})
            expected = entry.get(system.NAME) or entry.get("all")
            if expected:
                wrong = [f"{key}: {verdict.values.get(key, 'nothing')} instead of {value}" for key, value in expected.items() if verdict.values.get(key) != value]
                if wrong:
                    verdict = Verdict(FAILED, "; ".join(wrong), verdict.values)
            if verdict.status == PASSED and any(key not in (expected or {}) for key in verdict.values):
                verdict = Verdict(NEW, "nothing to compare with on this system", verdict.values)
        if "known_fault" in case:
            if verdict.status == FAILED and not verdict.gone:
                return Verdict(KNOWN, f"{case['known_fault']} ({verdict.why})", verdict.values)
            if case.get("seen_by_eyes"):
                return Verdict(KNOWN, f"{case['known_fault']} (the log cannot show it: look at the game)", verdict.values)
            if verdict.status == PASSED:
                verdict.why = "marked as a known fault, but it is gone: take known_fault out of cases.json"
        if verdict.status in (PASSED, NEW) and "look" in case:
            pictures = sorted(p.name for p in self.folder.glob(f"{case['name']}.*.png"))
            return Verdict(LOOK, f"{case['look']} Pictures: {', '.join(pictures)}", verdict.values) if pictures else Verdict(FAILED, "no picture was taken")
        return verdict

    def why_skipped(self, case: dict) -> str:
        if case["game"] not in self.builds:
            return f"no build of {TITLES[case['game']]} given (--{case['game'].replace('base', 'game')})"
        if case["kind"] == "install":
            if not self.options.install_root or not self.options.item_fever_pack:
                return "takes a quarter of an hour and needs --install-root and --if-pack"
            folder = self.work / "install"
            command = system.install_command(folder, self.options.install_root, self.options.item_fever_pack)
            if not command:
                return "not written for this system yet"
            case["given"] = {"repo": REPO, "folder": folder, "command": command}
        if "pictures" in case and not self.options.pictures:
            return "needs a window on the screen and your eyes: --pictures"
        if "pictures" in case and not system.CAN_TAKE_PICTURES:
            return "pictures of the game are not written for this system yet"
        if (need := case.get("memory_gb", 0)) > (have := system.memory_gb()) > 0:
            return f"needs {need} GB of memory, this computer has {have:.0f}"
        return ""

    def wait_for_others(self) -> None:
        if self.options.beside_others:
            return
        told = False
        while games := system.running_games(set(self.processes)):
            if not told:
                self.say(f"waiting: {', '.join(games)} is running, and it is not one of the suite's")
                told = True
            time.sleep(5)

    def run(self, todo: list[dict], jobs: int, again: bool = False) -> list[Result]:
        """Runs the cases, up to `jobs` games side by side, until the first crash."""
        results: dict[str, Result] = {}
        active: dict[str, dict] = {}
        waiting = []
        for case in todo:
            if why := self.why_skipped(case):
                results[case["name"]] = Result(case, Verdict(SKIPPED, why))
                self.say(f"{SKIPPED:12s} {case['name']}: {why}")
            else:
                waiting.append(case)
        stop = ""
        try:
            while waiting or active:
                while waiting and not stop:
                    case = waiting[0]
                    if case["game"] in self.no_save and not self.has_save() and case["kind"] not in ("first-start", "install"):
                        results[waiting.pop(0)["name"]] = Result(case, Verdict(SKIPPED, kinds.NO_SAVE))
                        self.say(f"{SKIPPED:12s} {case['name']}: {kinds.NO_SAVE}")
                        continue
                    busy = sum(a["weight"] for a in active.values())
                    weight = jobs if case.get("alone") or not self.has_save() else min(jobs, 2 if case["kind"] == "online" else 1)
                    if active and busy + weight > jobs:
                        break
                    self.wait_for_others()
                    waiting.pop(0)
                    if case["kind"] == "install":
                        system.remove_folder(case["given"]["folder"], unlink=True)
                    need_settings = "mod_settings" in case and not self.mod_settings(case["game"]).exists()
                    steps = kinds.steps(case, not self.has_save(), need_settings)
                    entry = {"case": case, "steps": steps, "weight": weight, "stages": [], "games": [], "logs": [], "started": time.monotonic()}
                    active[case["name"]] = entry
                    self.say(f"{'again' if again else 'start':12s} {case['name']}: {case['what']}")
                    entry["verdict"] = self.go_on(entry, None, again)
                for name, entry in list(active.items()):
                    if all(g.outcome for g in entry["games"] if not g.game.helper):
                        for g in entry["games"]:
                            if g.game.helper and g.outcome is None:
                                system.stop(g.process)
                    if entry["verdict"] is None and not all([self.watch(g) for g in entry["games"] if g.outcome is None]):
                        continue
                    verdict = entry["verdict"] or self.go_on(entry, [g.outcome for g in entry["games"]], again)
                    if verdict is None:
                        continue
                    for key in entry["stages"]:
                        self.taken.discard(key)
                    del active[name]
                    if verdict.why == kinds.NO_SAVE:
                        self.no_save.add(entry["case"]["game"])
                    verdict = self.judge(entry["case"], verdict)
                    seconds = time.monotonic() - entry["started"]
                    results[name] = Result(entry["case"], verdict, seconds, tuple(entry["logs"]), began=entry["started"] - self.started)
                    values = "" if verdict.status != NEW else " " + ", ".join(f"{k} {v}" for k, v in verdict.values.items())
                    self.say(f"{verdict.status:12s} {name} ({seconds:.0f} s){': ' + verdict.why if verdict.why else ''}{values}")
                    if verdict.status == FAILED and (verdict.crash or verdict.gone) and not stop:
                        stop = name
                        if active or waiting:
                            self.say("stopping here; what runs now still comes to its end")
                if stop and not active:
                    break
                time.sleep(0.2)
        finally:
            for process in list(self.processes.values()):
                system.stop(process)
            self.processes.clear()
        if stop:
            result = results[stop]
            if not result.verdict.gone and not again:
                self.say(f"{stop} once more, alone")
                result.again = self.run([result.case], 1, again=True)[0].verdict
            for case in waiting:
                results[case["name"]] = Result(case, Verdict(SKIPPED, f"not run, the round stopped at {stop}"))
        return [results[case["name"]] for case in todo]

    def go_on(self, entry: dict, outcomes: list[Outcome] | None, again: bool) -> Verdict | None:
        """Gives the outcomes to the case and starts the games it wants next, or returns its verdict."""
        case = entry["case"]
        try:
            games = next(entry["steps"]) if outcomes is None else entry["steps"].send(outcomes)
        except StopIteration as end:
            return end.value
        try:
            while len(entry["stages"]) < len([game for game in games if not game.helper]):
                entry["stages"].append(self.take_stage(case["game"]))
            name = case["name"] + (".again" if again else "")
            entry["games"] = [self.launch(name, game, self.stages[key]) for game, key in zip(games, entry["stages"] + entry["stages"][:1])]  # a helper comes last
            entry["logs"] += [log for running in entry["games"] for log in running.logs]
            return None
        except OSError as error:
            entry["games"] = []
            gone = system.drive_gone(None, *self.needed(self.builds[case["game"]]))
            return Verdict(FAILED, "drive gone" if gone else f"could not start: {error.strerror or error}", crash=not gone, gone=gone)


# --- The report

class Cleaner:
    """Takes folders and the user's name out of a text that others will read."""

    def __init__(self, known: dict[str, Path | str]):
        pairs = [(str(path), name) for name, path in known.items()]
        self.pairs = sorted({(form, name) for path, name in pairs for form in (path, path.replace("\\", "/"), path.replace("/", "\\"))}, key=lambda p: -len(p[0]))
        try:
            self.user = getpass.getuser()
        except (OSError, KeyError, ImportError):
            self.user = ""

    def __call__(self, text: str) -> str:
        for path, name in self.pairs:
            if len(path) > 3:
                text = re.sub(re.escape(path), lambda _: name, text, flags=re.I)
        text = re.sub(r"\b[A-Za-z]:[\\/](?:[^\\/:*?\"'<>|\r\n]+[\\/])*", "<folder>/", text)
        text = re.sub(r"(?<![\w<>.])/(?:Users|home|Volumes|private|var|opt|mnt|media)/(?:[^/:\"'\r\n]+/)*", "<folder>/", text)
        if len(self.user) > 1:
            text = re.sub(rf"(?<![A-Za-z0-9]){re.escape(self.user)}(?![A-Za-z0-9])", "<user>", text, flags=re.I)
        return text


@functools.cache
def commit() -> str:
    """Asked once at the start: what is committed later is not what ran."""
    try:
        text = subprocess.run(["git", "describe", "--always", "--dirty", "--exclude=*"], cwd=REPO, capture_output=True, text=True, timeout=30).stdout.strip()
        return text or "unknown"
    except (OSError, subprocess.SubprocessError):
        return "unknown"


def clock(seconds: float) -> str:
    return f"{int(seconds) // 3600}:{int(seconds) // 60 % 60:02d}:{int(seconds) % 60:02d}"


def report(results: list[Result], builds: dict[str, Build], title: str, seconds: float, clean: Cleaner) -> str:
    """Markdown for a pull request."""
    def cell(text: str) -> str:
        return clean(text).replace("|", "\\|").replace("\n", " ")
    counts = {status: [r for r in results if r.verdict.status == status] for status in (PASSED, FAILED, NEW, LOOK, KNOWN, SKIPPED)}
    release = (REPO / "VERSION.txt").read_text(encoding="utf-8").strip() if (REPO / "VERSION.txt").is_file() else "?"
    lines = [f"### Test suite, {title}: {'FAILED' if counts[FAILED] else 'nothing failed'}", ""]
    lines.append(", ".join(f"{len(rows)} {status}" for status, rows in counts.items() if rows) + f", in {seconds / 60:.0f} minutes." if results else "No cases.")
    lines += ["", f"- Cases and values: version {release}, commit {commit()}"]
    lines += [f"- {TITLES[b.kind][0].upper() + TITLES[b.kind][1:]}: {cell(b.version) or 'no version.txt'}, program {b.digest}" for b in builds.values()]
    lines += [f"- Computer: {system.computer()}"]
    if counts[FAILED]:
        lines += ["", "**Failed**", "", "| Case | What | Why |", "|---|---|---|"]
        for r in counts[FAILED]:
            why = cell(r.verdict.why)
            if r.again:
                why += "<br>Once more, alone: " + (f"{r.again.status}, {cell(r.again.why)}" if r.again.status == FAILED else f"it did not happen again ({r.again.status})")
            lines.append(f"| {r.case['name']} | {cell(r.case['what'])} | {why} |")
    for status, heading in ((NEW, "New values (nothing to compare with, so not proven right)"), (LOOK, "Please look"), (KNOWN, "Known faults"), (SKIPPED, "Skipped")):
        if counts[status]:
            lines += ["", f"**{heading}**", ""]
            if status == NEW:
                lines += [f"- {r.case['name']}: " + ", ".join(f"{k} `{v}`" for k, v in r.verdict.values.items()) for r in counts[status]]
            else:
                groups: dict[str, list[str]] = {}
                for r in counts[status]:
                    groups.setdefault(r.verdict.why, []).append(r.case["name"])
                lines += [f"- {', '.join(names)}: {cell(why)}" for why, names in groups.items()]
    if counts[PASSED]:
        lines += ["", f"<details><summary>Passed ({len(counts[PASSED])})</summary>", ""]
        lines += [f"- {r.case['name']}, {r.seconds:.0f} s: {cell(r.case['what'])}" + (f" ({cell(r.verdict.why)})" if r.verdict.why else "") for r in counts[PASSED]]
        lines += ["", "</details>"]
    parts: dict[str, list[Result]] = {}
    for r in results:
        if r.seconds:
            parts.setdefault(r.case.get("part", r.case["name"]), []).append(r)
    if parts:
        lines += ["", "<details><summary>How long each part took</summary>", "", "| Part | Cases | From the first start to the last end | All games together | Longest |", "|---|---|---|---|---|"]
        for name, rows in parts.items():
            longest = max(rows, key=lambda r: r.seconds)
            lines.append(f"| {name} | {len(rows)} | {clock(max(r.began + r.seconds for r in rows) - min(r.began for r in rows))} | {clock(sum(r.seconds for r in rows))}"
                         f" | {clock(longest.seconds)}{' ' + longest.case['name'] if len(rows) > 1 else ''} |")
        lines += ["", "</details>"]
    for r in counts[FAILED]:
        for log in r.logs[-2:] if r.case["kind"] != "online" else r.logs:
            tail = last_lines(log)
            if tail:
                lines += ["", f"<details><summary>{r.case['name']}: last lines of {log.name}</summary>", "", "```", *(clean(line)[:300] for line in tail), "```", "", "</details>"]
    return "\n".join(lines) + "\n"


def last_lines(log: Path) -> list[str]:
    """The end of a log, and before it the first error with what follows, when that is further up."""
    try:
        lines = [line for line in log.read_text(encoding="utf-8", errors="replace").replace("`", "'").splitlines() if "lag at race frame" not in line]
        cut = max(0, len(lines) - LOG_LINES)
        wrong = next((i for i, line in enumerate(lines[:cut]) if kinds.BAD.search(line)), None)
        return lines[cut:] if wrong is None else [*lines[wrong:min(wrong + 6, cut)], "...", *lines[cut:]]
    except OSError:
        return []


# --- The cases

def load_cases() -> list[dict]:
    """cases.json, with an entry for many tracks spread out into one case for each."""
    book = json.loads(CASES.read_text(encoding="utf-8"))
    tracks = {int(k, 16): name for k, name in book["tracks"].items()}
    found = []
    for entry in book["cases"]:
        chosen = entry.get("on_tracks")
        if chosen is None:
            number = int(entry.get("course", "0x08"), 16)
            found.append({**book["defaults"], **entry, "what": entry["what"].replace("{track}", f"0x{number:02X} {tracks[number]}")})
            continue
        for number in (range(0x20) if chosen == "all" else [int(t, 16) for t in chosen]):
            special = entry.get("special", {}).get(f"0x{number:02X}", {})
            found.append({**book["defaults"], **entry, **special, "name": f"{entry['name']}-{number:02x}", "part": entry["name"], "course": f"0x{number:02X}",
                          "what": entry["what"].replace("{track}", f"0x{number:02X} {tracks[number]}")})
    for case in found:
        case["env"] = {**book["defaults"].get("env", {}), **case.get("env", {})}
        case["env"] = {k: v for k, v in case["env"].items() if v != ""}
    return found


def save_values(results: list[Result], values: dict) -> int:
    """Writes new values into values.json for this system. Values that are there already stay."""
    fresh = [r for r in results if r.verdict.status == NEW and "same_as" not in r.case]
    for r in fresh:
        values.setdefault(r.case["name"], {}).setdefault(system.NAME, {}).update(r.verdict.values)
    if fresh:
        VALUES.write_text("{\n" + ",\n".join(f" {json.dumps(k)}: {json.dumps(v)}" for k, v in values.items()) + "\n}\n", encoding="utf-8", newline="\n")
    return len(fresh)


def options_of(arguments: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("round", nargs="?", choices=("quick", "full"), help="which cases (default: quick)")
    parser.add_argument("--list", action="store_true", help="show the cases and run nothing")
    parser.add_argument("--only", nargs="+", metavar="CASE", help="only these; lap-1000-* takes all that begin so")
    parser.add_argument("--game", type=Path, help="the base game (default: play in this checkout, on a Mac build-macos)")
    parser.add_argument("--files", type=Path, help="the play folder with the other files, when --game is only the program")
    parser.add_argument("--rr", type=Path, help="Retro Rewind")
    parser.add_argument("--rr-files", type=Path, help="as --files, for --rr")
    parser.add_argument("--if", type=Path, dest="item_fever", help="Item Fever")
    parser.add_argument("--rr-if", type=Path, dest="rr_if", help="Retro Rewind with Item Fever's items")
    parser.add_argument("--data", type=Path, help="the folder with the files of your own disc")
    parser.add_argument("--save", type=Path, help="a folder with a save (shared2, title, tmp) to start from; only copied. Default: the game makes one")
    parser.add_argument("--jobs", type=int, help="games side by side (default: 2, with less than 12 GB of memory 1)")
    parser.add_argument("--beside-others", action="store_true", help="do not wait for other games on this computer to end")
    parser.add_argument("--patience", type=float, default=1.0, help="makes every time limit so many times longer, for a slow computer")
    parser.add_argument("--work", type=Path, default=REPO / "build-tests", help="the suite's own folder")
    parser.add_argument("--install-root", type=Path, help="the WiiCompiled folder, for the case that installs everything anew")
    parser.add_argument("--if-pack", type=Path, dest="item_fever_pack", help="the unzipped Item Fever download, for the same case")
    parser.add_argument("--pictures", action="store_true", help="also the cases that open the game's window and take pictures for you to look at")
    parser.add_argument("--set", nargs="+", default=[], metavar="NAME=VALUE", dest="variables", help="test switches for every game, e.g. MKW100_TEST_KART_THREADS=1")
    parser.add_argument("--save-values", action="store_true", help="write new values into values.json for this system")
    options = parser.parse_args(arguments)
    if options.round and options.only:
        parser.error("either a round or --only")
    options.environment = dict(pair.split("=", 1) for pair in options.variables if "=" in pair)
    options.work = options.work.expanduser().resolve()
    options.save = options.save.expanduser().resolve() if options.save else None
    return options


def choose(cases: list[dict], options: argparse.Namespace) -> list[dict]:
    if not options.only:
        return [case for case in cases if (options.round or "quick") in case["rounds"]]
    chosen = []
    for wish in options.only:
        found = [c for c in cases if c["name"] == wish or wish.endswith("*") and c["name"].startswith(wish[:-1])]
        if not found:
            raise SystemExit(f"no case {wish}; --list shows them all")
        chosen += [c for c in found if c not in chosen]
    return chosen


def main(arguments: list[str] | None = None) -> int:
    options = options_of(sys.argv[1:] if arguments is None else arguments)
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="replace")
    cases = load_cases()
    if options.list:
        for case in cases:
            print(f"{case['name']:22s} {'+'.join(case['rounds']):11s} {case['game']:6s} {case.get('about', 0):5d} s  {case['what']}")
        for name in ("quick", "full"):
            print(f"{name}: {len([c for c in cases if name in c['rounds']])} cases")
        return 0
    todo = choose(cases, options)
    jobs = options.jobs or (2 if system.memory_gb() >= 12 else 1)
    # On a Mac the command in INSTALL.md leaves the plain program in native-build-macos-arm64, docs/building-macos.md in build-macos.
    usual = (REPO / "play", REPO / "build-macos", *sorted(REPO.glob("native-build-macos-*")))
    default = options.game or next((p for p in usual if system.program_in(p, PROGRAMS["base"])), None)
    wanted = {"base": (default, options.files), "rr": (options.rr, options.rr_files), "if": (options.item_fever, None), "rr-if": (options.rr_if, None)}
    try:
        builds = {kind: find_build(kind, given, files, options.data) for kind, (given, files) in wanted.items() if given}
        if not builds:
            raise SystemExit("no game found: give one with --game")
    except SystemExit as error:
        print(error, file=sys.stderr)
        return 2
    options.work.mkdir(parents=True, exist_ok=True)
    lock = system.lock(options.work / "running")
    if not lock:
        print(f"another test suite is running in {options.work}; wait for it, or give this one a folder of its own with --work", file=sys.stderr)
        return 2
    title = "only " + ", ".join(options.only) if options.only else f"{options.round or 'quick'} round"
    folder = options.work / "runs" / time.strftime("%Y-%m-%d-%H%M%S")
    folder.mkdir(parents=True)
    values = json.loads(VALUES.read_text(encoding="utf-8")) if VALUES.is_file() else {}
    suite = Suite(options, builds, values, folder)
    commit()
    suite.say(f"{title}: {len(todo)} cases, {jobs} at a time")
    try:
        results = suite.run(todo, jobs)
    except KeyboardInterrupt:
        print("stopped by you; its games are closed")
        return 2
    clean = Cleaner({"<test folder>": options.work, "<game files>": str(next(iter(builds.values())).paths["dvd_root"]), "<checkout>": REPO, "<home>": Path.home(),
                     **{f"<{kind} build>": b.program.parent for kind, b in builds.items()}})
    text = report(results, builds, title, time.monotonic() - suite.started, clean)
    print("\n" + text)
    try:
        (folder / "report.md").write_text(text, encoding="utf-8", newline="\n")
        print(f"The report: {folder / 'report.md'}")
    except OSError:
        print("The report could not be written: the drive is gone.")
    if options.save_values and (count := save_values(results, values)):
        print(f"{count} new values are in {VALUES.name} now, for {system.NAME}.")
    if any(r.verdict.gone for r in results):
        return 3
    return 1 if any(r.verdict.status == FAILED for r in results) else 0


if __name__ == "__main__":
    sys.exit(main())
