"""Sample journeys to doors and objects and replay them in isolated OpenMW profiles."""

import argparse
from array import array
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor, as_completed
import csv
import hashlib
import json
import math
from pathlib import Path
import random
import re
import shutil
from statistics import median
import struct
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from audit_foyada_routes import heights, height
from audit_road_routes import config_paths, fields, records
from autowalk.collision.run import fixture, fixture_manifest, options, swim_after_stop, unconfirmed_swim
from test_autowalk import DEFAULT_ENGINE, ROOT, prompt_change, read_route, run_route


def label(data):
    return data.rstrip(b"\0").decode("cp1252", errors="replace")


def cell_refs(body):
    """Separate the cell header from its references, which reuse NAME and DATA."""
    data = {}
    for key, value in fields(body):
        if key == b"FRMR":
            yield data
            data = {}
        data[key] = value
    yield data


def cell(p):
    return math.floor(p[0] / 8192), math.floor(p[1] / 8192)


def adjacent(xy):
    x, y = xy
    for i in range(-1, 2):
        for j in range(-1, 2):
            yield x + i, y + j


def hidden_marker(record):
    # Match Misc::ResourceHelpers::isHiddenMarker. The engine can use a
    # DOOR record for a teleport marker with no player interaction.
    return record.casefold() in ("prisonmarker", "divinemarker", "templemarker", "northmarker")


def portals(paths, names=None, terrain=None):
    """Read authored teleport links. Overrides and scripts can still invalidate them."""
    for path in paths:
        for tag, body in records(path):
            if tag == b"LAND" and terrain is not None:
                land = dict(fields(body))
                xy = struct.unpack("<ii", land[b"INTV"])
                if b"DELE" in land:
                    terrain.pop(xy, None)
                elif b"VHGT" in land:
                    terrain[xy] = array("f", heights(land[b"VHGT"]))
            elif tag == b"CELL":
                refs = cell_refs(body)
                header = next(refs)
                if b"DATA" not in header:
                    continue
                flags, x, y = struct.unpack("<Iii", header[b"DATA"])
                name = label(header.get(b"NAME", b""))
                interior = flags & 1
                if not interior and names is not None:
                    names[x, y] = "" if b"DELE" in header else name
                if b"DODT" not in body or b"DELE" in header:
                    continue
                for ref in refs:
                    if b"DODT" not in ref or b"DELE" in ref:
                        continue
                    if hidden_marker(label(ref.get(b"NAME", b""))):
                        continue
                    dest = label(ref.get(b"DNAM", b""))
                    yield path.name, name, interior, dest, struct.unpack_from("<3f", ref[b"DODT"]), ref


def destinations(paths):
    names, terrain, exits, doors = {}, {}, {}, {}
    for plugin, name, interior, dest, start, ref in portals(paths, names, terrain):
        if interior and not dest:
            exits[start] = (plugin, name)
        elif not interior and dest and b"DATA" in ref and b"NAME" in ref:
            doors[struct.unpack_from("<3f", ref[b"DATA"])] = (dest, label(ref[b"NAME"]))
    return names, terrain, exits, doors


def terrain_hint(start, end, terrain):
    # Even long stretches of low terrain can have bridges. Never use
    # these strata as expected outcomes or to make a movement decision.
    wet = 0
    for i in range(1, 20):
        xy = tuple(round((a + (b - a) * i / 20) / 128) for a, b in zip(start[:2], end[:2]))
        z = height(xy, terrain)
        wet += z is not None and z < -120
    dz = end[2] - start[2]
    if wet >= 3:
        return "water-down" if dz < -512 else "water"
    if abs(dz) > 512:
        return "up" if dz > 0 else "down"
    return "level"


def journey_key(start, end, room=""):
    # Interior coordinates are local to the cell.
    position = struct.pack("<6f", *start, *end)
    return hashlib.sha256(position + room.casefold().encode("utf-8")).hexdigest()[:16]


def start_cell(case):
    return case.get("room") or cell(case["route"]["start"])


def door_case(plugin, source, dest, group, staging, start, end, record, room=""):
    route = dict(cell=staging, start=start, target=end, kind="door", record=record, tolerance=3,
                 timeout=120, crossings=["confirm"] * 6, doorExit=True)
    case = dict(key=journey_key(start, end, room), plugin=plugin, group=group, source=source,
                destination=dest, route=route)
    if room:
        case["room"] = room
    return case


def interiors(paths, seed, count, excluded=()):
    """Start at a teleport arrival inside a room. Select another door in that room."""
    rng = random.Random(seed)
    arrivals, exits = defaultdict(dict), defaultdict(dict)
    for plugin, name, interior, dest, start, ref in portals(paths):
        # A teleporter to a different part of the same room does not
        # establish that there is an entrance from outside the room.
        if dest and (not interior or name.casefold() != dest.casefold()):
            arrivals[dest.casefold()][start] = (plugin, name or "Exterior")
        if interior and name and b"DATA" in ref and b"NAME" in ref:
            end = struct.unpack_from("<3f", ref[b"DATA"])
            exits[name.casefold()][end] = (name, dest or "Exterior", label(ref[b"NAME"]))
    # Use one journey per interior. Spread the sample across plugins
    # and try both level routes and changes of floor.
    groups = defaultdict(list)
    for room, starts in arrivals.items():
        if room in excluded:
            continue
        choices = [(s, e) for s in starts for e in exits.get(room, ()) if 400 < math.dist(s, e) < 7500]
        if choices:
            start, end = rng.choice(choices)
            plugin, source = starts[start]
            name, dest, record = exits[room][end]
            dz = end[2] - start[2]
            group = "inside-up" if dz > 192 else "inside-down" if dz < -192 else "inside-level"
            groups[plugin, group].append(door_case(plugin, source, dest, group, name, start, end, record, name))
    for queue in groups.values():
        rng.shuffle(queue)
    while groups:
        for key in sorted(groups):
            yield groups[key].pop()
            count -= 1
            if count == 0:
                return
            if not groups[key]:
                del groups[key]


def sample(data, seed, count, excluded=()):
    names, terrain, exits, doors = data
    counts = Counter(name.casefold() for name in names.values())
    indexed = defaultdict(list)
    for pos in doors:
        indexed[cell(pos)].append(pos)
    rng = random.Random(seed)
    buckets = defaultdict(list)
    starts = list(exits)
    rng.shuffle(starts)
    for start in starts:
        if cell(start) in excluded:
            continue
        plugin, source = exits[start]
        cells = list(adjacent(cell(start)))
        staging = min((xy for xy in cells if names.get(xy) and counts[names[xy].casefold()] == 1),
                      key=lambda xy: math.dist(cell(start), xy), default=None)
        # OpenMW also accepts signed exterior grid coordinates. Wilderness
        # and modded regions may have no unique place names nearby.
        x, y = cell(start)
        entry = names[staging] if staging is not None else f"{x},{y}"
        candidates = [p for xy in cells for p in indexed[xy]
                      if 750 < math.dist(p[:2], start[:2]) < 7500 and doors[p][0] != source]
        rng.shuffle(candidates)
        seen = set()
        for end in candidates:
            group = terrain_hint(start, end, terrain)
            if group in seen:
                continue
            seen.add(group)
            buckets[plugin, group].append((start, end, entry))
    for plugin, group, start, end, staging in select_journeys(buckets, count):
        dest, record = doors[end]
        yield door_case(plugin, exits[start][1], dest, group, staging, start, end, record)


def pathgrid_starts(paths, terrain, excluded):
    # Read the last effective grid for each exterior cell. (0, 0) also
    # identifies interior grids, so leave that one ambiguous cell out.
    grids = {}
    for path in paths:
        for _, body in records(path, (b"PGRD",)):
            data = dict(fields(body))
            if b"DATA" not in data:
                continue
            x, y, _, size = struct.unpack("<iihH", data[b"DATA"])
            xy = x, y
            if xy == (0, 0) or xy not in terrain or xy in excluded:
                continue
            if b"DELE" in data or b"PGRP" not in data:
                grids.pop(xy, None)
                continue
            if len(data[b"PGRP"]) != 16 * size:
                raise ValueError(f"{path}: path grid at {x},{y} has the wrong number of points")
            # Aim slightly above a connected point away from sea level.
            # Only the game can determine whether it is a valid start.
            points = struct.iter_unpack("<iiiBB2x", data[b"PGRP"])
            grids[xy] = path.name, [(x * 8192 + dx, y * 8192 + dy, z + 10)
                                   for dx, dy, z, _, links in points
                                   if links and 0 <= dx < 8192 and 0 <= dy < 8192 and z > 70]
    return grids


def pathgrids(paths, seed, count, plugin, excluded=()):
    """Sample one trip per exterior cell, including cells without a door exit."""
    if not any(path.name.casefold() == plugin.casefold() for path in paths):
        raise ValueError(f"{plugin} is not in the supplied load order")
    _, terrain, _, doors = destinations(paths)
    grids = pathgrid_starts(paths, terrain, excluded)
    indexed = defaultdict(list)
    for pos in doors:
        indexed[cell(pos)].append(pos)
    rng = random.Random(seed)
    buckets = defaultdict(list)
    for xy, (name, points) in sorted(grids.items()):
        if name.casefold() != plugin.casefold():
            continue
        options = [end for near in adjacent(xy) for end in indexed[near]]
        if not options:
            continue
        rng.shuffle(options)
        rng.shuffle(points)
        seen = set()
        for start in points:
            for end in options:
                if not 750 < math.dist(start[:2], end[:2]) < 7500:
                    continue
                group = terrain_hint(start, end, terrain)
                if group in seen:
                    continue
                seen.add(group)
                buckets[name, group].append((start, end, f"{xy[0]},{xy[1]}"))
    for queue in buckets.values():
        rng.shuffle(queue)
    for name, group, start, end, staging in select_journeys(buckets, count, unique_cells=True):
        dest, record = doors[end]
        case = door_case(name, f"Pathgrid {staging}", dest, group, staging, start, end, record)
        del case["route"]["doorExit"]
        yield case


