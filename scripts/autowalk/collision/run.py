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
# Place a crate after the route has been planned. A clear run without a recovery
# attempt does not exercise the obstruction regression.
OBSTRUCTIONS = {
    "vivec-dock": (35385, -74790, 210),
    "vivec-blocked": (35385, -74790, 210),
    "sadrith-quay": (141725, 39454, 240),
    "sadrith-reverse": (141765, 39439, 257),
    "ebonheart-quay": (61039, -146943, 188),
    "balmora-east": (-19982, -12960, 183),
    "pelagiad-path": (896, -62750, 770),
}
# Prove the exposed side with downward casts, independent of how the player moves.
EXPOSED = {"vivec-dock": (1, 2), "vivec-blocked": (1, 2), "sadrith-quay": (2,), "sadrith-reverse": (1,)}
CHARGE_DECKS = {"vivec-charge": 17, "vivec-charge-turn": 17, "vivec-charge-edge": 8}
HAZARDS = {"sadrith-hazard": "swim", "vivec-hazard": "landing"}
ENTRIES = {"sadrith-entry": "sadrith-shore", "sadrith-hazard": "sadrith-shore", "vivec-hazard": "vivec-shore"}
SWIM_CASES = ("sadrith-shore", "sadrith-entry", "vivec-shore", "vivec-swim", "vivec-dive",
              "vivec-retreat-swim", *HAZARDS)
STACKED = ("bank-mark", "bank-back", "lighthouse-mark", "vivec-mark-below")
DISCONNECTED = {"ebonheart-barrel", "ebonheart-wall", "ebonheart-harbor", "vivec-alvela", "vivec-below",
                "pelagiad-exact-level", "vivec-mark-below"}
EXTRA = dict.fromkeys((
    *SWIM_CASES, *CHARGE_DECKS, "pelagiad-path", "bank-upstairs", "bank-below",
    *STACKED,
    "pelagiad-map-up", "pelagiad-map-down", "pelagiad-exact-level", "pelagiad-road-centre",
    "sadrith-quay", "sadrith-reverse", "vivec-dock", "ebonheart-quay",
    "sadrith-arethi", "ebonheart-barrel", "ebonheart-wall", "ebonheart-guild", "ebonheart-harbor", "ebonheart-direct",
    "basement-maniel", "basement-retry", "hermitage-exit", "hermitage-retry", "ebonheart-house",
    "vivec-alvela", "vivec-below",
    "vivec-boat", "vivec-waterfront", "vivec-retreat", "vivec-blocked",
), 0)
VIVEC = {
    "vivec-upper-turn": math.pi,
    "vivec-sadalvel-plaza": 0,
    "vivec-sadalvel-retry": 0,
    "vivec-sadalvel-east": 0,
}
BANK = dict.fromkeys(("bank-entrance-renee", "bank-renee-exit", "bank-entrance-accius",
                      "bank-entrance-marlena", "bank-locked-cell", "bank-activate-above"), 0)
