"""Run matched collision tests in fresh OpenMW profiles."""
import argparse
import csv
import json
import math
from pathlib import Path
import re
import statistics
import sys
import tempfile

BASE = Path(__file__).resolve().parent
sys.path.insert(0, str(BASE.parents[1]))
from test_autowalk import DEFAULT_ENGINE, ROOT, read_route, run_route

CONFIGS = ("off0", "off1", "off2", "on0", "on1", "on2")
HEADINGS = {
    "andrano-skull": math.pi / 2,
    "andrano-exit": 0,
    "andrano-west": -math.pi / 2,
    "andrano-lower": math.pi / 2,
    "andrano-altar": 0,
    "andrano-altar-return": math.pi,
    "andrano-pit": -2.35,
    "andrano-pit-return": 0,
    "andrano-chapel": math.pi / 2,
    "andrano-ashes": -math.pi / 2,
    "andrano-corner": 1.8,
    "samarys-chest": math.pi / 2,
    "samarys-exit": -math.pi / 2,
    "thalas-shield": math.pi,
    "thalas-return": 0,
    "alas-gap": 0,
    "alas-gap-return": math.pi,
    "dralas-gap": math.pi / 2,
    "dralas-gap-return": -math.pi / 2,
    "addamasartus-key": 0,
    "addamasartus-exit": 2.5,
    "pelagiad-up": -math.pi / 2,
    "pelagiad-down": -math.pi / 2,
    "lighthouse-up": -0.5,
    "lighthouse-down": 0,
    "balmora-east": math.pi / 2,
    "balmora-west": -math.pi / 2,
    "pelagiad-road": 0.39,
    "andrano-road": -2.75,
}
# The optional controls in mw19/ use the same character but are outside the 29-route comparison.
HALL = {"arkngthand-descent": math.pi, "arkngthand-climb": -3.0137, "arkngthand-return": 0}
GALLERY = {"andrano-archer": -2.35, "andrano-shrine": 0}
DOOR_RETURNS = {
    "andrano-ashes-return": math.pi,
    "andrano-lower-return": math.pi,
    "andrano-lower-skull": math.pi,
    "andrano-lower-west": math.pi,
    "andrano-chapel-return": math.pi / 2,
    "andrano-chapel-skull": math.pi / 2,
}
RUIN = {"mzahnch-up": 0, "mzahnch-down": math.pi}
STAIRS = {"lighthouse-stand": math.pi, "pelagiad-last": 2.0063}
BANK = dict.fromkeys(("bank-entrance-renee", "bank-renee-exit", "bank-entrance-accius",
                      "bank-entrance-marlena", "bank-locked-cell", "bank-activate-above"), 0)
LOWER_CASES = {"andrano-lower", "andrano-lower-return", "andrano-lower-skull", "andrano-lower-west"}
DOOR_CASES = {
    "bar": {"bank-entrance-renee", "bank-renee-exit"},
    "chapel": {"andrano-chapel", "andrano-chapel-return", "andrano-chapel-skull"},
    "lower": LOWER_CASES,
    "junction": {*LOWER_CASES, "andrano-skull", "andrano-exit"},
    "skull": {"andrano-skull", "andrano-corner", "andrano-exit", "andrano-chapel-skull", "andrano-lower-skull"},
}
PIT_CASES = {"andrano-pit", "andrano-pit-return", *GALLERY}
# Keep the same bodies in each cleared dungeon. Their presence can affect navigation mesh generation.
DEFEATED = {
    "Andrano Ancestral Tomb": [
        "ancestor_ghost", "bonewalker", "bonewalker_weak", "skeleton",
        "skeleton archer", "skeleton archer", "skeleton_weak", "skeleton_weak",
    ],
    "Samarys Ancestral Tomb": ["ancestor_ghost", "skeleton archer"],
    "Thalas Ancestral Tomb": ["ancestor_ghost", "skeleton archer", "skeleton archer"],
    "Alas Ancestral Tomb": ["atronach_flame", "atronach_storm", "clannfear", "hunger", "ogrim"],
    "Dralas Ancestral Tomb": ["ancestor_ghost", "bonelord"],
    "Addamasartus": ["melar baram", "mulvisie othril", "rat", "tanisie verethi"],
    "Arkngthand, Hall of Centrifuge": ["cristus lync", "frink ruuz", "surus velvus"],
    "Mzahnch": ["centurion_spider"] * 5,
}