def select_journeys(buckets, count, *, unique_cells=False):
    # Rotate through source plugins and terrain types. Prefer new start
    # cells, then reuse cells but never repeat a start or a journey.
    used, cells = set(), set()
    for unique in (True, False):
        if not unique and unique_cells:
            return
        queues = {k: list(v) for k, v in buckets.items()}
        while queues:
            for plugin, group in sorted(queues):
                queue = queues[plugin, group]
                while queue:
                    start, end, staging = queue.pop()
                    if start in used or (unique and cell(start) in cells):
                        continue
                    used.add(start)
                    cells.add(cell(start))
                    yield plugin, group, start, end, staging
                    if len(used) >= count:
                        return
                    break
                else:
                    del queues[plugin, group]


def nearby_objects(paths, cells):
    """Match named, modelled containers and ingredients to exterior references."""
    names = {}
    for path in paths:
        for _, body in records(path, (b"CONT", b"INGR")):
            data = dict(fields(body))
            key = label(data.get(b"NAME", b"")).casefold()
            name = label(data.get(b"FNAM", b"")).strip()
            if b"DELE" in data or not name or not data.get(b"MODL"):
                names.pop(key, None)
            elif key:
                names[key] = name
    indexed = defaultdict(dict)
    for path in paths:
        for _, body in records(path, (b"CELL",)):
            refs = cell_refs(body)
            header = next(refs)
            if b"DATA" not in header or b"DELE" in header:
                continue
            flags, x, y = struct.unpack("<Iii", header[b"DATA"])
            if flags & 1 or (x, y) not in cells:
                continue
            for ref in refs:
                if b"DATA" not in ref or b"DELE" in ref:
                    continue
                record = label(ref.get(b"NAME", b""))
                name = names.get(record.casefold())
                if name:
                    end = struct.unpack_from("<3f", ref[b"DATA"])
                    indexed[cell(end)][end] = name, record
    return indexed


def object_group(start, end):
    # Exterior sea level is a screening hint. Runtime water level, submersion
    # and activation reach are all resolved by the game.
    dz = end[2] - start[2]
    if end[2] < -120:
        return "descent-dive" if start[2] > 512 else "dive"
    if abs(dz) > 512:
        return "climb" if dz > 0 else "descent"
    return "level"


def objects(args):
    """Keep actual settled exits from a previous run and change the type of target."""
    _, pairs = load_run(args.run)
    starts = {}
    for key in sorted(pairs):
        case, row = pairs[key]
        if (case.get("room") or not case["route"].get("doorExit") or not row["first_position"]
                or row["outcome"] in ("setup", "engine-error")):
            continue
        first = trace_rows(args.run / key)[0]
        if first["ground"] == "1" and first["swimming"] == "0":
            starts[tuple(row["first_position"])] = key
    if not starts:
        raise ValueError("No grounded exterior exits to reuse")
    paths = logged_plugins(args.run / next(iter(starts.values())) / "openmw.log")
    targets = nearby_objects(paths, {xy for start in starts for xy in adjacent(cell(start))})
    rng = random.Random(args.seed)
    buckets = defaultdict(list)
    for start, key in starts.items():
        by_group = defaultdict(list)
        for xy in adjacent(cell(start)):
            for end in targets.get(xy, {}):
                if 750 < math.dist(start[:2], end[:2]) < 7500:
                    by_group[object_group(start, end)].append(end)
        for group, ends in sorted(by_group.items()):
            buckets[pairs[key][0]["plugin"], group].append((start, rng.choice(ends), key))
    for queue in buckets.values():
        rng.shuffle(queue)
    cases = []
    for plugin, group, start, end, key in select_journeys(buckets, args.count):
        case = pairs[key][0]
        name, record = targets[cell(end)][end]
        route = dict(cell=case["route"]["cell"], start=start, target=end, kind="object", record=record,
                     tolerance=3, timeout=120, crossings=["confirm"] * 6)
        cases.append(dict(key=journey_key(start, end), parent=key, restart="walk", plugin=plugin, group=group,
                          source=case["source"], destination=name, route=route))
    if not cases:
        raise ValueError("No nearby exterior ingredients or containers")
    args.manifest.parent.mkdir(parents=True, exist_ok=True)
    save(args.manifest, dict(seed=args.seed, content=[p.name for p in paths], cases=cases))
    print(len(cases), "object journeys", Counter(c["group"] for c in cases))


def save(path, data):
    path.write_bytes((json.dumps(data, indent=2) + "\n").encode("utf-8"))


def excluded_starts(manifests):
    excluded = set()
    for path in manifests:
        for case in json.loads(path.read_text(encoding="utf-8"))["cases"]:
            start = start_cell(case)
            excluded.add(start.casefold() if isinstance(start, str) else start)
    return excluded


def logged_plugins(log):
    """Use a local game log after OpenMW has resolved its own configuration includes."""
    folders, names = [], []
    with log.open(encoding="utf-8-sig", errors="replace") as stream:
        for line in stream:
            entry = re.match(r"^\[[^]]+\] (Adding data directory|Loading content file) (.+)$", line)
            if not entry:
                continue
            path = Path(entry[2])
            if entry[1] == "Adding data directory":
                if not path.is_absolute():
                    raise ValueError(f"{log}: relative data directory, use --content instead")
                folders.append(path)
            elif path.suffix.casefold() in (".esp", ".esm", ".omwgame", ".omwaddon"):
                if path.name != entry[2]:
                    raise ValueError(f"{log}: expected a plugin filename")
                names.append(path.name)
    if not folders or not names or len(set(s.casefold() for s in names)) != len(names):
        raise ValueError(f"{log}: expected a single game log with data directories and a TES3 load order")
    # OpenMW logged each loaded filename, in order. The last data directory
    # takes precedence when multiple directories contain the same plugin.
    paths = []
    for name in names:
        plugin = next((p / name for p in reversed(folders) if (p / name).is_file()), None)
        if plugin is None:
            raise FileNotFoundError(f"{log}: missing plugin {name}")
        paths.append(plugin)
    return paths


def generate(args):
    if args.config:
        paths = config_paths(args.config)
    elif args.log:
        paths = logged_plugins(args.log)
    else:
        paths = [Path(p) for p in args.content.read_text(encoding="utf-8-sig").splitlines() if p.strip()]
    excluded = excluded_starts(args.exclude_starts)
    if args.interiors:
        cases = list(interiors(paths, args.seed, args.count, excluded))
    elif args.pathgrids:
        cases = list(pathgrids(paths, args.seed, args.count, args.pathgrids, excluded))
    else:
        cases = list(sample(destinations(paths), args.seed, args.count, excluded))
    if not cases:
        raise ValueError("No matching journeys in the selected cells")
    args.manifest.parent.mkdir(parents=True, exist_ok=True)
    save(args.manifest, dict(seed=args.seed, content=[p.name for p in paths], cases=cases))
    print(len(cases), "journeys from", len({start_cell(c) for c in cases}), "start cells")
    print(Counter((c["plugin"], c["group"]) for c in cases))


def trace_rows(profile):
    trace = profile / "trace.csv"
    if not trace.exists():
        return []
    with trace.open(encoding="utf-8") as stream:
        # A killed process may leave an incomplete final line.
        return [r for r in csv.DictReader(stream) if r.get("prompt") in ("0", "1")]


def coordinates(row):
    return [float(row[k]) for k in ("x", "y", "z")]