LOWER_CASES = {"andrano-lower", "andrano-lower-return", "andrano-lower-skull", "andrano-lower-west"}
DOOR_CASES = {
    "panel": {"basement-maniel", "basement-retry"},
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


def fixture_manifest(keep_actors):
    # Load order comparisons must distinguish untouched actors from
    # profiles where creatures have been cleared from the route.
    return "collision-keep-actors.omwscripts" if keep_actors else "collision.omwscripts"


def fixture(root, name, heading, *, walk=False, open_doors=None, monitor=False, view=None,
            follower=None, speed=100, fatigue=200, obstruct=False, clear_fish=False, keep_actors=False):
    data = root / "fixtures" / name
    scripts = data / "scripts" / "collision"
    scripts.mkdir(exist_ok=True, parents=True)
    manifest = []
    actors = "NPC,CREATURE" if name.startswith("addamasartus-") else "CREATURE"
    if name in HALL:
        actors = "NPC"
    files = [("GLOBAL", "setup.lua"), ("PLAYER", "controls.lua")]
    if not keep_actors:
        files.append((actors, "cleared.lua"))
    if monitor:
        files.append(("PLAYER", "safety.lua"))
    if open_doors or name in DOOR_CASES["panel"]:
        files.append(("GLOBAL", "opendoors.lua"))
    if view:
        files.append(("PLAYER", "viewtest.lua"))
    for kind, file in files:
        source = (BASE / file).read_text(encoding="utf-8")
        if file in ("setup.lua", "safety.lua"):
            obstacle = "{%d, %d, %d}" % OBSTRUCTIONS[name] if obstruct else "nil"
            source = f"local obstacle = {obstacle}\n" + source
            source = f"local lastRow = {CHARGE_DECKS.get(name, 'nil')}\n" + source
            source = f"local blockRoad = {str(name == 'pelagiad-road-centre').lower()}\n" + source
        if file == "setup.lua":
            source = f"local turnOnDeck = {str(name == 'vivec-charge-turn').lower()}\n" + source
            entry = "nil"
            if name in ENTRIES:
                entry = "{%g, %g, %g}" % tuple(read_route(BASE / "routes" / f"{ENTRIES[name]}.json")["start"])
            source = f"local waterEntry = {entry}\n" + source
            source = f"local width = {5 if name == 'vivec-blocked' else 0}\n" + source
            source = f"local follower = {json.dumps(follower) if follower else 'nil'}\n" + source
        if file == "cleared.lua":
            source = f"local clearFish = {str(clear_fish or name in SWIM_CASES).lower()}\n" + source
        if file == "safety.lua":
            source = f"local hazard = {json.dumps(HAZARDS.get(name, ''))}\n" + source
        if file == "controls.lua":
            source = f"local speed = {speed}\nlocal fatigue = {fatigue}\n" + source
            source = f"local heading = {heading}\nlocal alwaysRun = {str(not walk).lower()}\n" + source
        if file == "viewtest.lua":
            source = f"local viewTest = '{view}'\n" + source
        if file == "opendoors.lua":
            source = f"local open = {str(bool(open_doors)).lower()}\n" + source
            source = f"local doorSetup = '{open_doors or 'panel'}'\n" + source
        (scripts / file).write_text(source, encoding="utf-8")
        manifest.append(f"{kind}: scripts/collision/{file}\n")
    (data / fixture_manifest(keep_actors)).write_text("".join(manifest), encoding="utf-8")
    return data


def options(data, variant, mod, *, keep_actors=False):
    config = f'data="{data.as_posix()}"\ncontent={fixture_manifest(keep_actors)}\n'
    # The land route to the Retreat also crosses shallows with leveled fish.
    # Match the swim control's world seed. Combat stays enabled here by default.
    if data.name in SWIM_CASES or data.name == "vivec-retreat" or data.name.startswith(
            ("samarys-", "thalas-", "alas-", "dralas-", "addamasartus-", "mzahnch-")):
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


def check_setup(log, variant, route, mod, walk, open_doors, view=None, speed=100, fatigue=200, follower=None):
    """Catch missing overrides, including an inherited collision mod in a nominal stock run."""
    if re.search(r"(?:error|exception|stack traceback).*scripts/collision/|"
                 r"scripts/collision/.*(?:error|exception)|failed to (?:load|run).*collision", log, re.I):
        return "collision fixture script failed"
    running = str(not walk).lower()
    stats = re.search(r"Collision weight\s+244\.3(?:00\d*)?\s+capacity\s+330\s+speed\s+([\d.]+)"
                      r"\s+fatigue\s+([\d.]+)", log)
    if f"Collision alwaysRun\t{running}\trun\t{running}" not in log or not stats:
        return "missing movement fixture"
    expected_speed = {100: 339.168, 300: 678.337}[speed]
    if abs(float(stats[1]) - expected_speed) > 0.01:
        return "unexpected running speed"
    if abs(float(stats[2]) - fatigue) > 1:
        return "unexpected starting fatigue"
    if follower and "autowalk test follower " + follower.lower() not in log.lower():
        return "missing follower"
    sizes = re.search(r"Collision mesh bytes\s+(\d+)\s+(\d+)", log)
    expected = (2727121, 41499)
    modded = variant.startswith("on")
    if modded:
        expected = tuple((mod / "Meshes" / name).stat().st_size for name in ("base_anim.nif", "xbase_anim.nif"))
    if not sizes or tuple(map(int, sizes.groups())) != expected:
        return "unexpected base animation mesh sizes"
    nav = re.search(r"Collision nav\s+\d+\s+missing\s+\w+\s+shape\s+(\d+)\s+\(([^)]*)\)", log)
    # Exterior pathfinding uses the configured default agent even with a smaller body.
    smaller = modded and "exterior\ttrue" not in log
    shape = 1 if smaller else int(variant[-1])
    half = (22, 22, 65) if smaller else (29.28, 28.48, 66.5)
    if not nav or int(nav[1]) != shape or math.dist(tuple(map(float, nav[2].split(","))), half) > .001:
        return "unexpected pathfinding bounds"
    corpses = re.findall(r"Collision corpse\t([^\t]+)\ttrue\ttrue", log)
    cell = route["cell"]
    if sorted(name.lower() for name in corpses) != DEFEATED.get(cell, []):
        return f"unexpected defeated actors in {cell}"
    if re.search(r"Collision cleared fish\t[^\t]+\tfalse", log):
        return "hostile fish still alive after clearing the water"
    if open_doors and log.count(f"Collision open {open_doors} door\t") != (2 if open_doors == "pit" else 1):
        return f"unexpected {open_doors} door position"
    if not open_doors and route["cell"] == "Old Ebonheart, Guild of Mages: Basement":
        if log.count("Collision closed panel door\t") != 1:
            return "side door did not start closed"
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


def swim_after_stop(rows, log):
    """The monitor keeps running briefly after the final safety stop."""
    if len(rows) < 3 or rows[-3].get("active") != "1":
        return False
    # The last active sample and the stop itself must both be in water.
    # A character who stops on land and slips in afterwards still needs
    # review. Never exclude the first entry from a walking approach.
    if rows[-3]["swimming"] != "1" or rows[-2]["swimming"] != "1":
        return False
    for row in rows[-2:]:
        if row.get("active") != "0" or any(float(row.get(k, 1)) for k in ("forward", "side", "jump")):
            return False
    stop = log.rfind("autowalk test refusal ")
    return stop >= 0 and log.find("Collision swimming", stop) >= 0


def unconfirmed_swim(rows, log):
    """Check water entries from a grounded start, including very brief swims."""
    if not rows or rows[0].get("ground") != "1" or rows[0]["swimming"] != "0":
        return False

    def covers_water(line):
        # A legacy confirmation with no measurements is inconclusive.
        # Only a measured dry crossing rules out permission for water.
        for field in ("swim", "dive"):
            value = re.search(rf"\b{field}=([0-9.e+-]+)\b", line)
            if not value or float(value[1]) != 0:
                return True
        return False

    # A stopped swimmer can bob across the depth threshold after input
    # ends. Keep these transitions in the report separately. All entries
    # up to the actual stop still need permission.
    if swim_after_stop(rows, log):
        log = log[:log.rfind("autowalk test refusal ")]

    # Keep events in order. A later offer cannot explain an earlier swim.
    observed = pending = permitted = any_permission = False
    events = r"Collision swimming|autowalk crossing (confirmed|entered|completed|stopped|changed|offered|cancelled)\b(.*)"
    for event in re.finditer(events, log):
        if event[1] is None:
            observed = True
            if not permitted:
                return True
        elif event[1] == "confirmed":
            # A water plan can start with a long dry approach. Only a
            # swimmer resuming an existing crossing skips the entry event.
            pending = covers_water(event[2])
            permitted = pending and bool(re.search(r"\bresume=1\b", event[2]))
            pending = pending and not permitted
        elif event[1] == "entered":
            permitted, pending = pending, False
        else:
            pending = permitted = False
        any_permission |= permitted
    # Trace samples alone cannot place a swim relative to a confirmation.
    return not observed and not any_permission and any(row["swimming"] == "1" for row in rows)


def trace_summary(profile):
    """Measure progress, jump landings and swim reserves independently of the walker."""
    path = profile / "trace.csv"
    if not path.is_file():
        return {}
    with path.open(encoding="utf-8") as file:
        rows = list(csv.DictReader(file))
    if not rows or "jump" not in rows[0]:
        return {}
    jumps = []
    airborne = False
    previous = None
    # Monitor actual displacement independently of the walker's repath and recovery timers.
    origin = anchor = tuple(float(rows[0][key]) for key in ("x", "y", "z"))
    since = float(rows[0]["seconds"])
    longest_pause = max_displacement = 0.0
    turn_start = origin
    direction = None
    reversals = []
    for row in rows:
        position = tuple(float(row[key]) for key in ("x", "y", "z"))
        max_displacement = max(max_displacement, math.dist(origin, position))
        seconds = float(row["seconds"])
        if math.dist(anchor, position) > 160:
            anchor, since = position, seconds
        longest_pause = max(longest_pause, seconds - since)
        # Compare actual travel over at least 40 units. This ignores turning
        # in place and preserves switchbacks that keep gaining or losing height.
        length = math.dist(turn_start, position)
        if length >= 40:
            heading = tuple((b - a) / length for a, b in zip(turn_start, position))
            if direction and sum(a * b for a, b in zip(heading, direction)) < -0.8:
                reversals.append(seconds)
            turn_start, direction = position, heading
        if row["jump"] == "1" and (not previous or previous["jump"] != "1"):
            jumps.append({"input": row, "takeoff": None, "landing": None})
        if row["ground"] == "0":
            if jumps and not airborne and jumps[-1]["takeoff"] is None:
                jumps[-1]["takeoff"] = row
            airborne = True
        elif airborne:
            if jumps and jumps[-1]["landing"] is None:
                jumps[-1]["landing"] = row
            airborne = False
        previous = row
    swimming = [row for row in rows if row["swimming"] == "1"]
    ashore = None
    before_distance = None
    if swimming:
        # A hazard arrest must return to the original ground, even if a
        # damage tick arrives just after the player starts wading out.
        before = rows[:rows.index(swimming[0])]
        last = tuple(float(rows[-1][k]) for k in ("x", "y", "z"))
        before_distance = min((math.dist(last, tuple(float(r[k]) for k in ("x", "y", "z")))
                               for r in before if r["ground"] == "1"), default=None)
        ashore = next((row for row in rows if row["ground"] == "1" and row["swimming"] == "0"
                       and float(row["seconds"]) > float(swimming[-1]["seconds"])), None)
    return dict(jumps=jumps, starting_health=float(rows[0]["health"]), reversals=reversals,
                start_position=origin, end_position=position, ended_on_ground=rows[-1]["ground"] == "1",
                distance_to_pre_swim_ground=before_distance,
                max_displacement=round(max_displacement, 3), longest_pause=round(longest_pause, 3),
                started_swimming=rows[0]["swimming"] == "1", started_submerged=rows[0]["submerged"] == "1",
                min_swim_fatigue=min((float(r["fatigue"]) for r in swimming), default=None),
                shore_seconds=float(ashore["seconds"]) if ashore else None,
                shore_fatigue=float(ashore["fatigue"]) if ashore else None,
                ended_swimming=rows[-1]["swimming"] == "1", submerged=any(r["submerged"] == "1" for r in rows),
                min_fatigue=min(float(r["fatigue"]) for r in rows), min_breath=min(float(r["breath"]) for r in rows),
                min_health=min(float(r["health"]) for r in rows))


def check_refusal(name, log, reason):
    # Check what the player heard against the final search, including
    # whether the search ran out of nodes or exhausted its alternatives.
    searches = re.findall(r"autowalk decision result=refused reason=(\w+) (.+)", log)
    if not searches or searches[-1][0] != reason:
        return "missing or inconsistent explanation for the refused journey"
    facts = dict(re.findall(r"(\w+)=([^ ]+)", searches[-1][1]))
    if (not facts.get("expanded", "").isdigit() or int(facts["expanded"]) == 0
            or facts.get("limited") not in ("0", "1")):
        return "missing search evidence for the refused journey"
    if name == "vivec-swim":
        if facts["limited"] != "1" or facts.get("exits") != "0":
            return "expected an incomplete search for an exit from the water"
        expected = "AutoWalkExitSearchLimit"
    elif facts["limited"] == "0":
        expected = "AutoWalkNoConnection"
    elif name == "pelagiad-exact-level":
        # The target uses the starting height, over a different floor.
        expected = "AutoWalkSearchLimit"
    else:
        expected = "AutoWalkAscentSearchLimit"
    if reason != expected:
        return f"expected {expected} for the refused journey, got {reason}"
    return ""


def check_progress(name, trace, elapsed):
    if not trace:
        return "missing movement trace"
    if name in DISCONNECTED:
        if elapsed is None or elapsed > 15 or trace["max_displacement"] > 1 or trace["jumps"]:
            return "did not reject the disconnected approach before setting off"
    if name in VIVEC or name in DOOR_CASES["panel"]:
        if trace["longest_pause"] > 8:
            return "prolonged lack of progress"
    if name in VIVEC or name in DOOR_CASES["panel"] or name in ("pelagiad-down", "arkngthand-descent"):
        turns = trace["reversals"]
        if any(b - a <= 5 for a, b in zip(turns, turns[1:])):
            return "repeatedly reversed direction"
        if (name in DOOR_CASES["panel"] or name == "vivec-upper-turn") and trace["jumps"]:
            return "jumped at a level corner"
    return ""


def check_approach(name, route, trace, log):
    if not trace:
        return "missing movement trace"
    if name in STACKED:
        start, end, target = trace["start_position"], trace["end_position"], route["target"]
        if route["kind"] != "nearby" or math.dist(start[:2], target[:2]) > 1 or abs(start[2] - target[2]) < 200:
            return "expected a saved position directly above or below the start"
        if name not in DISCONNECTED and (abs(end[2] - target[2]) > 48 or not trace["ended_on_ground"]):
            return "did not reach the saved level on foot"
    if name in ("pelagiad-map-up", "pelagiad-map-down"):
        dz = trace["end_position"][2] - trace["start_position"][2]
        if (dz if name.endswith("-up") else -dz) < 300 or not trace["ended_on_ground"]:
            return "did not change level on the map walk"
    if name == "pelagiad-road-centre":
        distance = math.dist(trace["end_position"][:2], route["target"][:2])
        if ("Collision blocked road centre" not in log or not 90 < distance <= 384
                or not trace["ended_on_ground"] or trace["max_displacement"] < 100):
            return "did not reach a walkable approach to the obstructed tile"
    return ""


def recovery_actions(log):
    """Include the charge sequence and shore decisions in the order they occurred."""
    events = re.findall(
        r"autowalk ((?:recovery |step-charge |surfacing|swimming to shore |reached shore|no safe shore ).*)", log)
    return [event.removeprefix("recovery ") for event in events]


def check_charge(name, profile, trace, log, walk):
    """Check physical takeoff, steering through the runout and the first grounded landing."""
    if not trace or not trace["ended_on_ground"]:
        return "missing grounded finish"
    if (log.count("autowalk step-charge engaged") != 1
            or not re.search(r"Collision raised step.*?autowalk step-charge engaged", log, re.S)):
        return "expected one step-charge attempt at the raised lip"
    with (profile / "trace.csv").open(encoding="utf-8") as file:
        rows = list(csv.DictReader(file))
    approach = next((r for r in rows if float(r["forward"]) > 0), None)
    if not approach or approach["running"] != str(int(not walk)):
        return "unexpected pace approaching the step"
    if name == "vivec-charge-edge":
        if ("Collision step runout exposed" not in log or "step-charge stopped: no safe landing" not in log
                or trace["jumps"] or any(r["ground"] != "1" for r in rows) or float(rows[-1]["seconds"]) > 6):
            return "did not stop on the deck before jumping toward deep water"
        return ""
    checked = re.findall(r"step-charge jump yaw=([-\d.e+]+) duration=([\d.e+]+)", log)
    held = re.findall(r"step-charge complete after ([\d.e+]+)", log)
    if ("Collision step runout supported" not in log or len(trace["jumps"]) != 1
            or sum(r["jump"] == "1" for r in rows) != 1 or len(checked) != 1 or len(held) != 1):
        return "expected one checked jump on the supported deck"
    jump = trace["jumps"][0]
    start, takeoff, end = jump["input"], jump["takeoff"], jump["landing"]
    if not takeoff or not end or start["ground"] != "1" or float(end["z"]) - float(start["z"]) < 15:
        return "missing takeoff or elevated landing"
    yaw, duration = map(float, checked[0])
    t0 = float(start["seconds"])
    if name == "vivec-charge-turn":
        if "Collision turned on deck" not in log or not any(
                float(r["seconds"]) < t0 and abs(math.remainder(float(r["yaw"]) - yaw, math.tau)) > 0.15
                for r in rows):
            return "did not realign after the forced turn"
    release = float(takeoff["seconds"]) + duration
    until = max(release, float(end["seconds"]))
    if float(held[0]) + 0.001 < duration or float(rows[-1]["seconds"]) < until:
        return "resumed steering before the checked runout ended"
    # The trace stores seconds and radians to three decimal places.
    runout = [r for r in rows if t0 <= float(r["seconds"]) < until - 0.001]
    if not runout or any(r["run"] != "1" or r["running"] != "1" or float(r["turn"]) or float(r["side"])
                         or (float(r["seconds"]) < release - 0.001 and float(r["forward"]) != 1)
                         for r in runout):
        return "turn, strafe or stance change during step-charge"
    deviation = max(abs(math.remainder(float(r["yaw"]) - yaw, math.tau)) for r in [*runout, end])
    dx, dy = (float(end[k]) - float(start[k]) for k in ("x", "y"))
    lateral = abs(dx * math.cos(yaw) - dy * math.sin(yaw))
    jump.update(checked_yaw=yaw, checked_seconds=duration, held_seconds=float(held[0]),
                yaw_error=deviation, lateral_error=lateral)
    if deviation > 0.002 or lateral > 2 or dx * math.sin(yaw) + dy * math.cos(yaw) < 150:
        return "takeoff or landing left the checked heading"
    return ""


def check_hazard(name, log, trace, arrests):
    if arrests != 1 or "Collision combat hit" in log or not trace:
        return "expected exactly one environmental damage arrest"
    ticks = re.findall(r"Collision hazard tick\s+(\d+)\s+(true|false)", log)
    if len(ticks) != 3 or any(amount != "4" for amount, _ in ticks):
        return "missing controlled damage ticks"
    if HAZARDS[name] == "swim":
        if any(wet != "true" for _, wet in ticks) or "autowalk reached shore" in log:
            return "missing damage burst during surfacing"
    else:
        sequence = r"Collision hazard tick.*?autowalk reached shore.*?Collision hazard tick.*?hazard-arrest: caught"
        if ticks[0][1] != "true" or ticks[-1][1] != "false" or not re.search(sequence, log, re.S):
            return "damage burst did not span shore recovery"
    if abs(trace["starting_health"] - trace["min_health"] - 12) > 0.01:
        return "unexpected damage beyond the controlled ticks"
    if (trace["distance_to_pre_swim_ground"] is None or trace["distance_to_pre_swim_ground"] > 85
            or not trace["ended_on_ground"] or trace["ended_swimming"] or trace["jumps"]):
        return "did not return to the original safe ground"
    return ""


def check_swim(name, log, trace, wet, elapsed):
    """A deliberate dive, a successful exit and a bounded failure need different evidence."""
    if name not in SWIM_CASES:
        return wet or trace.get("min_swim_fatigue") is not None
    if not trace or not wet or trace["min_swim_fatigue"] is None:
        return True
    if name in ENTRIES:
        if trace["started_swimming"] or "Collision water entry" not in log:
            return True
        if ENTRIES[name] == "sadrith-shore" and not trace["submerged"]:
            return True
    elif not trace["started_swimming"]:
        return True
    # Always Run can use up fatigue much later on the dry part of a long trip.
    # Require positive reserves while swimming and when stepping onto land.
    if min(trace["min_swim_fatigue"], trace["min_breath"]) <= 0:
        return True
    surfacing = "autowalk surfacing" in log
    if name == "vivec-dive":
        return surfacing or not trace["submerged"] or not trace["ended_swimming"]
    if not surfacing:
        return True
    if name in HAZARDS:
        return elapsed is None or elapsed > 5 or trace["ended_swimming"]
    if name == "vivec-swim":
        return (elapsed is None or elapsed > 15 or not trace["ended_swimming"]
                or "autowalk no safe shore" not in log or trace["max_displacement"] > 1 or bool(trace["jumps"]))
    return ("autowalk reached shore" not in log or trace["ended_swimming"]
            or trace["shore_fatigue"] is None or trace["shore_fatigue"] <= 0
            or (name in ("sadrith-shore", "vivec-retreat-swim") and not trace["started_submerged"]))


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
    parser.add_argument("--addon", type=Path, action="append", default=[],
                        help="additional plugin, with its containing data directory, in load order")
    parser.add_argument("--obstruct", action="store_true", help="place a crate in front of a moving player")
    parser.add_argument("--clear-fish", action="store_true",
                        help="leave defeated slaughterfish on wading routes as in the swimming fixtures")
    parser.add_argument("--follower", help="spawn a follower by record ID in an isolated profile")
    parser.add_argument("--speed", type=int, choices=(100, 300), default=100, help="Speed attribute")
    parser.add_argument("--fatigue", type=int, choices=(10, 200), default=200, help="initial fatigue")
    parser.add_argument("--engine", type=Path, default=DEFAULT_ENGINE)
    parser.add_argument("--output", type=Path, default=ROOT / "build-autowalk")
    headings = {**HEADINGS, **HALL, **GALLERY, **DOOR_RETURNS, **RUIN, **STAIRS, **BANK, **VIVEC, **EXTRA}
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
    addons = ""
    for path in args.addon:
        if not path.is_file() or path.suffix.lower() not in (".esp", ".esm", ".omwaddon"):
            parser.error(f"not a plugin: {path}")
        addons += f'data="{path.resolve().parent.as_posix()}"\ncontent={path.name}\n'
    if not engine.is_file() or args.repeat < 1:
        parser.error("supply an existing --engine and a positive --repeat count")
    if args.fps_limit < 1:
        parser.error("--fps-limit must be positive")
    if len(set(args.cases)) != len(args.cases) or len(set(args.configs)) != len(args.configs):
        parser.error("list each case and configuration once, use --repeat for additional attempts")
    if args.obstruct and not set(args.cases) <= OBSTRUCTIONS.keys():
        parser.error(f"--obstruct requires cases from {', '.join(OBSTRUCTIONS)}")
    if "vivec-blocked" in args.cases and not args.obstruct:
        parser.error("vivec-blocked requires --obstruct")
    if args.open_doors:
        supported = PIT_CASES if args.open_doors == "pit" else DOOR_CASES[args.open_doors]
        if not set(args.cases) <= supported:
            parser.error(f"{args.open_doors} door setup requires only these cases: {', '.join(sorted(supported))}")
    try:
        mod = mesh_directory(args.mod) if any(v.startswith("on") for v in args.configs) else None
        routes = {}
        for name in args.cases:
            directory = BASE / "routes" if name in HEADINGS or name in VIVEC or name in EXTRA else BASE.parent / "mw19"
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
                      monitor=True, view=args.view, follower=args.follower, speed=args.speed, fatigue=args.fatigue,
                      obstruct=args.obstruct, clear_fish=args.clear_fish)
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
                if name == "vivec-swim":
                    # With a complete map this trip can reach the Plaza.
                    # Exercise an unfinished exit search here. The crossing
                    # suite also checks the full swim and cancellation.
                    settings += "[Navigator]\nmax nav mesh query nodes = 16\n"
                status, elapsed, code = run_route(
                    engine, profile, route, args.visible, config=addons + config,
                    settings=settings, fps_limit=args.fps_limit
                )
                log_file = profile / "openmw.log"
                log = log_file.read_text(encoding="utf-8", errors="replace") if log_file.is_file() else ""
                if code != 0 or "Quitting peacefully." not in log or status in (
                    "process-timeout", "missing-result", "invalid-result", "start-drift", "missing-target",
                    "ambiguous-target",
                ):
                    problem = f"engine or placement failure (exit {code})"
                else:
                    problem = check_setup(log, variant, route, mod, args.walk, args.open_doors, args.view,
                                          args.speed, args.fatigue, args.follower)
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
                trace = trace_summary(profile)
                if trace and trace["starting_health"] - trace["min_health"] > 0.001:
                    hurt = True
                progress_error = check_progress(name, trace, elapsed)
                progress_error = progress_error or check_approach(name, route, trace, log)
                if name in CHARGE_DECKS:
                    progress_error = progress_error or check_charge(name, profile, trace, log, args.walk)
                swimming_error = check_swim(name, log, trace, wet, elapsed)
                recoveries = recovery_actions(log)
                refusal = re.search(r"autowalk test refusal .*?#\{Interface:(\w+)\}", log)
                reason = refusal[1] if refusal else ""
                if name in DISCONNECTED or name == "vivec-swim":
                    progress_error = progress_error or check_refusal(name, log, reason)
                if expected == "safe-stop":
                    message = "AutoWalkObstacle"
                    if name in HAZARDS:
                        message = "AutoWalkHazard"
                    elif name == "vivec-charge-edge":
                        message = "AutoWalkStepJump"
                    if reason != message:
                        progress_error = progress_error or "missing recovery explanation"
                if args.obstruct and any(not jump["landing"] for jump in trace.get("jumps", ())):
                    progress_error = progress_error or "missing grounded landing after a jump"
                edge = re.search(r"Collision deep water\s+(\d+)\s+(\d+)", log)
                if args.obstruct and (not edge or any(int(edge[i]) == 0 for i in EXPOSED.get(name, ()))):
                    problem = problem or "missing water exposure"
                untested = args.obstruct and not re.search(
                    r"Collision obstruction.*?autowalk (?:recovery |step-charge engaged)", log, re.S)
                if name == "vivec-blocked" and (elapsed is None or elapsed > 15 or trace.get("jumps")):
                    progress_error = "unsafe or prolonged recovery on a blocked deck"
                damage_error = check_hazard(name, log, trace, hazards) if name in HAZARDS else ""
                progress_error = progress_error or damage_error
                passed = status == expected and not (
                    problem or progress_error or catches or drop or ((hazards or hurt) and name not in HAZARDS)
                    or swimming_error or missed or untested
                )
                results.append(dict(route=name, config=variant, attempt=attempt, profile=profile.name,
                                    speed=args.speed, fatigue=args.fatigue, follower=args.follower,
                                    obstructed=args.obstruct, recovered=bool(recoveries), recovery_actions=recoveries,
                                    clear_fish=args.clear_fish or name in SWIM_CASES, **trace,
                                    combat_hits=log.count("Collision combat hit"), refusal_reason=reason,
                                    water_left=int(edge[1]) if edge else None,
                                    water_right=int(edge[2]) if edge else None,
                                    status=status, expected=expected, passed=passed, seconds=elapsed,
                                    engine_exit=code, always_run=not args.walk, open_doors=args.open_doors or "none",
                                    fps_limit=args.fps_limit, update_hz=rate, view=args.view or "default",
                                    setup_error=problem, progress_error=progress_error, nav_missing=missing,
                                    fall_arrests=catches,
                                    hazard_arrests=hazards, pillar_crossing=passage,
                                    large_drop=drop, lost_health=hurt, swimming=wet, swimming_error=swimming_error,
                                    missed_bridge=missed))
                (root / "summary.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
                duration = "" if elapsed is None else f" ({elapsed:.2f}s)"
                warning = " missing navigation mesh" if missing else ""
                if untested:
                    warning += " recovery not exercised"
                if progress_error:
                    warning += f" {progress_error}"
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