def fixture(root, name, heading, *, walk=False, open_doors=None, monitor=False, view=None):
    data = root / "fixtures" / name
    scripts = data / "scripts" / "collision"
    scripts.mkdir(exist_ok=True, parents=True)
    manifest = []
    actors = "NPC,CREATURE" if name.startswith("addamasartus-") else "CREATURE"
    if name in HALL:
        actors = "NPC"
    files = [("GLOBAL", "setup.lua"), ("PLAYER", "controls.lua"), (actors, "cleared.lua")]
    if monitor:
        files.append(("PLAYER", "safety.lua"))
    if open_doors:
        files.append(("GLOBAL", "opendoors.lua"))
    if view:
        files.append(("PLAYER", "viewtest.lua"))
    for kind, file in files:
        source = (BASE / file).read_text(encoding="utf-8")
        if file == "controls.lua":
            source = f"local heading = {heading}\nlocal alwaysRun = {str(not walk).lower()}\n" + source
        if file == "viewtest.lua":
            source = f"local viewTest = '{view}'\n" + source
        if file == "opendoors.lua":
            source = f"local doorSetup = '{open_doors}'\n" + source
        (scripts / file).write_text(source, encoding="utf-8")
        manifest.append(f"{kind}: scripts/collision/{file}\n")
    (data / "collision.omwscripts").write_text("".join(manifest), encoding="utf-8")
    return data


def options(data, variant, mod):
    config = f'data="{data.as_posix()}"\ncontent=collision.omwscripts\n'
    if data.name.startswith(("samarys-", "thalas-", "alas-", "dralas-", "addamasartus-", "mzahnch-")):
        # Use the same initial world seed in cells with leveled creatures.
        config += "random-seed=19\n"
    if variant.startswith("on"):
        config += f'data="{mod.resolve().as_posix()}"\n'
    settings = f"[Game]\nactor collision shape type = {variant[-1]}\n[General]\npreferred locales = en\n"
    return config, settings


def mesh_directory(path):
    if path is None:
        raise ValueError("supply --mod for Jammings Off, or select only off0, off1 and off2")
    for candidate in (path, path / "Jammings off(v1.1)" / "ver1.0(only_Xnif_files)" / "Data Files"):
        if all((candidate / "Meshes" / name).is_file() for name in ("base_anim.nif", "xbase_anim.nif")):
            return candidate.resolve()
    raise ValueError(f"{path}: expected JammingsOff or its mesh-only Data Files directory")


def check_setup(log, variant, route, mod, walk, open_doors, view=None):
    """Catch missing overrides, including an inherited collision mod in a nominal stock run."""
    if re.search(r"(?:error|exception|stack traceback).*scripts/collision/|"
                 r"scripts/collision/.*(?:error|exception)|failed to (?:load|run).*collision", log, re.I):
        return "collision fixture script failed"
    running = str(not walk).lower()
    if f"Collision alwaysRun\t{running}\trun\t{running}" not in log or not re.search(
        r"Collision weight\s+244\.3(?:00\d*)?\s+capacity\s+330\s+speed\s+339\.168\d*\s+fatigue\s+200\b", log
    ):
        return "missing movement fixture"
    sizes = re.search(r"Collision mesh bytes\s+(\d+)\s+(\d+)", log)
    expected = (2727121, 41499)
    modded = variant.startswith("on")
    if modded:
        expected = tuple((mod / "Meshes" / name).stat().st_size for name in ("base_anim.nif", "xbase_anim.nif"))
    if not sizes or tuple(map(int, sizes.groups())) != expected:
        return "unexpected base animation mesh sizes"
    nav = re.search(r"Collision nav\s+\d+\s+missing\s+\w+\s+shape\s+(\d+)\s+\(([^)]*)\)", log)
    # Exterior pathfinding uses the configured default agent even with a smaller body.
    smaller = modded and route["cell"] not in ("Balmora", "Pelagiad")
    shape = 1 if smaller else int(variant[-1])
    half = (22, 22, 65) if smaller else (29.28, 28.48, 66.5)
    if not nav or int(nav[1]) != shape or math.dist(tuple(map(float, nav[2].split(","))), half) > .001:
        return "unexpected pathfinding bounds"
    corpses = re.findall(r"Collision corpse\t([^\t]+)\ttrue\ttrue", log)
    cell = route["cell"]
    if sorted(name.lower() for name in corpses) != DEFEATED.get(cell, []):
        return f"unexpected defeated actors in {cell}"
    if open_doors and log.count(f"Collision open {open_doors} door\t") != (2 if open_doors == "pit" else 1):
        return f"unexpected {open_doors} door position"
    if view:
        modes = re.findall(r"Collision view\t[\d.]+\t([^\t]+)\t(\w+)", log)
        if not modes or f"Collision camera setup\t{view}\t" not in log:
            return "camera log missing"
        if view != "observe":
            expected_modes = ["first", "third", "first"] if view == "cycle" else ["first"]
            if modes != [(mode, "false") for mode in expected_modes]:
                return "unexpected camera change or idle camera enabled"
    return ""