def restart_positions(rows):
    # Prefer the middle of continuous stretches of walking or swimming.
    # Exclude flight, jumps, pauses, endpoints and the transitions themselves.
    if not rows:
        return
    first, last = coordinates(rows[0]), coordinates(rows[-1])
    stretches = defaultdict(list)
    previous = None
    for row in rows:
        point = coordinates(row)
        mode = "swim" if row["swimming"] == "1" else "walk" if row["ground"] == "1" else None
        if (row["active"] != "1" or row["prompt"] == "1" or row["submerged"] == "1"
                or min(math.dist(first, point), math.dist(last, point)) < 400):
            mode = None
        if mode and mode != previous:
            stretches[mode].append([])
        if mode:
            stretches[mode][-1].append(point)
        previous = mode
    for mode in ("swim", "walk"):
        def length(points):
            return math.dist(points[0], points[-1])

        segment = max(stretches[mode], key=length, default=[])
        if segment and length(segment) >= 300:
            yield mode, segment[len(segment) // 2]


def restarts(args):
    # A previous arrival provides evidence that this continuation was
    # possible. A new search cannot rely on its predecessor's path or consent.
    content, pairs = load_run(args.run)
    cases = []
    used = set()
    for key in sorted(pairs):
        case, row = pairs[key]
        if row["outcome"] != "arrival":
            continue
        for mode, start in restart_positions(trace_rows(args.run / key)):
            route = dict(case["route"], start=start)
            if route["kind"] == "door":
                route["doorExit"] = False
            new_key = journey_key(start, route["target"], case.get("room", ""))
            if new_key in used:
                continue
            used.add(new_key)
            cases.append(dict(case, key=new_key, parent=key, restart=mode, route=route, group="restart-" + mode))
    if not cases:
        raise ValueError("No suitable stretches on successful walks")
    cases.sort(key=lambda c: c["restart"])
    cases = cases[:args.limit]
    args.manifest.parent.mkdir(parents=True, exist_ok=True)
    save(args.manifest, dict(content=content, cases=cases))
    print(len(cases), "restarts", Counter(c["restart"] for c in cases))


def nearby(args):
    """Probe the sensitivity of a trip to small changes in the actual starting position."""
    content, pairs = load_run(args.run)
    keys = sorted(set(args.keys) if args.keys else pairs)
    if set(keys) - pairs.keys():
        raise ValueError("Unknown journey key")
    cases, used = [], set(pairs)
    for key in keys:
        case, row = pairs[key]
        if row["outcome"] in ("setup", "engine-error") or not row["first_position"]:
            continue
        first = trace_rows(args.run / key)[0]
        if first["submerged"] == "1" or (first["ground"] != "1" and first["swimming"] != "1"):
            continue
        mode = "swim" if first["swimming"] == "1" else "walk"
        x, y, z = row["first_position"]
        # The door's authored exit might be in mid-air. Use the actual feet
        # and recheck placement and movement mode after physics settles.
        for dx, dy in ((args.step, 0), (-args.step, 0), (0, args.step), (0, -args.step)):
            route = dict(case["route"], start=[x + dx, y + dy, z])
            if route["kind"] == "door":
                route["doorExit"] = False
            new_key = journey_key(route["start"], route["target"], case.get("room", ""))
            if new_key in used:
                continue
            used.add(new_key)
            cases.append(dict(case, key=new_key, parent=key, restart=mode, route=route, offset=[dx, dy]))
    if not cases:
        raise ValueError("No starts on foot or at the surface")
    args.manifest.parent.mkdir(parents=True, exist_ok=True)
    save(args.manifest, dict(content=content, cases=cases))
    print(len(cases), "nearby starts for", len({c["parent"] for c in cases}), "original journeys")


def returns(args):
    """Try walking back uphill between two positions reached on foot."""
    content, pairs = load_run(args.run)
    cases = {}
    for key in sorted(pairs):
        case, row = pairs[key]
        if (case["route"]["kind"] != "door" or row["outcome"] != "arrival" or row["damage"] != 0
                or row["jumped"] or row["swam"] or row["prompts"] or row["combat_hits"]):
            continue
        rows = trace_rows(args.run / key)
        if not rows or any(r["ground"] != "1" or r["submerged"] != "0" or r["prompt"] == "1" for r in rows):
            continue
        # A door's pivot can be off the ground. Use both actual foot positions,
        # without giving the planner any intermediate points or approvals.
        start, end = coordinates(rows[-1]), coordinates(rows[0])
        if end[2] - start[2] < args.min_rise:
            continue
        route = dict(cell=case["route"]["cell"], start=start, target=end, kind="point",
                     tolerance=64, timeout=case["route"]["timeout"])
        new_key = journey_key(start, end, case.get("room", ""))
        cases[new_key] = dict(case, key=new_key, parent=key, restart="walk", group="return-up",
                              source=case["destination"], destination=case["source"], route=route)
    if not cases:
        raise ValueError("No suitable downhill walks")
    args.manifest.parent.mkdir(parents=True, exist_ok=True)
    save(args.manifest, dict(content=content, cases=list(cases.values())))
    print(len(cases), "uphill returns")


def blocked_steps(details):
    """Count first failures of sampled steps on the final refused search only."""
    if not details or not details[-1].startswith("result=refused "):
        return {}
    return {name: int(n) for name, n in re.findall(
        r"\b(noSupport|steep|waterBlocked|clearance)=(\d+)\b", details[-1]) if int(n)}


def map_pause_duration(log):
    """Wall time including all work done while the map pause was held."""
    start = None
    total = 0
    for line in log.splitlines():
        if "autowalk map pause=" not in line:
            continue
        stamp = re.match(r"\[(\d\d):(\d\d):(\d\d)\.(\d{3}) [^]]+\]", line)
        if not stamp:
            return None
        hour, minute, second, ms = map(int, stamp.groups())
        now = ((hour * 60 + minute) * 60 + second) * 1000 + ms
        if "autowalk map pause=1" in line:
            if start is not None:
                return None
            start = now
        elif "autowalk map pause=0" in line:
            if start is None:
                return None
            # A later timestamp can have a smaller value at midnight.
            if now < start:
                if hour or start < 23 * 3600000:
                    return None
                now += 24 * 3600000
            total += now - start
            start = None
        else:
            return None
    return total / 1000 if start is None else None


def confirmed_damage(events):
    """Compare health loss to the known cost of the confirmed crossings."""
    total = pending_dive = 0.0
    for event, line in events:
        if event == "diving":
            # Use only the last approval before the downward stroke. A
            # waterline warning supersedes the estimate from the bank.
            total += pending_dive
            pending_dive = 0.0
            continue
        fields = dict(re.findall(r"\b(\w+)=([0-9.e+-]+)\b", line))
        # Old logs can lack estimates. Scripted rates and the time spent
        # on a hazardous landing can also be unknown.
        if ("damage" not in fields or fields.get("unknownRate") == "1"
                or float(fields.get("stopDamagePerSecond", 0)) > 0):
            return None
        total += float(fields["damage"])
        # An onward dive needs its own approval. The manual return takes
        # place after arrival, outside the recorded walk.
        pending_dive = float(fields.get("drowning", 0)) if float(fields.get("dive", 0)) > 0 else 0
    return round(total, 3)


def evidence(profile, result, case=None):
    status, elapsed, code = result
    log = profile / "openmw.log"
    log = log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""
    reasons = re.findall(r"autowalk test refusal .*?#\{Interface:(\w+)\}", log)
    details = re.findall(r"autowalk decision (.*)", log)
    stops = re.findall(r"autowalk crossing stopped .*? reason=(\w+) check=([\w-]+)", log)
    loaded = re.findall(r"Loading content file (.+)", log)
    spells = re.findall(r"Collision spell during loss\t([^\t\r\n]*)\t([^\t\r\n]+)\t", log)
    rows = trace_rows(profile)
    outcome = "setup"
    invalid_pass = status == "pass" and (not rows or rows[-1]["arrived"] != "1")
    # A missing pause or failed key press can have a clean process
    # exit. Keep it with the errors to investigate, even on a short
    # walk where the test failed before it could record a trace.
    failed_decision = status in (
        "missing-route-pause", "missing-crossing-pause", "stale-route-pause", "stale-crossing-pause",
        "hud-open-failed", "hud-pause-failed", "hud-close-failed", "cancel-failed", "confirm-failed",
        "repeat-failed", "selection-failed", "move-failed")
    if code != 0 or status in ("invalid-result", "missing-result") or invalid_pass or failed_decision:
        outcome = "engine-error"
    if code == 0 and rows:
        if status == "pass" and rows[-1]["arrived"] == "1":
            outcome = "arrival"
        elif status == "unreachable":
            outcome = "refusal"
        elif status in ("safe-stop", "stopped", "confirmation-required", "cancelled", "dialogue-opened", "menu-opened"):
            outcome = "stop"
        elif status == "timeout":
            outcome = "timeout"
        elif status in ("out-of-reach", "wrong-level", "outside-tolerance"):
            outcome = "miss"
    hp = [float(row["health"]) for row in rows]
    damage = round(sum(max(a - b, 0) for a, b in zip(hp, hp[1:])), 3) if hp else None
    # A previous build may stop producing frames on the death screen.
    # Require the combat monitor's full loss or a zero-health sample before
    # classifying an unclean timeout as death.
    lost = re.search(r"Collision lost health\s+([0-9.]+)", log)
    fatal = status == "process-timeout" and hp and lost and float(lost[1]) >= hp[0] - 0.001
    if status == "death" or (hp and hp[-1] <= 0) or fatal:
        outcome = "death"
        if hp and hp[-1] > 0:
            damage = round(damage + hp[-1], 3)
    # Re-analyse old manifests consistently. Reaching an invisible
    # teleport marker is not a usable door arrival.
    if case and hidden_marker(case["route"].get("record", "")) and outcome not in ("death", "engine-error"):
        outcome, status = "setup", "hidden-marker"
    if case and "restart" in case and rows and outcome not in ("death", "engine-error"):
        water = rows[0]["swimming"] == "1"
        actual, expected = coordinates(rows[0]), case["route"]["start"]
        if (water != (case["restart"] == "swim") or (not water and rows[0]["ground"] != "1")
                or math.dist(actual, expected) > 32):
            outcome, status = "setup", "invalid-restart"
        elif "offset" in case and (rows[0]["submerged"] == "1"
                                   or math.dist(actual[:2], expected[:2]) >= math.hypot(*case["offset"]) / 2):
            # A door or slope can push the player back to the original spot.
            outcome, status = "setup", "invalid-offset"
    # A failed sidestep or a successful detour can end before the trace
    # reaches five seconds. Count only recovery caused by lost progress.
    wading = log.count("autowalk wading approach ")
    exits = log.count("autowalk wading exit detour clear=1")
    surface = re.findall(r"autowalk surface obstruction .*?\bdetour=(\d+)\b", log)
    stalled = wading > 0 or exits > 0 or bool(surface) or any(s in log for s in (
        "autowalk recovery stall ", "autowalk recovery reversal ", "crossing stalled",
        "crossing detour on dry approach", "autowalk step-charge stopped:", "autowalk progress check ",
        "autowalk stuck", "no progress"))
    # Tile generation, speech and knockback before the first movement
    # command are different from a character trying to move and getting stuck.
    first_command = None
    anchor = None
    longest = 0
    for row in rows:
        if row["active"] != "1" or row["prompt"] == "1" or row.get("loading") == "1":
            anchor = None
            continue
        if first_command is None:
            if not (float(row.get("forward", 1)) or float(row.get("side", 0)) or row["jump"] == "1"):
                continue
            first_command = float(row["seconds"])
        p = coordinates(row)
        if anchor is None or math.dist(anchor[0], p) > 16:
            anchor = (p, float(row["seconds"]))
        longest = max(longest, float(row["seconds"]) - anchor[1])
    reason = reasons[-1] if reasons else stops[-1][0] if stops else ""
    if not reason and outcome in ("refusal", "stop"):
        failure = r"autowalk (?:route failed|stopped short|crossing changed|step-charge stopped:[^\n]*?)"
        failures = re.findall(failure + r" reason=(\w+)", log)
        if failures:
            reason = failures[-1]
    if outcome != "arrival" and not reason and details and "result=refused" in details[-1]:
        match = re.search(r"reason=(\w+)", details[-1])
        reason = match.group(1) if match else ""
    if outcome == "setup":
        reason = ""
    if outcome == "stop" and status in ("dialogue-opened", "menu-opened"):
        reason = status
    # A failed confirmation or a later failed replan is a stop, even
    # when the character has not moved since the first offer.
    prompts = log.count("autowalk crossing offered ")
    started = prompts or first_command is not None or stops or "autowalk crossing confirmed" in log
    if outcome == "refusal" and started:
        outcome = "stop"
    elif outcome == "stop" and not started and reason and reason != status and "autowalk route failed" in log:
        outcome = "refusal"
    ground = re.findall(r"autowalk ground search (.*)", log)
    ground_costs = [int(n) for line in ground for n in re.findall(r"\bms=(\d+)\b", line)]
    costs = [int(n) for line in details for n in re.findall(r"\bms=(\d+)\b", line)] + ground_costs
    connected = [line for line in ground if re.search(r"\bconnected=1\b", line)]
    events = re.findall(r"autowalk (crossing confirmed|diving)\b(.*)", log)
    confirmations = [line for event, line in events if event == "crossing confirmed"]
    # Do not count checked candidates as committed crossings. A player
    # can cancel a proposal or the map can change during confirmation.
    def total(lines, key):
        return sum(int(n) for line in lines for n in re.findall(rf"\b{key}=(\d+)\b", line))

    descents = re.findall(r"autowalk dry descent checked=(.*)", log)
    rechecks = re.findall(r"autowalk rechecked dry descent (.*)", log)
    banks = re.findall(r"autowalk water descent (.*)", log)
    lower = re.findall(r"autowalk lower bank (.*)", log)
    # A decision without an underwater search logs a placeholder distance.
    # Retain a real zero only when the search reached the goal.
    distances = [float(n) for line in details if re.search(r"\bdiveExpanded=[1-9]\d*\b", line)
                 for n in re.findall(r"\bdiveClosest=([0-9.e+-]+)\b", line)]
    lengths = [float(n) for n in re.findall(r"autowalk long detour .*?length=([0-9.e+-]+)", log)]
    approaches = [float(n) for line in confirmations for n in re.findall(r"\bapproach=([0-9.e+-]+)", line)]
    # Only current profiles distinguish a map pause from stationary frames.
    # Trace samples estimate the time to the next tick, not wall-clock load.
    map_seconds = None
    if rows and "loading" in rows[0]:
        map_seconds = round(sum(float(b["seconds"]) - float(a["seconds"]) for a, b in zip(rows, rows[1:])
                                if a["loading"] == "1"), 3)
    risks = [risk for line in confirmations for risk in re.findall(r"\brisk=([\w-]+)", line)]
    # Attacks during placement can leave two otherwise identical starts
    # with different health. Preserve them separately from later hits.
    earlier, ready, later = log.partition("Collision safety ready")
    advancing = case and "advance" in case["route"].get("crossings", ())
    return dict(outcome=outcome, status=status, seconds=elapsed, engine_exit=code, damage=damage,
                hit_before_offer=log.count("autowalk hit before offer "),
                prompt_change=None if advancing else prompt_change(rows),
                first_health=hp[0] if hp else None,
                pre_monitor_hits=earlier.count("Collision combat hit") if ready else 0,
                confirmed_risk=confirmed_damage(events), accepted_risks=risks,
                spells_during_loss=[dict(spell=s, caster=c) for s, c in spells],
                first_command=first_command, max_search_ms=max(costs, default=None),
                total_search_ms=sum(costs) if costs else None,
                refreshes=sum("result=refresh " in line for line in details),
                fine_steps=sum(int(n) for line in details for n in re.findall(r"\bfineSteps=(\d+)\b", line)),
                updated_goal="autowalk found walk after projecting the updated destination" in log,
                map_loading=outcome in ("refusal", "stop") and "autowalk incomplete map reason=" in log,
                detour_waits=log.count("autowalk waiting for detour tiles"),
                map_pauses=log.count("autowalk map pause=1"), map_seconds=map_seconds,
                map_wall_seconds=map_pause_duration(log) if "autowalk map pause=" in log else None,
                longest_detour=max(lengths, default=None), longest_approach=max(approaches, default=None),
                attack_pauses=log.count("autowalk detour paused health="),
                attack_resumes=log.count("autowalk detour continued health="),
                route_rejoins=log.count("autowalk rejoining route after blocked detour"),
                last_riser="autowalk last riser " in log,
                descent_probes=total(descents, "forecasts"), dry_landings=total(descents, "landings"),
                descent_rechecks=len(rechecks), descent_reconnected=total(rechecks, "connected"),
                rim_probes=total(descents, "rims"), sill_probes=total(descents, "sills"),
                tight_sills=total(descents, "tightSills"), unstable_landings=total(descents, "unstable"),
                dry_descents=total(confirmations, "dryDescent"), water_descents=total(confirmations, "waterDescent"),
                bank_probes=total(details, "bankProbes"), bank_adjustments=total(details, "bankAdjustments"),
                bank_entries=total(details, "bankSteps"), bank_steps=total(confirmations, "bankStep"),
                bank_forecasts=total(banks, "forecasts"), bank_landings=total(banks, "landings"),
                bank_connections=total(banks, "connected"), lower_banks=total(lower, "banks"),
                lower_drops=total(lower, "drops"), water_entries=total(details, "entries"),
                expanded_water=total(details, "expandedWater"), dive_obstacles=total(details, "diveObstacles"),
                dive_closest=min(distances, default=None),
                dive_origins=total(details, "diveOrigins"), dive_expanded=total(details, "diveExpanded"),
                dive_limited=bool(total(details, "diveLimited")),
                dive_turns=total(confirmations, "diveTurns"),
                swim_stalls=len(surface), swim_rejoins=sum(int(n) > 0 for n in surface),
                replaced_turns=sum(map(int, re.findall(r"autowalk recovery stall detour .*?\breplaced=(\d+)\b", log))),
                blocked_detours=log.count("autowalk rechecking route after blocked detour"),
                shore_waits=log.count("autowalk waiting for shore tiles"),
                shore_rechecks=log.count("autowalk rechecking swim after navigation update"),
                channel_guides=sum(int(n) for line in details for n in re.findall(r"\bchannels=(\d+)\b", line)),
                goal_detour=bool(re.search(r"autowalk mesh from goal .*?\bconnected=1\b", log)),
                ground_searches=len(ground), ground_ms=sum(ground_costs) if ground_costs else None,
                ground_route=bool(connected),
                local_checks=sum("local=1 " in line for line in ground),
                local_route=any("local=1 " in line for line in connected),
                ground_join=any(re.search(r"\bjoined=[1-9]\d*\b", line) for line in connected),
                ground_limited=any("limited=1" in line for line in ground),
                wider_turns=log.count("autowalk wider turn "),
                limited=any("limited=1" in line for line in details + ground),
                blocked_steps=blocked_steps(details) if outcome in ("refusal", "stop") else {},
                reason=reason, check=stops[-1][1] if stops else "", decision=details[-1] if details else "",
                loaded=loaded, searches=len(details) + len(ground),
                first_position=coordinates(rows[0]) if rows else None,
                last_position=coordinates(rows[-1]) if rows else None,
                combat_hits=(later if ready else log).count("Collision combat hit"), stalled=stalled or longest >= 5,
                stationary=round(longest, 3), wading_approaches=wading, wading_exits=exits,
                tread_checks=log.count("autowalk reached detour tread "),
                step_hops=log.count("autowalk recovery step hop "),
                approach_rechecks=log.count("autowalk rechecking approach from actual footing"),
                final_step_reach="autowalk within reach at final step " in log,
                blocked_reach="autowalk within reach while blocked " in log,
                deflected_approaches=total(details, "deflectedApproaches"),
                retry_jumps=len(re.findall(r"autowalk recovery (?:stall|reversal) jump\b", log)),
                prompts=prompts, confirmed=len(confirmations),
                swam=any(row["swimming"] == "1" for row in rows) or "Collision swimming" in log,
                water_detours=log.count("autowalk walking around deep water "),
                water_rechecks=log.count("autowalk rechecking before deep water "),
                unconfirmed_swim=outcome != "setup" and unconfirmed_swim(rows, log),
                swim_after_stop=swim_after_stop(rows, log),
                submerged=any(row.get("submerged") == "1" for row in rows),
                jumped=any(row["jump"] == "1" for row in rows))


# Separate content names keep unlike replays out of paired results.
CALM_SCRIPTS = {
    "calm-creatures": ("explore-calm.omwscripts", "CREATURE"),
    "calm-actors": ("explore-calm-actors.omwscripts", "CREATURE, NPC"),
}


def explore(args):
    engine = args.engine.resolve(strict=True)
    manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
    cases = manifest["cases"]
    if args.keys:
        wanted = set(args.keys)
        cases = [c for c in cases if c["key"] in wanted]
        if {c["key"] for c in cases} != wanted:
            raise ValueError("Unknown journey key")
    cases = cases[:args.limit]
    if not cases or len({c["key"] for c in cases}) != len(cases):
        raise ValueError("Expected distinct journeys")
    if args.timeout is not None:
        if not 1 <= args.timeout <= 3600:
            raise ValueError("Expected 1 to 3600 seconds per walk")
        # Store the override in the played route. A longer replay cannot
        # silently replace a timed-out journey in a matched comparison.
        cases = [dict(c, route=dict(c["route"], timeout=args.timeout)) for c in cases]
    args.output.mkdir(parents=True, exist_ok=True)
    run = Path(tempfile.mkdtemp(prefix="explore-", dir=args.output.resolve()))
    print("Results in", run, flush=True)
    manifest = dict(manifest, cases=cases, engine=hashlib.sha256(engine.read_bytes()).hexdigest(),
                    actor_mode=args.actor_mode)
    keep = args.actor_mode == "keep-actors"
    data = fixture(run, "explore", 0, monitor=True, clear_fish=not keep, keep_actors=keep)
    if args.actor_mode in CALM_SCRIPTS:
        filename, targets = CALM_SCRIPTS[args.actor_mode]
        shutil.copyfile(Path(__file__).with_name("calm.lua"), data / "scripts" / "calm.lua")
        (data / filename).write_text(f"{targets}: scripts/calm.lua\n", encoding="utf-8")
    for case in cases:
        key = case["key"]
        if not re.fullmatch("[0-9a-f]{16}", key):
            raise ValueError("Expected a 16-digit hex key")
        save(run / f"{key}.json", case["route"])
    save(run / "manifest.json", manifest)
    return run_cases(run, engine, manifest, args.jobs)


def resume(args):
    run = args.run.resolve(strict=True)
    engine = args.engine.resolve(strict=True)
    manifest = json.loads((run / "manifest.json").read_text(encoding="utf-8"))
    if manifest["engine"] != hashlib.sha256(engine.read_bytes()).hexdigest():
        raise ValueError("Resume requires the original engine build")
    return run_cases(run, engine, manifest, args.jobs)


def run_cases(run, engine, manifest, jobs):
    # Reuse the original scripts, including creature settings, on resume.
    data = run / "fixtures" / "explore"
    keep = manifest.get("actor_mode") == "keep-actors"
    if not (data / fixture_manifest(keep)).is_file():
        raise ValueError(f"{run}: missing test fixture")
    config, settings = options(data, "off1", None, keep_actors=keep)
    config += "random-seed=19\n"
    # Older runs recorded the control only through the saved scripts.
    for mode, (filename, _) in CALM_SCRIPTS.items():
        enabled = (data / filename).is_file()
        if "actor_mode" in manifest and enabled != (manifest["actor_mode"] == mode):
            raise ValueError(f"{run}: saved actor settings differ from manifest")
        if enabled:
            config += f"content={filename}\n"
    settings += "[Navigator]\nwrite to navmeshdb = false\n"
    rows, routes = [], []
    by_key = {case["key"]: case for case in manifest["cases"]}
    if not by_key or len(by_key) != len(manifest["cases"]):
        raise ValueError("Expected distinct journeys")
    for key, case in by_key.items():
        if not re.fullmatch("[0-9a-f]{16}", key):
            raise ValueError("Expected a 16-digit hex key")
        route = read_route(run / f"{key}.json")
        if route != case["route"]:
            raise ValueError(f"{key}: route changed")
        profile = run / key
        if not profile.exists():
            routes.append((key, route))
            continue
        # A worker can finish after the summary writer encounters an error.
        # Keep every completed result, including deaths and engine errors.
        record = profile / "evidence.json"
        if not record.is_file():
            raise ValueError(f"{profile}: unfinished profile, move it aside before resuming")
        previous = json.loads(record.read_text(encoding="utf-8"))
        if previous["key"] != key or read_route(profile / "route.json") != route:
            raise ValueError(f"{key}: profile does not match the manifest")
        result = previous["status"], previous["seconds"], previous["engine_exit"]
        rows.append(dict(key=key, **evidence(profile, result, case)))

    if rows:
        print("Recovered", len(rows), "completed journeys, remaining", len(routes), flush=True)
        save(run / "summary.json", rows)

    def check(item):
        key, route = item
        profile = run / key
        result = run_route(engine, profile, route, False, config=config, settings=settings)
        row = dict(key=key, **evidence(profile, result, by_key[key]))
        save(profile / "evidence.json", row)
        return row

    def record(future):
        row = future.result()
        rows.append(row)
        save(run / "summary.json", rows)
        print(len(rows), row["key"], row["status"], row["reason"], row["damage"], flush=True)

    # Keep only the running profiles in the pool. On interruption there
    # must be no backlog of games still waiting to launch during shutdown.
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        active = set()
        for item in routes:
            if len(active) == jobs:
                finished = next(as_completed(active))
                active.remove(finished)
                record(finished)
            if shutil.disk_usage(run).free < 2 * 1024**3:
                break
            active.add(pool.submit(check, item))
        for finished in as_completed(active):
            record(finished)
    if len(rows) < len(by_key):
        raise OSError(f"Less than 2 GiB free. Saved {len(rows)} of {len(by_key)} journeys. "
                      f'When there is room, use resume "{run}" --engine "{engine}".')
    print(Counter(r["outcome"] for r in rows))
    check_content(manifest["content"], rows)
    return int(any(r["outcome"] in ("setup", "death", "engine-error") or r["retry_jumps"] or r["unconfirmed_swim"]
                   for r in rows))


def check_content(sources, rows):
    # The generation input selects destinations. The installed profile
    # determines what is actually loaded, including additional scripts.
    orders = {tuple(r["loaded"]) for r in rows if r["outcome"] not in ("setup", "engine-error")}
    if not orders:
        # A bad placement can prevent every walk from starting even
        # though the game loaded all the requested plugins correctly.
        orders = {tuple(r["loaded"]) for r in rows if r["outcome"] == "setup"}
        if not orders or orders == {()}:
            raise ValueError("No usable journeys or load order. Check setup and engine errors in summary.json")
    if len(orders) != 1:
        raise ValueError("Missing or inconsistent game load order across journeys")
    loaded, = orders
    wanted = [s.casefold() for s in sources]
    if not loaded or [s.casefold() for s in loaded if s.casefold() in wanted] != wanted:
        raise ValueError("Sampled plugins are missing or out of order in OpenMW")
    return loaded


def load_run(run):
    manifest = json.loads((run / "manifest.json").read_text(encoding="utf-8"))
    rows = json.loads((run / "summary.json").read_text(encoding="utf-8"))
    cases = {case["key"]: case for case in manifest["cases"]}
    if (len(cases) != len(manifest["cases"]) or len(cases) != len(rows)
            or set(cases) != {row["key"] for row in rows}):
        raise ValueError(f"{run}: incomplete or duplicate journeys")
    paired = {}
    for row in rows:
        key = row["key"]
        if not re.fullmatch("[0-9a-f]{16}", key):
            raise ValueError(f"{run}: invalid journey key")
        if read_route(run / key / "route.json") != cases[key]["route"]:
            raise ValueError(f"{key}: recorded route differs from manifest")
        # Use the same evidence rules on both builds, including older test
        # engines which hung on the death screen after logging zero health.
        result = row["status"], row["seconds"], row["engine_exit"]
        paired[key] = cases[key], dict(key=key, **evidence(run / key, result, cases[key]))
    loaded = check_content(manifest["content"], [row for _, row in paired.values()])
    for _, row in paired.values():
        del row["loaded"]
    return loaded, paired


TIMINGS = {
    "total_search_ms": ("Total search time", 0.001),
    "max_search_ms": ("Longest individual search", 0.001),
    "map_wall_seconds": ("Time paused for map data", 1),
    "first_command": ("First movement on trace clock", 1),
}


def timings(rows, keys, before=None):
    """Report each duration only where it was measured, on both runs for a comparison."""
    def distribution(values):
        ordered = sorted(values)
        return dict(median=median(ordered), p95=ordered[math.ceil(0.95 * len(ordered)) - 1])

    result = {}
    for field in TIMINGS:
        samples = [k for k in keys if rows[k][1].get(field) is not None
                   and (before is None or before[k][1].get(field) is not None)]
        if samples:
            entry = dict(count=len(samples), current=distribution(rows[k][1][field] for k in samples))
            if before is not None:
                entry["earlier"] = distribution(before[k][1][field] for k in samples)
            result[field] = entry
    return result


def summarize(rows):
    by_area = defaultdict(Counter)
    by_terrain = defaultdict(Counter)
    reasons = defaultdict(list)
    damage, stalls = [], []
    frequent_blocks = defaultdict(list)
    offsets = defaultdict(dict)
    for key, (case, row) in rows.items():
        outcome = row["outcome"]
        if "offset" in case:
            offsets[case["parent"]].setdefault(outcome, []).append(key)
        by_area[case["plugin"]][outcome] += 1
        by_terrain[case["group"]][outcome] += 1
        if outcome != "arrival":
            reasons[row["reason"] or row["status"]].append(key)
        if checks := row.get("blocked_steps"):
            frequent_blocks[max(checks, key=checks.get)].append(key)
        if row["damage"]:
            damage.append(key)
        if row["stalled"]:
            stalls.append(key)
    return dict(journeys=len(rows), start_cells=len({start_cell(c) for c, _ in rows.values()}),
                outcomes=Counter(r["outcome"] for _, r in rows.values()), sources=by_area, terrain=by_terrain,
                reasons=reasons, frequent_blocks=frequent_blocks, damage=damage, stalls=stalls, offsets=offsets,
                recovered_stalls=[k for k in stalls if rows[k][1]["outcome"] == "arrival"],
                replaced_turns=[k for k, (_, r) in rows.items() if r.get("replaced_turns")],
                blocked_detours=[k for k, (_, r) in rows.items() if r.get("blocked_detours")],
                limited=[k for k, (_, r) in rows.items() if r.get("limited")],
                refreshed=[k for k, (_, r) in rows.items() if r.get("refreshes")],
                refined_starts=[k for k, (_, r) in rows.items() if r.get("fine_steps")],
                submerged=[k for k, (_, r) in rows.items() if r.get("submerged")],
                water_detours=[k for k, (_, r) in rows.items() if r.get("water_detours")],
                water_rechecks=[k for k, (_, r) in rows.items() if r.get("water_rechecks")],
                unconfirmed_swims=[k for k, (_, r) in rows.items() if r.get("unconfirmed_swim")],
                swims_after_stop=[k for k, (_, r) in rows.items() if r.get("swim_after_stop")],
                arrived_after_swim=[k for k, (_, r) in rows.items() if r.get("swam") and r["outcome"] == "arrival"],
                goal_detours=[k for k, (_, r) in rows.items() if r.get("goal_detour")],
                ground_routes=[k for k, (_, r) in rows.items() if r.get("ground_route")],
                local_routes=[k for k, (_, r) in rows.items() if r.get("local_route")],
                ground_joins=[k for k, (_, r) in rows.items() if r.get("ground_join")],
                map_pauses=[k for k, (_, r) in rows.items() if r.get("map_pauses")],
                hits_before_offers=[k for k, (_, r) in rows.items() if r.get("hit_before_offer")],
                prompt_changes=[k for k, (_, r) in rows.items() if r.get("prompt_change")],
                long_detours=[k for k, (_, r) in rows.items() if r.get("longest_detour")],
                attack_pauses=[k for k, (_, r) in rows.items() if r.get("attack_pauses")],
                attack_resumes=[k for k, (_, r) in rows.items() if r.get("attack_resumes")],
                route_rejoins=[k for k, (_, r) in rows.items() if r.get("route_rejoins")],
                last_risers=[k for k, (_, r) in rows.items() if r.get("last_riser")],
                dry_descents=[k for k, (_, r) in rows.items() if r.get("dry_descents")],
                water_descents=[k for k, (_, r) in rows.items() if r.get("water_descents")],
                bank_steps=[k for k, (_, r) in rows.items() if r.get("bank_steps")],
                dive_searches=[k for k, (_, r) in rows.items() if r.get("dive_expanded")],
                angled_dives=[k for k, (_, r) in rows.items() if r.get("dive_turns")],
                swim_stalls=[k for k, (_, r) in rows.items() if r.get("swim_stalls")],
                swim_rejoins=[k for k, (_, r) in rows.items() if r.get("swim_rejoins")],
                ground_limits=[k for k, (_, r) in rows.items() if r.get("ground_limited")],
                wider_turns=[k for k, (_, r) in rows.items() if r.get("wider_turns")],
                updated_goals=[k for k, (_, r) in rows.items() if r.get("updated_goal")],
                map_loading=[k for k, (_, r) in rows.items() if r.get("map_loading")],
                waited_for_detour=[k for k, (_, r) in rows.items() if r.get("detour_waits")],
                waited_for_shore=[k for k, (_, r) in rows.items() if r.get("shore_waits")],
                rechecked_shore=[k for k, (_, r) in rows.items() if r.get("shore_rechecks")],
                channel_guides=[k for k, (_, r) in rows.items() if r.get("channel_guides")],
                timings=timings(rows, [k for k, (_, r) in rows.items()
                                      if r["outcome"] not in ("setup", "engine-error")]),
                slowest_searches=sorted(((r["max_search_ms"], k) for k, (_, r) in rows.items()
                                         if r.get("max_search_ms") is not None), reverse=True)[:10],
                combat=[k for k, (_, r) in rows.items() if r.get("combat_hits")],
                pre_monitor_hits=[k for k, (_, r) in rows.items() if r.get("pre_monitor_hits")],
                spells_during_loss=[k for k, (_, r) in rows.items() if r.get("spells_during_loss")],
                wading_approaches=[k for k, (_, r) in rows.items() if r.get("wading_approaches")],
                wading_exits=[k for k, (_, r) in rows.items() if r.get("wading_exits")],
                tread_checks=[k for k, (_, r) in rows.items() if r.get("tread_checks")],
                step_hops=[k for k, (_, r) in rows.items() if r.get("step_hops")],
                approach_rechecks=[k for k, (_, r) in rows.items() if r.get("approach_rechecks")],
                final_step_reach=[k for k, (_, r) in rows.items() if r.get("final_step_reach")],
                blocked_reach=[k for k, (_, r) in rows.items() if r.get("blocked_reach")],
                deflected_approaches=[k for k, (_, r) in rows.items() if r.get("deflected_approaches")],
                retry_jumps=[k for k, (_, r) in rows.items() if r.get("retry_jumps")],
                damage_without_hit=[k for k, (_, r) in rows.items() if r["damage"] and not r.get("combat_hits")],
                over_estimate=[k for k, (_, r) in rows.items()
                               if r["damage"] and not r.get("combat_hits") and r.get("confirmed_risk") is not None
                               and r["damage"] > r["confirmed_risk"] + 0.01],
                deaths=[k for k, (_, r) in rows.items() if r["outcome"] == "death"])


def compare(before, after):
    changes = defaultdict(list)
    for key, (case, row) in after.items():
        if key not in before or case["route"] != before[key][0]["route"]:
            raise ValueError(f"{key}: no identical baseline route")
        old = before[key][1]
        # A crash can happen before a first trace row. Flag it even
        # when there is no position to compare for movement outcomes.
        if row["outcome"] == "engine-error" and old["outcome"] not in ("setup", "engine-error"):
            changes["new_engine_errors"].append(key)
        if row["outcome"] == "death" and old["outcome"] not in ("setup", "engine-error", "death"):
            changes["new_deaths"].append(key)
        if (old["outcome"] in ("setup", "engine-error") or row["outcome"] == "setup" or not old["first_position"]
                or not row["first_position"] or math.dist(old["first_position"], row["first_position"]) > 32):
            changes["excluded"].append(key)
            continue
        if row.get("first_health") != old.get("first_health"):
            changes["different_health"].append(key)
        if (row["outcome"] == "arrival") != (old["outcome"] == "arrival"):
            changes["gained" if row["outcome"] == "arrival" else "lost"].append(key)
        if row["damage"] is not None and old["damage"] is not None and row["damage"] > old["damage"]:
            changes["more_damage"].append(key)
        if row["stalled"] and not old["stalled"]:
            changes["new_stalls"].append(key)
    return changes


# Use the same horizontal distances as the spoken scan. Height and
# the length of the path actually walked can differ substantially.
UNITS_PER_METRE = 69.99
DISTANCE_BANDS = ("Under 50 m", "50 to under 100 m", "100 m and above")


def distance_band(route):
    if "start" not in route or "target" not in route:
        return None
    distance = math.dist(route["start"][:2], route["target"][:2])
    if distance < 50 * UNITS_PER_METRE:
        return DISTANCE_BANDS[0]
    if distance < 100 * UNITS_PER_METRE:
        return DISTANCE_BANDS[1]
    return DISTANCE_BANDS[2]


def matched_outcomes(before, rows):
    changes = compare(before, rows)
    transitions = {}
    by_distance = {}
    earlier, updated = Counter(), Counter()
    matched = sorted(rows.keys() - set(changes.get("excluded", [])))
    for key in matched:
        old = before[key][1]["outcome"]
        new = rows[key][1]["outcome"]
        earlier[old] += 1
        updated[new] += 1
        transitions.setdefault(old, {}).setdefault(new, []).append(key)
        case = rows[key][0]
        if band := distance_band(case["route"]):
            pair = by_distance.setdefault(band, {}).setdefault(case["group"], dict(before=Counter(), after=Counter()))
            pair["before"][old] += 1
            pair["after"][new] += 1
    return dict(before=earlier, after=updated, changes=changes, transitions=transitions, by_distance=by_distance,
                timings=timings(rows, matched, before))


def replay_cases(rows, result):
    """Keep regressions and safety incidents, then one example of each refusal or stop."""
    changes = result.get("comparison", {}).get("changes", {})
    selected = {}
    for group in ("lost", "new_engine_errors", "new_deaths", "retry_jumps", "unconfirmed_swims", "deaths",
                  "prompt_changes", "over_estimate", "swims_after_stop", "new_stalls", "stalls"):
        for key in sorted(changes.get(group, result.get(group, ()))):
            selected.setdefault(key, group)

    # Keep one successful control when a nearby position did not work.
    for family in result.get("offsets", {}).values():
        if family.get("arrival") and set(family) - {"arrival", "setup", "engine-error"}:
            selected.setdefault(min(family["arrival"]), "nearby arrival")

    # Getting as far as a proposal can hide an initial refusal without
    # getting the player to the destination. Retain every such stop.
    prior = result.get("comparison", {}).get("transitions", {}).get("refusal", {})
    for outcome in ("stop", "timeout", "miss"):
        for key in sorted(prior.get(outcome, ())):
            selected.setdefault(key, "earlier refusal")

    # Make the sample independent of the order in which the workers finished.
    # A failed continuation is particularly useful. Its parent already arrived.
    represented = set()
    for key in sorted(rows, key=lambda k: (k not in selected, k)):
        case, row = rows[key]
        outcome = row["outcome"]
        if outcome in ("arrival", "setup"):
            continue
        reason = row["reason"] or row["status"]
        checks = row.get("blocked_steps", {})
        signature = outcome, reason, row["check"], max(checks, key=checks.get, default="")
        if outcome == "engine-error" or "restart" in case or signature not in represented:
            selected.setdefault(key, reason)
        represented.add(signature)
    return [dict(rows[key][0], review=reason) for key, reason in selected.items()]


def actor_settings(loaded):
    """Use the scripts that actually loaded, including for earlier runs."""
    if fixture_manifest(True) in loaded:
        return "keep-actors"
    for mode, (filename, _) in CALM_SCRIPTS.items():
        if filename in loaded:
            return mode
    return None


def overview(result, replay):
    """Provide a short, navigable review alongside the raw statistics."""
    lines = ["# Auto-walk exploration", "",
             f'This run tested {result["journeys"]} journeys from {result["start_cells"]} start cells. '
             "The sample includes routes that may be impossible. It measures these journeys only.", ""]
    if "actor_mode" in result:
        mode = result["actor_mode"]
        if mode == "keep-actors":
            lines += ["The fixture left other actors alone, including slaughterfish.", ""]
        else:
            lines += ["The fixture cleared slaughterfish and creatures in selected dungeons.", ""]
            if mode in CALM_SCRIPTS:
                actors = "creatures and NPCs" if mode == "calm-actors" else "creatures"
                lines += [f"The fixture also set Fight to zero for {actors}.", ""]
        if mode:
            lines += [f"Include `--{mode}` when replaying with these settings.", ""]
    if "comparison" in result:
        comparison = result["comparison"]
        changes = comparison["changes"]
        before, after = comparison["before"], comparison["after"]
        lines += ["## Matched journeys", ""]
        if after:
            lines += [f'{sum(after.values())} comparable starts. {len(changes.get("excluded", []))} excluded. '
                      f'{len(changes.get("gained", []))} arrivals gained and {len(changes.get("lost", []))} lost.', "",
                      "| Outcome | Earlier | This run |", "| --- | --- | --- |"]
            for name in sorted(before.keys() | after.keys()):
                lines.append(f"| {name} | {before.get(name, 0)} | {after.get(name, 0)} |")
        else:
            lines.append("No comparable starts. Check both runs for setup failures, engine errors and start positions.")
        lines.append("")
        if bands := comparison.get("by_distance"):
            lines += ["### Matched journeys by distance and terrain", "",
                      "Distances are horizontal between the endpoints. A short climb can take a long detour. "
                      "Terrain labels describe the direct line. They cannot establish whether a walk is possible.", ""]
            for band in DISTANCE_BANDS:
                if band not in bands:
                    continue
                lines += [f"#### {band}", "",
                          "| Terrain | Matched | Earlier arrivals | Arrivals | Earlier refusals | Refusals | Stops |",
                          "| --- | --- | --- | --- | --- | --- | --- |"]
                for group, pair in sorted(bands[band].items()):
                    old, new = pair["before"], pair["after"]
                    lines.append(f'| {group} | {sum(new.values())} | {old.get("arrival", 0)} | '
                                 f'{new.get("arrival", 0)} | {old.get("refusal", 0)} | '
                                 f'{new.get("refusal", 0)} | {new.get("stop", 0)} |')
                lines.append("")
        prior = comparison.get("transitions", {}).get("refusal")
        if prior:
            lines += ["### What happened to previously refused journeys", ""]
            lines += [f"- {outcome.capitalize()} ({len(keys)})" for outcome, keys in sorted(prior.items())]
            lines += ["", "A stop after an offer or movement still falls short of arrival.", ""]
        if changes.get("different_health"):
            lines += [f'{len(changes["different_health"])} matched journeys started with different health. '
                      'These remain in the comparison. See `different_health` in the full report.', ""]
    if result.get("timings"):
        lines += ["## Waiting and searching", "",
                  "Seconds per journey where recorded. Each comparison requires both measurements. "
                  "Map pauses can include searches. The trace clock can miss time spent in a blocking search. "
                  "Do not add the intervals together.", ""]
        for group, heading in ((result.get("comparison", {}), "Matched journeys only"),
                               (result, "All journeys with measurements")):
            if not group.get("timings"):
                continue
            lines += [f"### {heading}", ""]
            if group is result:
                runs = ("current",)
                lines += ["| Interval | Journeys | Median | 95th percentile |", "| --- | --- | --- | --- |"]
            else:
                runs = ("earlier", "current")
                lines += ["| Interval | Journeys | Earlier median | Median | Earlier 95th | 95th percentile |",
                          "| --- | --- | --- | --- | --- | --- |"]
            for field, values in group["timings"].items():
                label, scale = TIMINGS[field]
                cells = [f'{values[run][stat] * scale:.2f}' for stat in ("median", "p95") for run in runs]
                lines.append(f'| {label} | {values["count"]} | ' + " | ".join(cells) + " |")
            lines.append("")
    if offsets := result.get("offsets"):
        mixed = sum("arrival" in f and bool(set(f) - {"arrival", "setup", "engine-error"}) for f in offsets.values())
        lines += ["## Nearby starts", "",
                  f"These variants come from {len(offsets)} original journeys. "
                  f"{mixed} had both an arrival and a failed trip from nearby positions. "
                  "See `offsets` in the full report for the groups and `first_position` for actual starts.", ""]
    counts = result["outcomes"]
    lines += ["## All journeys", ""]
    lines += [f"- {name.capitalize()} ({n})" for name, n in sorted(counts.items())]
    lines += ["", "## Movement and health", ""]
    for key, name in (("limited", "Reached a search limit"), ("goal_detours", "Found a detour from the target end"),
                      ("ground_routes", "Found a walking route from an alternative approach"),
                      ("local_routes", "Found a walking route before waiting for more distant tiles"),
                      ("ground_joins", "Connected separate walking areas on foot"),
                      ("map_pauses", "Paused for map data before moving"),
                      ("hits_before_offers", "Recorded a combat hit before announcing a crossing"),
                      ("prompt_changes", "Movement input or player changes during a decision"),
                      ("long_detours", "Announced a long outdoor detour"),
                      ("attack_pauses", "Paused on a detour after a hit at low health"),
                      ("attack_resumes", "Chose to continue after a combat pause"),
                      ("route_rejoins", "Rejoined the planned route beyond a blocked turn"),
                      ("last_risers", "Adjusted the approach to a final step"),
                      ("dry_descents", "Confirmed a descent between areas of dry ground"),
                      ("water_descents", "Confirmed a descent into water with a checked landing"),
                      ("bank_steps", "Confirmed a short step from a bank into swimming depth"),
                      ("dive_searches", "Searched for an underwater passage"),
                      ("angled_dives", "Confirmed a dive with intermediate turns"),
                      ("swim_stalls", "Met an obstruction during a surface swim"),
                      ("swim_rejoins", "Planned a local correction on the same swim"),
                      ("ground_limits", "Reached a limit while looking for an alternative approach"),
                      ("wider_turns", "Tried a wider turn after stalling"),
                      ("updated_goals", "Found a walk after the destination area loaded"),
                      ("map_loading", "Stopped while the local map was still loading"),
                      ("waited_for_detour", "Waited for more terrain to load"),
                      ("waited_for_shore", "Waited for terrain while at the water surface"),
                      ("rechecked_shore", "Checked for a bank again as the map loaded"),
                      ("channel_guides", "Reused a swim to look for a way onward from the bank"),
                      ("wading_exits", "Tried a walking detour while leaving the water"),
                      ("refined_starts", "Tried shorter steps near the start"),
                      ("submerged", "Went under water"), ("arrived_after_swim", "Arrived after swimming"),
                      ("water_detours", "Found a walking detour around deep water"),
                      ("water_rechecks", "Checked the route again before entering deep water"),
                      ("unconfirmed_swims", "Swam before the approved entry or outside a confirmed water crossing"),
                      ("swims_after_stop", "Crossed the swim threshold again after stopping in water"),
                      ("stalls", "Stalled, including recoveries"),
                      ("recovered_stalls", "Arrived after a stall"),
                      ("replaced_turns", "Planned a detour around a blocked turn"),
                      ("blocked_detours", "Rechecked the route after a detour failed"),
                      ("wading_approaches", "Tried a detour after stalling in the shallows"),
                      ("tread_checks", "Found the expected step beneath the character on a detour"),
                      ("step_hops", "Requested a measured hop onto a step"),
                      ("approach_rechecks", "Checked another approach after reaching a different height"),
                      ("final_step_reach", "Reached the target near the last point of a partial walk"),
                      ("blocked_reach", "Target in reach when an obstruction stopped progress"),
                      ("deflected_approaches", "Skipped a takeoff after testing the approach with movement"),
                      ("retry_jumps", "Generic recovery jumps"), ("damage", "Lost health"),
                      ("pre_monitor_hits", "Hits before the health monitor started"),
                      ("combat", "Recorded combat hits during monitoring"),
                      ("over_estimate", "Lost more than the confirmed estimates without a recorded combat hit")):
        lines.append(f"- {name} ({len(result[key])})")
    lines += ["", "Counts refer to journeys. Spells, combat and falls can all affect health during the same walk.", ""]
    groups = defaultdict(lambda: defaultdict(list))
    for reason, keys in result["reasons"].items():
        for key in keys:
            outcome = result["details"][key]["outcome"]
            section = outcome if outcome in ("refusal", "stop", "setup") else "other"
            groups[section][reason].append(key)
    for outcome, title in (("refusal", "Initial refusals"), ("stop", "Stops after an offer or movement"),
                           ("other", "Other outcomes"), ("setup", "Setup failures")):
        reasons = groups[outcome]
        if reasons:
            lines += [f"## {title}", ""]
            if outcome == "setup":
                lines += ["These journeys do not count as refusals. Each link opens an example game log.", ""]
            for reason, keys in sorted(reasons.items(), key=lambda pair: (-len(pair[1]), pair[0])):
                label = f"[{reason}]({min(keys)}/openmw.log)" if outcome == "setup" else reason
                lines.append(f"- {label} ({len(keys)})")
            lines.append("")
    if result["frequent_blocks"]:
        lines += ["## Most frequent failed checks", "",
                  "Each journey with a refused search contributes its most frequent failed step check. "
                  "This can include side paths. It does not establish that the route was impossible.", ""]
        for key, name in (("noSupport", "Ground outside step range"), ("steep", "Slope too steep"),
                          ("waterBlocked", "Water or blocked swimming channel"),
                          ("clearance", "Insufficient body or head clearance")):
            if keys := result["frequent_blocks"].get(key):
                lines.append(f"- {name} ({len(keys)})")
        lines.append("")
    if replay:
        lines += ["## Journeys to inspect", "",
                  "The [replay manifest](replay.json) keeps these routes and the original crossing choices. "
                  "Follow each link for the engine log.", ""]
        for case in replay:
            key = case["key"]
            row = result["details"][key]
            # Cell names are supplied by the sample's plugins.
            trip = f'{case["source"]} to {case["destination"]}'
            if case.get("room"):
                trip += f' inside {case["room"]}'
            trip = " ".join(trip.split())
            trip = re.sub(r"([\\\[\]<>_*|\x60])", r"\\\1", trip)
            why = case["review"]
            reason = row["reason"] or row["status"]
            note = why if reason == why else f"{why}, {reason}"
            if row["check"]:
                note += f', {row["check"]}'
            lines.append(f'- [{trip}]({key}/openmw.log) ({key}). {row["outcome"].capitalize()} ({note}).')
        lines.append("")
    lines.append("See the [full report](report.json) and [input manifest](manifest.json) for the recorded evidence.")
    return "\n".join(lines) + "\n"


def report(args):
    content, rows = load_run(args.run)
    result = summarize(rows)
    result["loaded"] = content
    result["actor_mode"] = actor_settings(content)
    print("Journey outcomes", dict(result["outcomes"]))
    print("Reasons", {k: len(v) for k, v in result["reasons"].items()})
    if result["frequent_blocks"]:
        print("Most frequent failed step per refused search", {k: len(v) for k, v in result["frequent_blocks"].items()})
    print("Generic recovery jumps", len(result["retry_jumps"]), "swims without a recorded water confirmation",
          len(result["unconfirmed_swims"]))
    print("Damage without a recorded hit", len(result["damage_without_hit"]),
          "above confirmed estimates", len(result["over_estimate"]))
    print("With damage", len(result["damage"]), "with stalls", len(result["stalls"]),
          "with a search limit", len(result["limited"]))
    failed = all(row["outcome"] in ("setup", "engine-error") for _, row in rows.values())
    if failed:
        print("No usable journeys. Check setup failures and engine errors in report.md")
    if args.before:
        old_content, before = load_run(args.before)
        if content != old_content:
            raise ValueError("Content lists differ")
        result["comparison"] = matched_outcomes(before, rows)
        changes = result["comparison"]["changes"]
        paired = sum(result["comparison"]["after"].values())
        print("Matched", paired, "journeys", {k: len(v) for k, v in changes.items()})
        failed = failed or not paired or any(changes.get(k) for k in ("lost", "new_deaths", "new_engine_errors"))
    result["details"] = {
        key: dict(row, cell=case["route"]["cell"], source=case["source"],
                  destination=case["destination"], group=case["group"])
        for key, (case, row) in rows.items()
    }
    save(args.run / "report.json", result)
    manifest = json.loads((args.run / "manifest.json").read_text(encoding="utf-8"))
    replay = replay_cases(rows, result)
    save(args.run / "replay.json", dict(content=manifest["content"], cases=replay))
    (args.run / "report.md").write_text(overview(result, replay), encoding="utf-8")
    print("Selected", len(replay), "journeys for replay")
    return int(failed or bool(result["retry_jumps"] or result["unconfirmed_swims"]))


def positive(s):
    n = int(s)
    if n < 1:
        raise argparse.ArgumentTypeError("expected a positive integer")
    return n


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(required=True)
    gen = commands.add_parser("generate", help="write a local manifest from TES3 plugins")
    source = gen.add_mutually_exclusive_group(required=True)
    source.add_argument("--config", type=Path, help="flat openmw.cfg")
    source.add_argument("--log", type=Path, help="local openmw.log with data directories and loaded TES3 plugins")
    source.add_argument("--content", type=Path, help="text file of ordered plugin paths, one per line")
    starts = gen.add_mutually_exclusive_group()
    starts.add_argument("--interiors", action="store_true", help="sample trips between doors in the same interior")
    starts.add_argument("--pathgrids", metavar="PLUGIN", help="sample exterior starts on the plugin's path grids")
    gen.add_argument("--exclude-starts", type=Path, action="append", default=[], metavar="MANIFEST",
                     help="exclude every starting cell from an earlier manifest, repeatable")
    gen.add_argument("--seed", type=int, default=42)
    gen.add_argument("--count", type=positive, default=300)
    gen.add_argument("manifest", type=Path)
    gen.set_defaults(action=generate)
    obj = commands.add_parser("objects", help="reuse grounded exits to reach plants, containers and ingredients")
    obj.add_argument("run", type=Path)
    obj.add_argument("manifest", type=Path)
    obj.add_argument("--count", type=positive, default=100)
    obj.add_argument("--seed", type=int, default=42)
    obj.set_defaults(action=objects)
    restart = commands.add_parser("restarts", help="create new journeys partway through successful walks and swims")
    restart.add_argument("run", type=Path)
    restart.add_argument("manifest", type=Path)
    restart.add_argument("--limit", type=positive)
    restart.set_defaults(action=restarts)
    offsets = commands.add_parser("nearby", help="repeat journeys a short distance either side of the actual start")
    offsets.add_argument("run", type=Path)
    offsets.add_argument("manifest", type=Path)
    offsets.add_argument("--keys", nargs="+", help="original journey keys (default all suitable starts)")
    offsets.add_argument("--step", type=positive, default=8, help="horizontal offset in game units (default 8)")
    offsets.set_defaults(action=nearby)
    uphill = commands.add_parser("returns", help="reverse successful downhill walks without approving hazards")
    uphill.add_argument("run", type=Path)
    uphill.add_argument("manifest", type=Path)
    uphill.add_argument("--min-rise", type=positive, default=256, help="minimum climb in game units (default 256)")
    uphill.set_defaults(action=returns)
    play = commands.add_parser("run", help="run whole journeys in the configured game")
    play.add_argument("manifest", type=Path)
    play.add_argument("--engine", type=Path, default=DEFAULT_ENGINE)
    play.add_argument("--jobs", type=positive, default=1)
    play.add_argument("--limit", type=positive)
    play.add_argument("--keys", nargs="+")
    play.add_argument("--timeout", type=positive, help="override each walk's time limit in seconds, up to 3600")
    control = play.add_mutually_exclusive_group()
    control.add_argument("--keep-actors", action="store_const", dest="actor_mode", const="keep-actors",
                         help="leave other actors alone, including slaughterfish and dungeon creatures")
    control.add_argument("--calm-creatures", action="store_const", dest="actor_mode", const="calm-creatures",
                         help="replay with creature Fight set to zero")
    control.add_argument("--calm-actors", action="store_const", dest="actor_mode", const="calm-actors",
                         help="replay with creature and NPC Fight set to zero")
    play.add_argument("--output", type=Path, default=ROOT / "build-autowalk")
    play.set_defaults(action=explore)
    again = commands.add_parser("resume", help="run only missing journeys from an interrupted batch")
    again.add_argument("run", type=Path)
    again.add_argument("--engine", type=Path, default=DEFAULT_ENGINE)
    again.add_argument("--jobs", type=positive, default=1)
    again.set_defaults(action=resume)
    summary = commands.add_parser("report", help="group outcomes and compare the same journeys")
    summary.add_argument("run", type=Path)
    summary.add_argument("--before", type=Path)
    summary.set_defaults(action=report)
    args = parser.parse_args()
    try:
        return args.action(args)
    except (OSError, ValueError) as error:
        print(error, file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("Interrupted. Keep completed profiles for resume.", file=sys.stderr)
        return 130


if __name__ == "__main__":
    raise SystemExit(main())
