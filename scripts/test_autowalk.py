#!/usr/bin/env python3
"""Run JSON autowalk routes in separate, disposable OpenMW profiles."""

import argparse
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
DEFAULT_ENGINE = ROOT / "MSVC2022_64" / "RelWithDebInfo" / "openmw.exe"


def number(value):
    return type(value) in (int, float) and math.isfinite(value)


def read_route(path):
    route = json.loads(path.read_text(encoding="utf-8-sig"))
    required = {"cell", "start", "kind", "target"}
    if not isinstance(route, dict) or not required <= route.keys():
        raise ValueError(f"{path}: expected cell, start, kind and target")
    optional = {"timeout", "record", "tolerance", "expect", "crossings", "doorExit", "measureReturn"}
    extra = route.keys() - required - optional
    if extra:
        raise ValueError(f"{path}: unknown fields {sorted(extra)}")
    if not isinstance(route["cell"], str) or not route["cell"].strip() or "\0" in route["cell"]:
        raise ValueError(f"{path}: expected a start cell name or exterior grid coordinates")
    if route["kind"] not in ("door", "object", "point", "nearby", "map", "road", "activate", "talk", "toggle"):
        raise ValueError(f"{path}: kind must be door, object, point, nearby, map, road, activate, talk or toggle")
    if "doorExit" in route and (type(route["doorExit"]) is not bool or route["kind"] != "door"):
        raise ValueError(f"{path}: doorExit must be a boolean on a door route")
    if "measureReturn" in route and (type(route["measureReturn"]) is not bool
                                     or route["kind"] not in ("object", "door")):
        raise ValueError(f"{path}: measureReturn must be a boolean on an object or door route")
    choices = route.get("crossings", [])
    actions = ("delay", "confirm", "cancel", "move", "repeat", "reselect", "advance", "hud", "map-hud", "map-cancel",
               "interrupt", "direct", "long-delay", "walk-around")
    if not isinstance(choices, list) or any(c not in actions for c in choices):
        raise ValueError(f"{path}: expected a list of crossing actions ({', '.join(actions)})")
    outcomes = ("pass", "blocked", "out-of-reach") if route["kind"] == "activate" else (
        "pass", "unreachable", "safe-stop", "confirmation-required", "cancelled", "death", "stopped")
    if route["kind"] == "object":
        outcomes += ("in-place",)
    if route.get("expect", "pass") not in outcomes:
        raise ValueError(f"{path}: expect must be one of {', '.join(outcomes)}")
    if "record" in route and (route["kind"] in ("point", "nearby", "map", "road") or not isinstance(route["record"], str)
                              or not route["record"].strip()):
        raise ValueError(f"{path}: record must be a nonempty door or object ID")
    for key in ("start", "target"):
        xyz = route[key]
        if not isinstance(xyz, list) or len(xyz) != 3 or not all(number(v) and abs(v) <= 1e8 for v in xyz):
            raise ValueError(f"{path}: {key} must be [x, y, z] in world units")
    if route["kind"] == "road" and any(v % 512 != 256 for v in route["target"][:2]):
        raise ValueError(f"{path}: road target must be a tile centre")
    for key, limit in (("timeout", 3600), ("tolerance", 8192)):
        if key in route and not (number(route[key]) and 0 < route[key] <= limit):
            raise ValueError(f"{path}: {key} must be positive and at most {limit}")
    return route


def prompt_change(rows):
    """What first changed while a crossing or combat decision was announced?"""
    start = None
    for row in rows:
        if row.get("prompt") != "1":
            start = None
            continue
        if any(float(row.get(key) or 0) for key in ("jump", "forward", "side", "turn")):
            return "input"
        if start is None:
            start = row
            continue
        # The last physics update can move the character before the
        # announcement. Only compare samples inside the same pause.
        if sum((float(row[k]) - float(start[k])) ** 2 for k in ("x", "y", "z")) > 0.02 ** 2:
            return "position"
        for key in ("health", "fatigue", "breath"):
            if row.get(key) != start.get(key):
                return key
    return ""