def check_start(log, route, heading):
    """Health sets the catch threshold. Facing can change the first turn and jumping behavior."""
    ready = re.search(r"Collision safety ready\s+([-\d.]+)\s+([-\d.]+)\s+([-+\d.eE]+)", log)
    if not ready:
        return "missing movement safety checks"
    health, height, yaw = map(float, ready.groups())
    if abs(health - 51.273) > 0.02 or abs(height - route["start"][2]) > 64:
        return "unexpected initial health or height"
    if abs(math.remainder(yaw - heading, math.tau)) > 0.025:
        return "unexpected initial heading"
    return ""


def write_comparison(root, results):
    """Keep the success rate and the route through a pillar gap separate."""
    groups = {}
    for row in results:
        groups.setdefault((row["route"], row["config"]), []).append(row)
    with (root / "comparison.csv").open("w", newline="", encoding="utf-8") as file:
        writer = csv.writer(file)
        writer.writerow(["route", "config", "always_run", "open_doors", "fps_limit", "view", "passes", "attempts",
                         "median_pass_seconds", "via_gap", "via_detour", "missing_navmesh", "fall_arrests",
                         "hazard_arrests", "large_drops", "health_losses", "swims", "missed_bridge", "setup_errors",
                         "median_update_hz"])
        for (route, config), group in groups.items():
            passed = [r for r in group if r["passed"]]
            median = statistics.median(r["seconds"] for r in passed) if passed else ""
            crossings = [r["pillar_crossing"] for r in passed]
            rates = [r["update_hz"] for r in group if r["update_hz"] is not None]
            writer.writerow([
                route, config, group[0]["always_run"], group[0]["open_doors"], group[0]["fps_limit"],
                group[0]["view"], len(passed), len(group), median,
                crossings.count("gap"), crossings.count("detour"), sum(r["nav_missing"] for r in group),
                sum(r["fall_arrests"] for r in group), sum(r["hazard_arrests"] for r in group),
                sum(r["large_drop"] for r in group), sum(r["lost_health"] for r in group),
                sum(r["swimming"] for r in group), sum(r["missed_bridge"] for r in group),
                sum(bool(r["setup_error"]) for r in group), statistics.median(rates) if rates else "",
            ])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mod", type=Path, help="JammingsOff package root or the mesh-only Data Files directory")
    parser.add_argument("--engine", type=Path, default=DEFAULT_ENGINE)
    parser.add_argument("--output", type=Path, default=ROOT / "build-autowalk")
    headings = {**HEADINGS, **HALL, **GALLERY, **DOOR_RETURNS, **RUIN, **STAIRS, **BANK}
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument("--cases", nargs="+", choices=headings, metavar="NAME", default=list(HEADINGS),
                           help="route names (defaults to the 29 comparison routes)")
    selection.add_argument("--expanded", action="store_const", const=[*HEADINGS, *DOOR_RETURNS], dest="cases",
                           help="run all 35 comparison routes, including six more trips from inside Andrano")
    parser.add_argument("--configs", nargs="+", choices=CONFIGS, default=CONFIGS,
                        help="off uses stock meshes, on uses Jammings Off, digit selects shape 0, 1 or 2")
    parser.add_argument("--repeat", type=int, default=1)
    parser.add_argument("--fps-limit", type=int, default=60, help="frame rate cap in test profiles (default 60)")
    parser.add_argument("--view", choices=("observe", "first", "cycle"),
                        help="record views, stay in first person or briefly switch to third person before starting")
    parser.add_argument("--walk", action="store_true", help="disable always-run for a separate walking-speed test")
    doors = parser.add_mutually_exclusive_group()
    doors.add_argument("--open-pit", action="store_const", const="pit", dest="open_doors",
                       help="open both doors before the Andrano pit routes")
    doors.add_argument("--open-door", choices=DOOR_CASES, dest="open_doors",
                       help="open one selected door during setup")
    parser.add_argument("--visible", action="store_true", help="show the game window on Windows")
    args = parser.parse_args()
    engine = args.engine.resolve()
    if not engine.is_file() or args.repeat < 1:
        parser.error("supply an existing --engine and a positive --repeat count")
    if args.fps_limit < 1:
        parser.error("--fps-limit must be positive")
    if len(set(args.cases)) != len(args.cases) or len(set(args.configs)) != len(args.configs):
        parser.error("list each case and configuration once, use --repeat for additional attempts")
    if args.open_doors:
        supported = PIT_CASES if args.open_doors == "pit" else DOOR_CASES[args.open_doors]
        if not set(args.cases) <= supported:
            parser.error(f"{args.open_doors} door setup requires only these cases: {', '.join(sorted(supported))}")
    try:
        mod = mesh_directory(args.mod) if any(v.startswith("on") for v in args.configs) else None
        routes = {}
        for name in args.cases:
            directory = BASE / "routes" if name in HEADINGS else BASE.parent / "mw19"
            if name in BANK and name != "bank-renee-exit":
                directory = BASE.parent
            routes[name] = read_route(directory / f"{name}.json")
    except (OSError, ValueError, OverflowError) as error:
        parser.error(str(error))

    args.output.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix="collision-", dir=args.output.resolve()))
    print(f"Results in {root}", flush=True)
    fixtures = {
        name: fixture(root, name, headings[name], walk=args.walk, open_doors=args.open_doors,
                      monitor=True, view=args.view)
        for name in routes
    }
    results = []
    for attempt in range(1, args.repeat + 1):
        for name, route in routes.items():
            if args.walk:
                route = dict(route, timeout=2 * route.get("timeout", 60))
            for variant in args.configs:
                profile = root / f"{len(results) + 1:03}-{variant}-{name}"
                config, settings = options(fixtures[name], variant, mod)
                status, elapsed, code = run_route(
                    engine, profile, route, args.visible, config=config, settings=settings, fps_limit=args.fps_limit
                )
                log_file = profile / "openmw.log"
                log = log_file.read_text(encoding="utf-8", errors="replace") if log_file.is_file() else ""
                if code != 0 or "Quitting peacefully." not in log or status in (
                    "process-timeout", "missing-result", "invalid-result", "start-drift", "missing-target",
                    "ambiguous-target",
                ):
                    problem = f"engine or placement failure (exit {code})"
                else:
                    problem = check_setup(log, variant, route, mod, args.walk, args.open_doors, args.view)
                    if not problem:
                        problem = check_start(log, route, headings[name])
                missing = bool(re.search(r"Collision nav\s+\d+\s+missing\s+true", log))
                catches = log.count("autowalk fall-arrest: caught")
                hazards = log.count("autowalk hazard-arrest: caught")
                drop = "Collision large drop" in log
                hurt = "Collision lost health" in log
                wet = "Collision swimming" in log
                missed = name.startswith("balmora-") and "Collision bridge deck" not in log
                samples = re.findall(r"Collision updates\s+(\d+)\s+([\d.]+)", log)
                rate = round(int(samples[-1][0]) / float(samples[-1][1]), 2) if samples else None
                crossing = re.search(r"Collision pillar crossing\s+(gap|above|detour)\b", log)
                passage = None
                if name.startswith(("alas-gap", "dralas-gap")):
                    passage = crossing[1] if crossing else "not crossed"
                    if status == "pass" and not crossing and not problem:
                        problem = "no pillar crossing recorded"
                expected = route.get("expect", "pass")
                passed = status == expected and not (problem or catches or hazards or drop or hurt or wet or missed)
                results.append(dict(route=name, config=variant, attempt=attempt, profile=profile.name,
                                    status=status, expected=expected, passed=passed, seconds=elapsed,
                                    engine_exit=code, always_run=not args.walk, open_doors=args.open_doors or "none",
                                    fps_limit=args.fps_limit, update_hz=rate, view=args.view or "default",
                                    setup_error=problem, nav_missing=missing, fall_arrests=catches,
                                    hazard_arrests=hazards, pillar_crossing=passage,
                                    large_drop=drop, lost_health=hurt, swimming=wet, missed_bridge=missed))
                (root / "summary.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
                duration = "" if elapsed is None else f" ({elapsed:.2f}s)"
                warning = " missing navigation mesh" if missing else ""
                if passage:
                    warning += f" ({passage})"
                if catches:
                    warning += f" fall arrest x{catches}"
                if hazards:
                    warning += f" hazard arrest x{hazards}"
                if drop:
                    warning += " large drop"
                if hurt:
                    warning += " lost health"
                if wet:
                    warning += " swimming"
                if missed:
                    warning += " missed bridge"
                result = status if passed or status != "pass" else "failed after arrival"
                print(f"{profile.name} {result}{duration}{warning} {problem}".rstrip(), flush=True)
                if problem:
                    write_comparison(root, results)
                    return 1
    write_comparison(root, results)
    for variant in args.configs:
        matches = [r for r in results if r["config"] == variant]
        print(f"{variant} passed {sum(r['passed'] for r in matches)} of {len(matches)}")
    return int(any(not row["passed"] for row in results))


if __name__ == "__main__":
    raise SystemExit(main())