def run_route(engine, profile, route, visible, *, config="", settings="", fps_limit=60, replay=None):
    profile.mkdir()
    (profile / "route.json").write_text(json.dumps(route, indent=2), encoding="utf-8")
    (profile / "openmw.cfg").write_text(config, encoding="utf-8")
    (profile / "settings.cfg").write_text(
        f"[Video]\nwindow mode = 2\nresolution x = 800\nresolution y = 600\nframerate limit = {fps_limit}\n" + settings,
        encoding="utf-8",
    )
    command = [engine, "--config", profile, "--user-data", profile, "--no-sound", "--no-grab",
               "--skip-menu", f'--start={route["cell"]}']
    if replay:
        copy = profile / "replay.omwsave"
        shutil.copyfile(replay, copy)
        command.extend(["--load-savegame", copy])
    startup = None
    if os.name == "nt" and not visible:
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = subprocess.SW_HIDE
    try:
        with (profile / "process.log").open("wb") as output:
            process = subprocess.run(
                command, cwd=engine.parent, env={**os.environ, "OPENMW_AUTOWALK_TEST": "1"},
                startupinfo=startup, stdout=output, stderr=subprocess.STDOUT,
                timeout=90 + 2 * route.get("timeout", 60),
            )
    except subprocess.TimeoutExpired:
        return "process-timeout", None, None
    result = profile / "result.txt"
    status, seconds = "missing-result", None
    if result.is_file() and (profile / "trace.csv").is_file():
        fields = result.read_text(encoding="utf-8").split()
        try:
            status, elapsed = fields
            seconds = float(elapsed)
            if not math.isfinite(seconds) or seconds < 0:
                raise ValueError
            if route.get("expect") == "in-place" and status == "pass" and seconds == 0:
                status = "in-place"
        except ValueError:
            status, seconds = "invalid-result", None
    return status, seconds, process.returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("routes", nargs="+", type=Path, help="one JSON file per route")
    parser.add_argument("--engine", type=Path, default=DEFAULT_ENGINE)
    parser.add_argument("--output", type=Path, default=ROOT / "build-autowalk")
    parser.add_argument("--visible", action="store_true", help="show the game window on Windows")
    parser.add_argument("--repeat", type=int, default=1)
    parser.add_argument("--replay", type=Path, help="start at the saved position in an isolated copy of this save")
    args = parser.parse_args()
    engine = args.engine.resolve()
    if args.replay and (not args.replay.is_file() or args.replay.suffix.lower() != ".omwsave"):
        parser.error("--replay requires an existing .omwsave file")
    if not engine.is_file() or args.repeat < 1:
        parser.error("supply an existing --engine and a positive --repeat count")
    try:
        routes = [(path, read_route(path)) for path in args.routes]
    except (OSError, ValueError, OverflowError) as error:
        parser.error(str(error))

    args.output.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix="run-", dir=args.output.resolve()))
    print(f"Results in {root}", flush=True)
    results = []
    for path, route in routes:
        for attempt in range(1, args.repeat + 1):
            profile = root / f"{len(results) + 1:03}-{path.stem}"
            status, seconds, code = run_route(engine, profile, route, args.visible, replay=args.replay)
            expected = route.get("expect", "pass")
            results.append(dict(route=str(path), attempt=attempt, profile=profile.name,
                                status=status, expected=expected, seconds=seconds, engine_exit=code))
            (root / "summary.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
            duration = "" if seconds is None else f" ({seconds:.2f}s)"
            failure = f" ENGINE FAILED (exit {code})" if code else ""
            if status != expected:
                failure += f" EXPECTED {expected}"
            print(f"{profile.name} {status}{duration}{failure}", flush=True)
    return int(any(row["status"] != row["expected"] or row["engine_exit"] != 0 for row in results))


if __name__ == "__main__":
    raise SystemExit(main())
