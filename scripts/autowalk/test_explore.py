"""Offline checks for explore.py. No game installation or saves required."""

import csv
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
from types import SimpleNamespace

if __package__:
    from . import explore
else:
    import explore


def field(tag, data):
    return struct.pack("<4sI", tag, len(data)) + data


def record(name, position, interior, fields):
    flags = 1 if interior else 0
    data = field(b"NAME", name) + field(b"DATA", struct.pack("<Iii", flags, *position)) + fields
    return struct.pack("<4sIII", b"CELL", len(data), 0, 0) + data


def door(pos, destination, exit_pos, name=b"door"):
    return (field(b"FRMR", b"\1\0\0\0") + field(b"NAME", name) +
            field(b"DODT", struct.pack("<6f", *exit_pos, 0, 0, 0)) +
            field(b"DNAM", destination) + field(b"DATA", struct.pack("<6f", *pos, 0, 0, 0)))


def pathgrid(xy, points, *, deleted=False, count=None):
    size = len(points) if count is None else count
    data = field(b"DATA", struct.pack("<iihH", *xy, 0, size))
    if deleted:
        data += field(b"DELE", bytes(4))
    else:
        data += field(b"PGRP", b"".join(struct.pack("<iiiBB2x", x, y, z, 0, n) for x, y, z, n in points))
    return struct.pack("<4sIII", b"PGRD", len(data), 0, 0) + data


class Exploration(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.path = Path(directory.name)

    def test_game_log_resolves_overrides_and_ignores_scripts_and_inactive_plugins(self):
        mod = self.path / "Data Files"
        mod.mkdir()
        for filename in ("Extra.ESP", "base.esm", "inactive.esp"):
            (self.path / filename).touch()
        (mod / "Extra.ESP").touch()
        game = self.path / "openmw.log"
        log = (f"[12:00:00 I] Adding data directory {self.path}\n"
               f"[12:00:00 I] Adding data directory {mod}\n"
               "[12:00:00 I] Loading content file base.esm\n"
               "[12:00:00 I] Loading content file fixture.omwscripts\n"
               "[12:00:00 I] Loading content file Extra.ESP\n")
        game.write_text(log, encoding="utf-8")
        self.assertEqual(explore.logged_plugins(game), [self.path / "base.esm", mod / "Extra.ESP"])
        game.write_text(log * 2, encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "single game"):
            explore.logged_plugins(game)
        game.write_text(log + "[12:00:00 I] Loading content file missing.omwaddon\n", encoding="utf-8")
        with self.assertRaisesRegex(FileNotFoundError, "missing.omwaddon"):
            explore.logged_plugins(game)

    def test_named_cells_and_authored_exits_across_plugins(self):
        origin = (-100, 100, 144)
        target = (2200, 400, 40)
        base = self.path / "base.esm"
        mod = self.path / "addition.esp"
        base.write_bytes(record(b"First", (0, 0), True, door((0, 0, 0), b"", origin)) +
                         record(b"Village", (-1, 0), False, b""))
        mod.write_bytes(record(b"", (0, 0), False, door(target, b"Second", (0, 0, 0))))
        data = explore.destinations([base, mod])
        cases = list(explore.sample(data, 7, 10))
        self.assertEqual(len(cases), 1)
        self.assertEqual(cases, list(explore.sample(data, 7, 10)))
        route = cases[0]["route"]
        self.assertEqual(route["start"], origin)
        self.assertEqual(route["target"], target)
        self.assertEqual(route["cell"], "Village")
        self.assertEqual(route["record"], "door")
        self.assertTrue(route["doorExit"])
        explore.save(self.path / "route.json", route)
        self.assertEqual(explore.read_route(self.path / "route.json")["target"], list(target))

    def test_exterior_with_no_unique_name_starts_in_its_own_grid_cell(self):
        start = (-8300, -450, 160)
        target = (-7100, -600, 64)
        for names in ({}, {(-2, -1): "Wilderness", (-1, -1): "WILDERNESS"}):
            data = (names, {}, {start: ("mod", "Cave")}, {target: ("Farm", "door")})
            case, = explore.sample(data, 7, 10)
            self.assertEqual(case["route"]["cell"], "-2,-1")
            self.assertEqual(explore.start_cell(case), (-2, -1))
            self.assertEqual(list(explore.sample(data, 7, 10, {(-2, -1)})), [])
            explore.save(self.path / "route.json", case["route"])
            self.assertEqual(explore.read_route(self.path / "route.json")["cell"], "-2,-1")

    def test_pathgrid_samples_use_local_points_and_one_start_per_cell(self):
        path = self.path / "Island.omwaddon"
        xy = -2, 1
        path.write_bytes(pathgrid(xy, [(80, 120, 400, 1), (200, 125, 480, 2)]))
        low = (-14100, 8420, -50)
        high = (-11900, 8430, 1300)
        data = {}, {xy: {}}, {}, {low: ("Cave", "hatch"), high: ("Roof", "door")}
        with patch.object(explore, "destinations", return_value=data), patch.object(explore, "height", return_value=300):
            case, = explore.pathgrids([path], 42, 10, "island.OMWADDON")
            self.assertEqual([case], list(explore.pathgrids([path], 42, 10, path.name)))
            self.assertEqual([], list(explore.pathgrids([path], 42, 10, path.name, {xy})))
        self.assertEqual(case["plugin"], path.name)
        self.assertEqual(explore.start_cell(case), xy)
        route = case["route"]
        self.assertIn(route["start"], ((-16304, 8312, 410), (-16184, 8317, 490)))
        self.assertNotIn("doorExit", route)
        self.assertEqual(route["cell"], "-2,1")
        self.assertEqual(route["record"], data[-1][route["target"]][1])
        explore.save(self.path / "route.json", route)
        self.assertEqual(explore.read_route(self.path / "route.json")["target"], list(route["target"]))

    def test_pathgrid_filter_uses_last_override_and_skips_deleted_or_unusable_points(self):
        base, mod = self.path / "base.esm", self.path / "change.esp"
        terrain = {(i, 0) for i in range(4)}
        base.write_bytes(b"".join(pathgrid((x, 0), [(120, 250, 500, 1)]) for x in range(5)))
        mod.write_bytes(pathgrid((1, 0), [(80, 130, 300, 1), (100, 100, 80, 0), (0, 0, 0, 2),
                                           (-3, 10, 290, 1), (8200, 0, 100, 1)]) +
                        pathgrid((2, 0), [], deleted=True))
        grids = explore.pathgrid_starts([base, mod], terrain, set())
        self.assertEqual(grids, {(1, 0): (mod.name, [(8272, 130, 310)]),
                                 (3, 0): (base.name, [(24696, 250, 510)])})
        with self.assertRaisesRegex(ValueError, "load order"):
            list(explore.pathgrids([base, mod], 11, 5, "absent.esp"))

    def test_pathgrid_rejects_mismatched_point_count(self):
        base = self.path / "base.esm"
        base.write_bytes(pathgrid((4, 5), [(8, 8, 200, 1)], count=2))
        with self.assertRaisesRegex(ValueError, "wrong number of points"):
            explore.pathgrid_starts([base], {(4, 5)}, set())

    def test_hidden_markers_are_neither_door_targets_nor_entrances(self):
        start, end = (0, 0, 0), (600, 0, 320)
        path = self.path / "base.esm"
        path.write_bytes(record(b"Village", (0, 0), False,
                                door(start, b"Fort", start, b"PrisonMarker") +
                                door(end, b"Hall", start, b"mod_templemarker_door")) +
                         record(b"Fort", (0, 0), True, door(end, b"", end)))
        _, _, _, doors = explore.destinations([path])
        self.assertEqual(doors, {end: ("Hall", "mod_templemarker_door")})
        self.assertFalse(list(explore.interiors([path], 42, 10)))
        case = explore.door_case("base", "Start", "Fort", "up", "Town", start, end, "PRISONMARKER")
        row = explore.evidence(self.path, ("unreachable", 1, 0), case)
        self.assertEqual((row["outcome"], row["status"]), ("setup", "hidden-marker"))

    def test_interior_journeys_keep_local_coordinates_in_the_right_cell(self):
        base, mod = self.path / "base.esm", self.path / "rooms.esp"
        start, end = (0, 0, 0), (600, 0, 320)
        base.write_bytes(record(b"Village", (0, 0), False,
                                door((1, 0, 0), b"HALL", start) + door((2, 0, 0), b"Vault", start)))
        mod.write_bytes(record(b"Hall", (0, 0), True, door(end, b"Tower", start)) +
                        record(b"Vault", (0, 0), True, door(end, b"", start)) +
                        record(b"Tower", (0, 0), True, door((10, 0, 0), b"", start)) +
                        record(b"Isolated", (0, 0), True, door(end, b"Isolated", start)))
        cases = list(explore.interiors([base, mod], 3, 10))
        self.assertEqual(len(cases), 2)
        self.assertEqual({explore.start_cell(c) for c in cases}, {"Hall", "Vault"})
        self.assertNotEqual(cases[0]["key"], cases[1]["key"])
        for case in cases:
            self.assertEqual(case["group"], "inside-up")
            self.assertEqual(case["room"], case["route"]["cell"])
            self.assertEqual(case["route"]["target"], end)
            self.assertTrue(case["route"]["doorExit"])
            self.assertEqual(case["plugin"], base.name)
        self.assertEqual(cases[:1], list(explore.interiors([base, mod], 3, 1)))
        held_out = list(explore.interiors([base, mod], 3, 10, {"hall"}))
        self.assertEqual([c["room"] for c in held_out], ["Vault"])

    def test_unique_starts_before_reusing_cells(self):
        starts = [(0, 0, 1), (64, 0, 1), (8300, 0, 1)]
        data = ({(0, 0): "Cell"}, {}, {p: ("mod", "From") for p in starts}, {(2500, 0, 1): ("To", "door")})
        cases = list(explore.sample(data, 2, 20))
        self.assertEqual(len({case["key"] for case in cases}), 3)
        self.assertEqual(len({explore.cell(c["route"]["start"]) for c in cases[:2]}), 2)

    def test_exclude_whole_start_cells_including_other_doors_and_overlapping_rooms(self):
        earlier = self.path / "first.json"
        other = self.path / "second.json"
        explore.save(earlier, dict(cases=[dict(route=dict(start=[-2, 0, 0], cell="Village"))]))
        explore.save(other, dict(cases=[dict(room="HALL", route=dict(start=[0, 0, 0]))]))
        excluded = explore.excluded_starts([earlier, other])
        self.assertEqual(excluded, {(-1, 0), "hall"})
        starts = [(-5500, 0, 0), (-15, 0, 0), (1200, 0, 0)]
        data = ({(0, 0): "Village"}, {}, {p: ("mod", "From") for p in starts}, {(2000, 0, 0): ("To", "door")})
        cases = list(explore.sample(data, 7, 10, excluded))
        self.assertEqual([c["route"]["start"] for c in cases], [starts[-1]])

    def test_longer_replay_preserves_the_original_limit_and_records_the_new_one(self):
        manifest = self.path / "doors.json"
        case = explore.door_case("base", "Start", "End", "water", "Town", [0, 0, 0], [1000, 0, 0], "door")
        explore.save(manifest, dict(content=["base"], cases=[case]))
        engine = self.path / "engine"
        engine.write_bytes(b"engine")
        args = SimpleNamespace(engine=engine, manifest=manifest, output=self.path, keys=None, jobs=1,
                               limit=None, timeout=300, actor_mode=None)
        with patch.object(explore, "run_cases", return_value=0), patch("builtins.print"):
            self.assertEqual(explore.explore(args), 0)
        run, = self.path.glob("explore-*")
        self.assertEqual(explore.read_route(run / (case["key"] + ".json"))["timeout"], 300)
        self.assertEqual(json.loads(manifest.read_text())["cases"][0]["route"]["timeout"], 120)
        profile = run / case["key"]
        profile.mkdir()
        explore.save(profile / "route.json", case["route"])
        explore.save(run / "summary.json", [dict(key=case["key"])])
        with self.assertRaisesRegex(ValueError, "recorded route differs"):
            explore.load_run(run)
        args.timeout = 3601
        with self.assertRaisesRegex(ValueError, "3600"):
            explore.explore(args)

    def test_calmer_npcs_are_a_separate_control_without_changing_the_player(self):
        manifest = self.path / "doors.json"
        case = explore.door_case("base", "Start", "End", "water", "Town", [0, 0, 0], [1000, 0, 0], "door")
        explore.save(manifest, dict(content=["base"], cases=[case]))
        engine = self.path / "engine"
        engine.write_bytes(b"engine")
        args = SimpleNamespace(engine=engine, manifest=manifest, output=self.path, keys=None, jobs=1,
                               limit=None, timeout=None, actor_mode="calm-actors")
        with patch.object(explore, "run_cases", return_value=0), patch("builtins.print"):
            self.assertEqual(explore.explore(args), 0)
        data = next(self.path.glob("explore-*/fixtures/explore"))
        self.assertFalse((data / "explore-calm.omwscripts").exists())
        script = (data / "explore-calm-actors.omwscripts").read_text(encoding="utf-8")
        self.assertEqual(script.strip(), "CREATURE, NPC: scripts/calm.lua")
        self.assertTrue((data / "scripts/calm.lua").is_file())

    def test_preserving_actors_does_not_attach_creature_scripts_on_run_or_resume(self):
        manifest = self.path / "doors.json"
        case = explore.door_case("base", "Start", "End", "water", "Town", [0, 0, 0], [1000, 0, 0], "door")
        explore.save(manifest, dict(content=["base"], cases=[case]))
        engine = self.path / "engine"
        engine.write_bytes(b"engine")
        args = SimpleNamespace(engine=engine, manifest=manifest, output=self.path, keys=None, jobs=1,
                               limit=None, timeout=None, actor_mode="keep-actors")
        script = explore.fixture_manifest(True)
        with patch.object(explore, "run_cases", return_value=0), patch("builtins.print"):
            self.assertEqual(explore.explore(args), 0)
        args.run, = self.path.glob("explore-*")
        data = args.run / "fixtures" / "explore"
        scripts = (data / script).read_text(encoding="utf-8")
        self.assertIn("scripts/collision/safety.lua", scripts)
        self.assertNotIn("cleared.lua", scripts)
        self.assertFalse((data / "scripts/collision/cleared.lua").exists())
        self.assertFalse((data / "scripts/calm.lua").exists())

        def play(exe, profile, route, visible, config, settings):
            self.assertIn("content=" + script, config)
            self.assertNotIn("content=collision.omwscripts", config)
            self.assertNotIn("explore-calm", config)
            profile.mkdir()
            explore.save(profile / "route.json", route)
            (profile / "openmw.log").write_text(f"Loading content file base\nLoading content file {script}\n")
            (profile / "trace.csv").write_text(
                "seconds,x,y,z,active,arrived,swimming,jump,health,prompt\n0,1,2,3,0,1,0,0,50,0\n")
            return "pass", 2, 0

        args.actor_mode = None
        with patch.object(explore, "run_route", side_effect=play), patch("builtins.print"), \
                patch.object(explore.shutil, "disk_usage", return_value=SimpleNamespace(free=4 * 1024**3)):
            self.assertEqual(explore.resume(args), 0)
            self.assertEqual(explore.report(SimpleNamespace(run=args.run, before=None)), 0)
        self.assertIn("--keep-actors", (args.run / "report.md").read_text(encoding="utf-8"))
        (data / "explore-calm.omwscripts").touch()
        with self.assertRaisesRegex(ValueError, "saved actor settings"):
            explore.resume(args)

    def test_actor_options_are_visible_in_load_order_and_incompatible_for_comparison(self):
        standard = ["base.esm", explore.fixture_manifest(False)]
        keep = ["base.esm", explore.fixture_manifest(True)]
        self.assertIsNone(explore.actor_settings(standard))
        self.assertEqual(explore.actor_settings(keep), "keep-actors")
        for mode, (filename, _) in explore.CALM_SCRIPTS.items():
            self.assertEqual(explore.actor_settings(standard + [filename]), mode)
        with self.assertRaisesRegex(ValueError, "inconsistent"):
            explore.check_content(["base.esm"], [dict(loaded=order, outcome="arrival") for order in (standard, keep)])

    def test_low_disk_drains_running_workers_and_stops_scheduling(self):
        manifest = self.path / "doors.json"
        cases = [explore.door_case("base", "Start", "End", "level", "Town", (0, 0, 0), (x, 0, 0), "door")
                 for x in (1000, 2000, 3000, 4000)]
        explore.save(manifest, dict(content=["base"], cases=cases))
        engine = self.path / "engine"
        engine.write_bytes(b"engine")
        args = SimpleNamespace(engine=engine, manifest=manifest, output=self.path, keys=None, jobs=3,
                               limit=None, timeout=None, actor_mode=None)

        def play(exe, profile, route, visible, config, settings):
            profile.mkdir()
            return "timeout", 2, 0

        free = SimpleNamespace(free=4 * 1024**3)
        with patch.object(explore, "run_route", side_effect=play) as start, patch("builtins.print"):
            with patch.object(explore.shutil, "disk_usage", side_effect=[free, free, SimpleNamespace(free=0), free]):
                with self.assertRaisesRegex(OSError, "Saved 2 of 4 journeys.*resume.*--engine"):
                    explore.explore(args)
        self.assertEqual(start.call_count, 2)
        run, = self.path.glob("explore-*")
        rows = json.loads((run / "summary.json").read_text(encoding="utf-8"))
        self.assertCountEqual([row["key"] for row in rows], [case["key"] for case in cases[:2]])
        self.assertTrue(all((run / row["key"] / "evidence.json").is_file() for row in rows))

    def test_resume_uses_finished_profiles_even_when_summary_is_missing(self):
        engine = self.path / "engine"
        engine.write_bytes(b"engine")
        manifest = self.path / "doors.json"
        cases = [explore.door_case("base", "Start", "End", "level", "Town", (0, 0, 0), (x, 0, 0), "door")
                 for x in (1000, 2000)]
        explore.save(manifest, dict(content=["base"], cases=cases))

        def play(exe, profile, route, visible, config, settings):
            self.assertIn("content=explore-calm.omwscripts", config)
            profile.mkdir()
            explore.save(profile / "route.json", route)
            (profile / "openmw.log").write_text("Loading content file base\n", encoding="utf-8")
            (profile / "trace.csv").write_text(
                "seconds,x,y,z,active,arrived,swimming,jump,health,prompt\n0,1,2,3,0,1,0,0,50,0\n", encoding="utf-8")
            return "pass", 2, 0

        args = SimpleNamespace(engine=engine, manifest=manifest, output=self.path, keys=None, jobs=1,
                               limit=None, timeout=None, actor_mode="calm-creatures")
        with patch.object(explore, "run_route", side_effect=play), patch("builtins.print"):
            with patch.object(explore.shutil, "disk_usage", side_effect=[SimpleNamespace(free=4 * 1024**3),
                                                                       SimpleNamespace(free=0)]):
                with self.assertRaisesRegex(OSError, "2 GiB"):
                    explore.explore(args)
            args.run, = self.path.glob("explore-*")
            (args.run / "summary.json").unlink()
            # Changing the build must not turn a partial result into a
            # mixed comparison. Restore it and recover the first profile.
            engine.write_bytes(b"changed")
            with self.assertRaisesRegex(ValueError, "original engine"):
                explore.resume(args)
            engine.write_bytes(b"engine")
            with patch.object(explore.shutil, "disk_usage", return_value=SimpleNamespace(free=4 * 1024**3)):
                self.assertEqual(explore.resume(args), 0)
            self.assertEqual(explore.resume(args), 0)
        rows = json.loads((args.run / "summary.json").read_text(encoding="utf-8"))
        self.assertEqual([r["key"] for r in rows], [c["key"] for c in cases])
        self.assertEqual([r["outcome"] for r in rows], ["arrival", "arrival"])
        explore.save(args.run / (cases[0]["key"] + ".json"), cases[1]["route"])
        with self.assertRaisesRegex(ValueError, "route changed"):
            explore.resume(args)

    def test_real_arrival_pause_damage_and_death(self):
        def run(status, exit_code, hp, arrived=False, prompt=False):
            with (self.path / "trace.csv").open("w", newline="") as file:
                rows = csv.writer(file)
                rows.writerow("seconds x y z active arrived swimming jump health prompt".split())
                rows.writerow([0, 1, 2, 3, 1, 0, 0, 0, 50, int(prompt)])
                rows.writerow([6, 1, 2, 3, 1, 0, 0, 0, hp, int(prompt)])
                rows.writerow([7, 1, 2, 3, 0, int(arrived), 0, 0, hp, 0])
            return explore.evidence(self.path, (status, 7, exit_code))

        (self.path / "openmw.log").write_text("Collision combat hit\n", encoding="utf-8")
        passed = run("pass", 0, 46, True, True)
        self.assertEqual(passed["outcome"], "arrival")
        self.assertEqual(passed["combat_hits"], 1)
        self.assertEqual(passed["damage"], 4)
        self.assertFalse(passed["stalled"])
        self.assertEqual(run("process-timeout", None, 0)["outcome"], "death")
        self.assertEqual(run("process-timeout", None, 50)["outcome"], "engine-error")
        (self.path / "openmw.log").write_text("Collision lost health\t50.0\t(position)\n", encoding="utf-8")
        death = run("process-timeout", None, 50)
        self.assertEqual(death["outcome"], "death")
        self.assertEqual(death["damage"], 50)
        self.assertTrue(run("timeout", 0, 50)["stalled"])
        self.assertNotEqual(run("pass", 1, 50, True)["outcome"], "arrival")
        self.assertNotEqual(run("pass", 0, 50)["outcome"], "arrival")
        self.assertEqual(run("missing-target", 0, 50)["outcome"], "setup")

    def test_hits_during_placement_do_not_mask_later_damage(self):
        (self.path / "openmw.log").write_text(
            "Collision combat hit actor\nCollision safety ready 35\n", encoding="utf-8")
        (self.path / "trace.csv").write_text(
            "seconds,x,y,z,active,arrived,swimming,jump,health,prompt\n"
            "0,1,2,3,1,0,0,0,35,0\n1,2,3,4,0,1,0,0,29,0\n", encoding="utf-8")
        case = explore.door_case("base", "Start", "End", "level", "Town", [1, 2, 3], [2, 3, 4], "door")
        row = explore.evidence(self.path, ("pass", 1, 0))
        self.assertEqual(row["first_health"], 35)
        self.assertEqual(row["pre_monitor_hits"], 1)
        self.assertEqual(row["combat_hits"], 0)
        after = {"k": (case, row)}
        self.assertEqual(explore.summarize(after)["over_estimate"], ["k"])
        changes = explore.compare({"k": (case, dict(row, first_health=50, outcome="stop"))}, after)
        self.assertEqual(changes["different_health"], ["k"])
        self.assertEqual(changes["gained"], ["k"])

    def test_check_first_swim_even_if_there_is_a_later_confirmation_or_arrival(self):
        case = explore.door_case("base", "Start", "End", "water", "Town", [1, 2, 3], [1000, 0, 0], "door")
        (self.path / "trace.csv").write_text(
            "seconds,x,y,z,active,arrived,swimming,ground,jump,health,prompt\n"
            "0,1,2,3,1,0,0,1,0,50,0\n1,1000,0,0,0,1,0,1,0,50,0\n", encoding="utf-8")
        # A short swim starts and ends between two trace rows.
        dry = "autowalk crossing confirmed damage=5.1 drop=550 swim=0 dive=0\n"
        wet = "autowalk crossing confirmed damage=0 swim=42.4 dive=0\n"
        signal = "Collision swimming\t(34, 2, -120)\n"

        def report(log):
            (self.path / "openmw.log").write_text(log, encoding="utf-8")
            row = explore.evidence(self.path, ("pass", 1, 0), case)
            rows = {case["key"]: (case, row)}
            summary = explore.summarize(rows)
            self.assertEqual(summary["arrived_after_swim"], [case["key"]])
            return summary["unconfirmed_swims"], explore.replay_cases(rows, summary)

        flagged, replay = report(dry + signal + wet)
        self.assertEqual(flagged, [case["key"]])
        self.assertEqual([r["review"] for r in replay], ["unconfirmed_swims"])
        self.assertEqual(report(signal), (flagged, replay))
        entered = "autowalk crossing entered at 0,0,0\n"
        self.assertEqual(report(dry + wet + signal + entered), (flagged, replay))
        self.assertEqual(report(wet + entered + signal), ([], []))
        self.assertEqual(report(dry + entered + signal), (flagged, replay))
        self.assertEqual(report("autowalk crossing confirmed\n" + entered + signal), ([], []))
        self.assertEqual(report(wet.rstrip() + " resume=1\n" + signal), ([], []))
        for end in ("changed", "stopped", "completed", "cancelled", "offered"):
            self.assertEqual(report(wet + f"autowalk crossing {end}\n" + entered + signal), (flagged, replay))

    def test_water_detours_and_rechecks_do_not_imply_a_swim_or_a_stall(self):
        (self.path / "trace.csv").write_text(
            "seconds,x,y,z,active,arrived,swimming,ground,jump,health,prompt\n"
            "0,1,2,3,1,0,0,1,0,50,0\n1,1000,0,0,0,1,0,1,0,50,0\n", encoding="utf-8")
        (self.path / "openmw.log").write_text(
            "autowalk walking around deep water from=1,2 to=1000,0 turns=3\n"
            "autowalk rechecking before deep water from=100,2,3 contact=170,4\n"
            "autowalk walking around deep water from=100,2 to=1000,0 turns=2\n", encoding="utf-8")
        case = explore.door_case("base", "Start", "End", "water", "Town", [1, 2, 3], [1000, 0, 0], "door")
        row = explore.evidence(self.path, ("pass", 1, 0), case)
        self.assertEqual(row["water_detours"], 2)
        self.assertEqual(row["water_rechecks"], 1)
        result = explore.summarize({"k": (case, row)})
        self.assertEqual(result["water_detours"], ["k"])
        self.assertEqual(result["water_rechecks"], ["k"])
        self.assertFalse(result["unconfirmed_swims"] or result["arrived_after_swim"] or result["stalls"])

    def test_blocked_turns_and_fresh_routes_are_separate_from_arrival(self):
        (self.path / "trace.csv").write_text(
            "seconds,x,y,z,active,arrived,swimming,jump,health,prompt\n0,1,2,3,1,0,0,0,50,0\n"
            "6,1000,0,0,0,1,0,0,50,0\n", encoding="utf-8")
        (self.path / "openmw.log").write_text(
            "autowalk recovery stall detour 3 around actor replaced=0 goal=1,2,3\n"
            "autowalk recovery stall detour 6 around stalled approach replaced=2 goal=4,5,6\n"
            "autowalk rechecking route after blocked detour at 2,3,4 attempt=2 noProgress=3.1\n"
            "autowalk recovery stall detour 4 around stalled approach replaced=1 goal=7,8,9\n", encoding="utf-8")
        case = explore.door_case("base", "Start", "End", "level", "Town", [1, 2, 3], [1000, 0, 0], "door")
        row = explore.evidence(self.path, ("pass", 6, 0), case)
        self.assertEqual(row["replaced_turns"], 3)
        self.assertEqual(row["blocked_detours"], 1)
        result = explore.summarize({"k": (case, row)})
        self.assertEqual(result["replaced_turns"], ["k"])
        self.assertEqual(result["blocked_detours"], ["k"])
        self.assertEqual(result["recovered_stalls"], ["k"])

    def test_dry_approach_and_resumed_swim_have_different_entry_rules(self):
        rows = [dict(ground="1", swimming="0")]
        dry = "autowalk crossing confirmed swim=150 dive=0 resume=0\n"
        resumed = "autowalk crossing confirmed swim=60 dive=0 resume=1\n"
        start = "autowalk crossing entered at 0,0,0\n"
        swim = "Collision swimming\n"
        end = "autowalk crossing completed at 0,0,0\n"
        self.assertTrue(explore.unconfirmed_swim(rows, dry + swim + start))
        self.assertFalse(explore.unconfirmed_swim(rows, dry + start + swim + resumed + swim))
        self.assertTrue(explore.unconfirmed_swim(rows, dry + start + swim + resumed + end + swim))
        self.assertTrue(explore.unconfirmed_swim(rows, dry + start + swim + end + dry + swim))
        self.assertTrue(explore.unconfirmed_swim(rows, dry + end + start + swim))

    def test_swim_permission_ends_with_the_crossing(self):
        rows = [dict(ground="1", swimming="0")]
        consent = "autowalk crossing confirmed damage=0 swim=42.4 dive=0\nautowalk crossing entered\n"
        swim = "Collision swimming\t(34, 2, -120)\n"
        self.assertFalse(explore.unconfirmed_swim(rows, consent + swim + swim))
        for end in ("completed", "stopped", "changed"):
            log = consent + swim + f"autowalk crossing {end} at 123\n"
            self.assertTrue(explore.unconfirmed_swim(rows, log + swim))
            self.assertFalse(explore.unconfirmed_swim(rows, log + consent + swim))

    def test_water_at_a_safety_stop_does_not_grant_another_swim(self):
        start = dict(ground="1", swimming="0", active="1")
        swim = dict(ground="0", swimming="1", active="1")
        stopped = dict(swim, active="0", forward="0.000", side="0.000", jump="0")
        rows = [start, swim, stopped, dict(stopped, swimming="0")]
        consent = "autowalk crossing confirmed damage=0 swim=42.4 dive=0\nautowalk crossing entered\n"
        entry = "Collision swimming\n"
        end = "autowalk crossing stopped at 123\n"
        decision = "autowalk test refusal Test target\n"
        log = consent + entry + end + decision + entry
        self.assertTrue(explore.swim_after_stop(rows, log))
        self.assertFalse(explore.unconfirmed_swim(rows, log))
        self.assertTrue(explore.unconfirmed_swim(rows, entry + log))
        self.assertTrue(explore.unconfirmed_swim(rows, consent + entry + end + entry + decision + entry))
        for changed in (dict(stopped, swimming="0"), dict(stopped, active="1"), dict(stopped, forward="0.1")):
            self.assertTrue(explore.unconfirmed_swim([start, swim, changed, rows[-1]], log))
        self.assertTrue(explore.unconfirmed_swim([start, start, stopped, rows[-1]], log))
        self.assertTrue(explore.unconfirmed_swim(rows, end + decision + entry))

    def test_trace_only_swim_requires_entry_from_dry_ground(self):
        start = dict(ground="1", swimming="0")
        swim = dict(ground="0", swimming="1")
        self.assertTrue(explore.unconfirmed_swim([start, swim], ""))
        self.assertFalse(explore.unconfirmed_swim([start, start], ""))
        self.assertFalse(explore.unconfirmed_swim([swim, swim], ""))
        self.assertFalse(explore.unconfirmed_swim([dict(start, ground="0"), swim], ""))
        consent = "autowalk crossing confirmed swim=0 dive=150\n"
        self.assertTrue(explore.unconfirmed_swim([start, swim], consent))
        self.assertFalse(explore.unconfirmed_swim([start, swim], consent + "autowalk crossing entered"))

    def test_damage_is_compared_to_confirmed_estimates_only(self):
        with (self.path / "trace.csv").open("w", newline="") as file:
            rows = csv.writer(file)
            rows.writerow("seconds x y z active arrived swimming jump health prompt".split())
            rows.writerow([0, 1, 2, 3, 1, 0, 0, 0, 50, 0])
            rows.writerow([1, 1, 2, 3, 0, 1, 0, 0, 41, 0])
        case = dict(route=dict(start=[0, 0, 0]), plugin="base", group="drop")

        def flagged(log):
            (self.path / "openmw.log").write_text(log, encoding="utf-8")
            row = explore.evidence(self.path, ("pass", 1, 0))
            return explore.summarize({"test": (case, row)})["over_estimate"]

        consent = "autowalk crossing confirmed damage=5.1 drop=550\n"
        self.assertEqual(flagged("autowalk crossing offered risk=40\n"), ["test"])
        self.assertEqual(flagged(consent), ["test"])
        self.assertEqual(flagged(consent + "Collision combat hit"), [])
        self.assertEqual(flagged(consent + consent), [])
        self.assertEqual(flagged("autowalk crossing confirmed"), [])

    def test_accepted_drowning_counts_once_at_the_dive_and_excludes_the_manual_return(self):
        def read(log):
            (self.path / "openmw.log").write_text(log, encoding="utf-8")
            return explore.evidence(self.path, ("death", 10, 0))

        fall = "autowalk crossing confirmed damage=5.1 dive=0 drowning=24 risk=later-dive-risk\n"
        swim = "autowalk crossing confirmed damage=0 dive=450 drowning=4 returnDrowning=20 risk=drowning-risk\n"
        revise = "autowalk crossing confirmed damage=0 dive=450 drowning=9 returnDrowning=25 risk=fatal-dive\n"
        stroke = "autowalk diving elapsed=0.1 breath=3 coverage=0\n"
        self.assertEqual(read(fall + swim)["confirmed_risk"], 5.1)
        self.assertEqual(read(fall + swim + stroke)["confirmed_risk"], 9.1)
        revised = read(fall + swim + revise + stroke)
        self.assertEqual(revised["confirmed_risk"], 14.1)
        self.assertEqual(revised["accepted_risks"], ["later-dive-risk", "drowning-risk", "fatal-dive"])

    def test_unknown_or_ongoing_damage_has_no_total_to_compare(self):
        for field in ("unknownRate=1", "stopDamagePerSecond=20"):
            (self.path / "openmw.log").write_text(
                f"autowalk crossing confirmed damage=0 {field} risk=may-die\n", encoding="utf-8")
            row = explore.evidence(self.path, ("pass", 1, 0))
            self.assertIsNone(row["confirmed_risk"])
            self.assertEqual(row["accepted_risks"], ["may-die"])

    def test_spells_during_health_loss_do_not_hide_missing_attacks_or_falls(self):
        (self.path / "openmw.log").write_text(
            "Collision spell during loss\ta spell\tan actor\t(0,0,1)\n"
            "Collision spell during loss\tprotect\tplayer\t(0,0,1)\n", encoding="utf-8")
        with (self.path / "trace.csv").open("w", newline="") as file:
            rows = csv.writer(file)
            rows.writerow("seconds x y z active arrived swimming jump health prompt".split())
            rows.writerow([0, 0, 0, 100, 1, 0, 0, 0, 50, 0])
            rows.writerow([1, 0, 0, 1, 0, 0, 0, 0, 40, 0])
        row = explore.evidence(self.path, ("safe-stop", 1, 0))
        self.assertEqual(row["spells_during_loss"], [dict(spell="a spell", caster="an actor"),
                                                     dict(spell="protect", caster="player")])
        case = dict(plugin="base", group="water", route=dict(start=[0, 0, 100]))
        summary = explore.summarize({"k": (case, row)})
        self.assertEqual(summary["spells_during_loss"], ["k"])
        self.assertEqual(summary["over_estimate"], ["k"])
        self.assertEqual(row["damage"], 10)

    def test_missing_trace_and_blind_retry_jumps_are_visible(self):
        (self.path / "openmw.log").write_text(
            "autowalk recovery stall jump direction=0,1\nautowalk recovery step hop 40\n"
            "autowalk recovery reversal jump direction=1,0\n", encoding="utf-8")
        evidence = explore.evidence(self.path, ("missing-result", None, 1))
        self.assertEqual(evidence["outcome"], "engine-error")
        self.assertEqual(evidence["retry_jumps"], 2)
        self.assertEqual(explore.evidence(self.path, ("invalid-exit", 0, 0))["outcome"], "setup")

    def test_brief_physical_stalls_count_even_when_the_walk_recovers(self):
        with (self.path / "trace.csv").open("w", newline="") as file:
            rows = csv.writer(file)
            rows.writerow("seconds x y z active arrived swimming jump health prompt".split())
            rows.writerow([0, 1, 2, 3, 1, 0, 0, 0, 50, 0])
            rows.writerow([2, 60, 2, 3, 0, 1, 0, 0, 50, 0])
        case = explore.door_case("base", "Start", "End", "level", "Town", [1, 2, 3], [60, 2, 3], "door")
        for event, expected in (("stall detour 3", True), ("reversal step", True),
                                ("detour from partial route, 4 waypoints", False), ("step hop 40", False)):
            (self.path / "openmw.log").write_text("autowalk recovery " + event, encoding="utf-8")
            row = explore.evidence(self.path, ("pass", 2, 0))
            self.assertEqual(row["stalled"], expected)
            result = explore.summarize({"k": (case, row)})
            self.assertEqual(result["recovered_stalls"], ["k"] if expected else [])
        (self.path / "openmw.log").write_text("autowalk crossing detour on dry approach points=3", encoding="utf-8")
        self.assertTrue(explore.evidence(self.path, ("pass", 2, 0))["stalled"])
        (self.path / "openmw.log").write_text("autowalk recovery stall no safe landing", encoding="utf-8")
        row = explore.evidence(self.path, ("safe-stop", 2, 0))
        result = explore.summarize({"k": (case, row)})
        self.assertEqual(result["stalls"], ["k"])
        self.assertFalse(result["recovered_stalls"])

    def test_wading_detour_and_checked_hops_remain_visible_after_arrival(self):
        (self.path / "trace.csv").write_text(
            "seconds,x,y,z,active,arrived,swimming,jump,health,prompt,forward\n"
            "0,0,0,-12,1,0,0,0,50,0,1\n1,0,80,0,0,1,0,0,50,0,0\n", encoding="utf-8")
        (self.path / "openmw.log").write_text(
            "autowalk wading approach 3 first=8,10,-10\n"
            "autowalk reached detour tread remaining=2 rise=35\n"
            "autowalk recovery step hop 45\nautowalk recovery step hop 38\n", encoding="utf-8")
        case = explore.door_case("base", "Start", "End", "up", "Town", [0, 0, -12], [0, 80, 0], "door")
        row = explore.evidence(self.path, ("pass", 1, 0))
        self.assertEqual(row["step_hops"], 2)
        self.assertEqual(row["wading_approaches"], 1)
        self.assertEqual(row["tread_checks"], 1)
        result = explore.summarize({"k": (case, row)})
        self.assertEqual(result["recovered_stalls"], ["k"])
        self.assertEqual(result["step_hops"], ["k"])
        self.assertEqual(result["wading_approaches"], ["k"])
        self.assertEqual(result["tread_checks"], ["k"])
        self.assertFalse(result["retry_jumps"])

    def test_a_height_recheck_is_neither_a_stall_nor_evidence_of_arrival(self):
        (self.path / "trace.csv").write_text(
            "seconds,x,y,z,active,arrived,swimming,jump,health,prompt,forward\n"
            "0,0,0,0,1,0,0,0,50,0,1\n1,0,80,40,0,0,0,0,50,0,0\n", encoding="utf-8")
        (self.path / "openmw.log").write_text(
            "autowalk rechecking approach from actual footing\n"
            "autowalk stopped short reason=InteractionBlocked\n", encoding="utf-8")
        case = explore.door_case("base", "Start", "End", "up", "Town", [0, 0, 0], [0, 80, 40], "door")
        row = explore.evidence(self.path, ("stopped", 1, 0))
        self.assertEqual(row["outcome"], "stop")
        self.assertEqual(row["reason"], "InteractionBlocked")
        self.assertFalse(row["stalled"])
        self.assertEqual(row["approach_rechecks"], 1)
        self.assertEqual(explore.summarize({"k": (case, row)})["approach_rechecks"], ["k"])

    def test_ground_search_includes_wait_and_join_cost_without_counting_a_false_arrival(self):
        (self.path / "trace.csv").write_text(
            "seconds,x,y,z,active,arrived,swimming,jump,health,prompt,forward\n"
            "0,0,0,0,1,0,0,0,50,0,0\n3,0,50,0,1,0,0,0,50,0,1\n", encoding="utf-8")
        (self.path / "openmw.log").write_text(
            "autowalk ground search waiting=1 joined=0 limited=0 connected=0 ms=4\n"
            "autowalk ground search local=1 waiting=0 joined=3 limited=0 connected=1 ms=41\n"
            "autowalk wider turn points=4\n"
            "autowalk decision result=refused reason=AutoWalkAscentSearchLimit steep=32 limited=1 ms=35\n",
            encoding="utf-8")
        case = explore.door_case("base", "Start", "End", "up", "Town", [0, 0, 0], [0, 80, 40], "door")
        row = explore.evidence(self.path, ("safe-stop", 3, 0))
        result = explore.summarize({"k": (case, row)})
        self.assertEqual(row["outcome"], "stop")
        self.assertEqual(row["searches"], 3)
        self.assertEqual(row["ground_searches"], 2)
        self.assertEqual(row["local_checks"], 1)
        self.assertEqual(result["local_routes"], ["k"])
        self.assertEqual(row["ground_ms"], 45)
        self.assertEqual(row["max_search_ms"], 41)
        self.assertEqual(row["total_search_ms"], 80)
        self.assertEqual(row["blocked_steps"], {"steep": 32})
        self.assertEqual(result["limited"], ["k"])
        self.assertEqual(result["ground_limits"], [])
        self.assertEqual(result["ground_routes"], ["k"])
        self.assertEqual(result["ground_joins"], ["k"])
        self.assertEqual(result["wider_turns"], ["k"])

    def test_reports_map_pauses_separately_from_a_stall_after_a_handoff(self):
        (self.path / "trace.csv").write_text(
            "seconds,x,y,z,active,arrived,swimming,jump,health,prompt,forward,loading\n"
            "0,0,0,0,1,0,0,0,50,0,1,0\n1,0,50,0,1,0,0,0,50,0,0,1\n"
            "8,0,50,0,1,0,0,0,50,0,0,1\n9,0,50,0,1,0,0,0,50,0,0,0\n", encoding="utf-8")
        (self.path / "openmw.log").write_text("autowalk map pause=1 retries=0\n", encoding="utf-8")
        row = explore.evidence(self.path, ("cancelled", 9, 0))
        self.assertEqual(row["outcome"], "stop")
        self.assertEqual(row["first_command"], 0)
        self.assertEqual(row["map_seconds"], 8)
        self.assertFalse(row["stalled"])

    def test_combat_hit_before_pausing_is_separate_from_changes_during_the_announcement(self):
        (self.path / "openmw.log").write_text("autowalk hit before offer loss=4 health=46\n", encoding="utf-8")
        trace = self.path / "trace.csv"
        prefix = ("seconds,x,y,z,active,arrived,swimming,jump,health,prompt,forward\n"
                  "0,0,0,0,1,0,0,0,50,0,1\n1,0,50,0,1,0,0,0,46,1,0\n")
        trace.write_text(prefix + "2,0,50,0,1,0,0,0,46,1,0\n", encoding="utf-8")
        row = explore.evidence(self.path, ("cancelled", 2, 0))
        self.assertEqual(row["hit_before_offer"], 1)
        self.assertFalse(row["prompt_change"])
        trace.write_text(prefix + "2,0,50,0,1,0,0,0,43,1,0\n", encoding="utf-8")
        row = explore.evidence(self.path, ("cancelled", 2, 0))
        self.assertEqual(row["prompt_change"], "health")
        case = dict(plugin="test", group="up", route=dict(start=[0, 0, 0]))
        self.assertEqual(explore.summarize({"k": (case, row)})["prompt_changes"], ["k"])
        case["route"]["crossings"] = ["advance", "cancel"]
        self.assertIsNone(explore.evidence(self.path, ("cancelled", 2, 0), case)["prompt_change"])

    def test_a_missing_decision_pause_is_an_engine_error_even_with_a_clean_exit(self):
        for status in ("missing-crossing-pause", "stale-route-pause", "hud-pause-failed", "repeat-failed"):
            with self.subTest(status=status):
                row = explore.evidence(self.path, (status, 2, 0))
                self.assertEqual(row["outcome"], "engine-error")
                self.assertEqual(row["status"], status)

    def test_prompt_check_starts_again_at_the_next_decision(self):
        first = dict(prompt="1", x="0", y="0", z="0", health="51")
        moved = dict(first, z="1")
        self.assertEqual(explore.prompt_change([first, moved]), "position")
        self.assertEqual(explore.prompt_change([first, dict(first, turn="0.5")]), "input")
        self.assertFalse(explore.prompt_change([first, dict(prompt="0"), moved, moved]))

    def test_map_pause_includes_real_search_time_even_across_midnight(self):
        log = self.path / "openmw.log"
        first = "[23:59:58.900 I] [a11y] autowalk map pause=1 retries=0\n"
        last = "[00:00:01.100 I] [a11y] autowalk map pause=0 retries=2\n"
        more = ("[00:00:11.013 I] [a11y] autowalk map pause=1 retries=0\n"
                "[00:00:15.024 I] [a11y] autowalk map pause=0 retries=3\n")
        log.write_text(first + last + more, encoding="utf-8")
        row = explore.evidence(self.path, ("pass", 3, 0))
        self.assertEqual(row["map_wall_seconds"], 6.211)
        self.assertEqual(row["map_pauses"], 2)
        self.assertIsNone(row["map_seconds"])
        for text in (first, last, first + first + last, first + last + more + first,
                     first.replace("23:59", "01:59") + last, "autowalk map pause=0"):
            self.assertIsNone(explore.map_pause_duration(text))

    def test_distinguishes_planning_probes_from_confirmed_crossings_and_arrivals(self):
        (self.path / "trace.csv").write_text(
            "seconds,x,y,z,active,arrived,swimming,jump,health,prompt,forward\n"
            "0,0,0,0,1,0,0,0,50,0,0\n3,0,50,0,1,0,0,0,50,0,1\n", encoding="utf-8")
        (self.path / "openmw.log").write_text(
            "autowalk map pause=1 retries=0\nautowalk map pause=0 retries=4\n"
            "autowalk long detour direct=2540.6 length=9610.25\n"
            "autowalk detour paused health=26 remaining=5900\n"
            "autowalk detour continued health=26\n"
            "autowalk dry descent checked=4 forecasts=3 rims=2 sills=1 tightSills=7 landings=2 "
            "joined=2 corridors=4 limited=0 connected=1\n"
            "autowalk rechecked dry descent paths=3 forecasts=2 landings=2 joined=2 connected=1\n"
            "autowalk rechecked dry descent paths=1 forecasts=0 landings=0 joined=0 connected=0\n"
            "autowalk decision result=offer bankProbes=7 bankAdjustments=4 bankSteps=3 diveOrigins=2 diveExpanded=8 "
            "diveTurns=3 diveLimited=1\n"
            "autowalk crossing confirmed damage=0 dryDescent=1 bankStep=0 diveTurns=0 approach=23094.4\n"
            "autowalk surface obstruction at 1,2,3 actor=0 detour=0\n"
            "autowalk surface obstruction at 1,2,3 actor=1 detour=5\n"
            "autowalk rejoining route after blocked detour points=2 remaining=8 attempts=1\n",
            encoding="utf-8")
        case = explore.door_case("base", "Start", "End", "up", "Town", [0, 0, 0], [0, 80, 40], "door")
        row = explore.evidence(self.path, ("safe-stop", 3, 0))
        result = explore.summarize({"k": (case, row)})
        self.assertEqual(row["outcome"], "stop")
        self.assertEqual(row["map_pauses"], 1)
        self.assertIsNone(row["map_seconds"])
        self.assertEqual(row["longest_detour"], 9610.25)
        self.assertEqual(row["longest_approach"], 23094.4)
        self.assertEqual(row["dry_landings"], 2)
        self.assertEqual(row["descent_rechecks"], 2)
        self.assertEqual(row["descent_reconnected"], 1)
        self.assertEqual(result["long_detours"], ["k"])
        self.assertEqual(result["attack_pauses"], ["k"])
        self.assertEqual(result["attack_resumes"], ["k"])
        self.assertEqual(row["confirmed"], 1)
        self.assertEqual(row["descent_probes"], 3)
        self.assertEqual(row["bank_probes"], 7)
        self.assertEqual(row["bank_adjustments"], 4)
        self.assertEqual(row["bank_entries"], 3)
        self.assertEqual(row["rim_probes"], 2)
        self.assertEqual(row["sill_probes"], 1)
        self.assertEqual(row["tight_sills"], 7)
        self.assertTrue(row["dive_limited"])
        self.assertEqual(result["water_descents"], [])
        self.assertEqual(row["dive_origins"], 2)
        self.assertEqual(row["dive_expanded"], 8)
        self.assertEqual(row["swim_stalls"], 2)
        self.assertEqual(row["swim_rejoins"], 1)
        self.assertEqual(result["bank_steps"], [])
        self.assertEqual(result["angled_dives"], [])
        self.assertEqual(result["dive_searches"], ["k"])
        self.assertEqual(result["dry_descents"], ["k"])
        self.assertEqual(result["route_rejoins"], ["k"])

    def test_tracks_bank_landings_separately_from_connected_swims_and_dives(self):
        log = self.path / "openmw.log"
        log.write_text(
            "autowalk water descent checked=25 forecasts=9 landings=4 connected=0 limited=0\n"
            "autowalk lower bank checked=19 banks=2 drops=0 limited=1\n"
            "autowalk decision result=refresh entries=0 expandedWater=0 diveExpanded=0 diveClosest=0\n",
            encoding="utf-8")
        row = explore.evidence(self.path, ("unreachable", 1, 0))
        self.assertEqual(row["bank_forecasts"], 9)
        self.assertEqual(row["bank_landings"], 4)
        self.assertEqual(row["bank_connections"], 0)
        self.assertEqual(row["lower_banks"], 2)
        self.assertEqual(row["lower_drops"], 0)
        self.assertEqual(row["expanded_water"], 0)
        self.assertIsNone(row["dive_closest"])
        with log.open("a", encoding="utf-8") as output:
            output.write(
                "autowalk water descent checked=8 forecasts=3 landings=2 connected=1 limited=0\n"
                "autowalk decision result=offer entries=5 expandedWater=23 "
                "diveExpanded=6 diveClosest=521.4 diveObstacles=8\n"
                "autowalk decision result=offer entries=1 expandedWater=1 "
                "diveExpanded=12 diveClosest=415.5 diveObstacles=12\n")
        row = explore.evidence(self.path, ("confirmation-required", 3, 0))
        self.assertEqual(row["bank_forecasts"], 12)
        self.assertEqual(row["bank_landings"], 6)
        self.assertEqual(row["bank_connections"], 1)
        self.assertEqual(row["water_entries"], 6)
        self.assertEqual(row["expanded_water"], 24)
        self.assertEqual(row["dive_obstacles"], 20)
        self.assertEqual(row["dive_closest"], 415.5)
        self.assertEqual(row["confirmed"], 0)

    def test_ground_link_must_belong_to_the_successful_search(self):
        (self.path / "openmw.log").write_text(
            "autowalk ground search local=1 joined=2 limited=1 connected=0 ms=24\n"
            "autowalk ground search joined=0 limited=0 connected=1 ms=9\n", encoding="utf-8")
        row = explore.evidence(self.path, ("unreachable", 0, 0))
        self.assertTrue(row["ground_route"])
        self.assertFalse(row["ground_join"])
        self.assertEqual(row["local_checks"], 1)
        self.assertFalse(row["local_route"])
        self.assertTrue(row["ground_limited"])
        self.assertTrue(row["limited"])
        self.assertEqual(row["decision"], "")
        self.assertEqual(row["blocked_steps"], {})

    def test_reach_during_a_stall_and_deflected_takeoffs_are_separate_from_arrival(self):
        (self.path / "trace.csv").write_text(
            "seconds,x,y,z,active,arrived,swimming,jump,health,prompt,forward\n"
            "0,0,0,0,1,0,0,0,50,0,1\n1,0,80,40,0,0,0,0,50,0,0\n", encoding="utf-8")
        (self.path / "openmw.log").write_text(
            "autowalk decision result=offer missedApproaches=7 deflectedApproaches=1\n"
            "autowalk decision result=offer missedApproaches=8 deflectedApproaches=2 recheck=1\n"
            "autowalk within reach while blocked projected=127 stationary=0 noProgress=0.6 nearby=1\n",
            encoding="utf-8")
        case = explore.door_case("base", "Start", "End", "up", "Town", [0, 0, 0], [0, 80, 40], "door")
        row = explore.evidence(self.path, ("out-of-reach", 1, 0))
        self.assertNotEqual(row["outcome"], "arrival")
        self.assertTrue(row["blocked_reach"])
        self.assertFalse(row["final_step_reach"])
        self.assertEqual(row["deflected_approaches"], 3)
        summary = explore.summarize({"k": (case, row)})
        self.assertEqual(summary["blocked_reach"], ["k"])
        self.assertEqual(summary["deflected_approaches"], ["k"])

    def test_reach_on_the_last_step_keeps_the_engine_outcome(self):
        (self.path / "trace.csv").write_text(
            "seconds,x,y,z,active,arrived,swimming,jump,health,prompt,forward\n"
            "0,0,0,0,1,0,0,0,50,0,1\n1,0,80,40,0,1,0,0,50,0,0\n", encoding="utf-8")
        (self.path / "openmw.log").write_text(
            "autowalk within reach at final step remaining=2 projected=280 rise=-17\n", encoding="utf-8")
        case = explore.door_case("base", "Start", "End", "up", "Town", [0, 0, 0], [0, 80, 40], "door")
        row = explore.evidence(self.path, ("pass", 1, 0))
        self.assertTrue(row["final_step_reach"])
        self.assertEqual(row["outcome"], "arrival")
        self.assertFalse(row["stalled"])
        self.assertEqual(explore.summarize({"k": (case, row)})["final_step_reach"], ["k"])
        self.assertEqual(explore.evidence(self.path, ("pass", 1, 1))["outcome"], "engine-error")

    def test_unsafe_step_is_a_stop_without_a_retry_jump(self):
        (self.path / "trace.csv").write_text(
            "seconds,x,y,z,active,arrived,swimming,jump,health,prompt,forward\n"
            "0,0,0,0,1,0,0,0,50,0,1\n1,0,80,0,0,0,0,0,50,0,0\n", encoding="utf-8")
        (self.path / "openmw.log").write_text(
            "autowalk step-charge stopped: no safe landing reason=AutoWalkStepJump at=0,80,0", encoding="utf-8")
        row = explore.evidence(self.path, ("safe-stop", 1, 0))
        self.assertEqual(row["outcome"], "stop")
        self.assertEqual(row["reason"], "AutoWalkStepJump")
        self.assertTrue(row["stalled"])
        self.assertFalse(row["retry_jumps"])

    def test_a_guide_requires_a_forward_connection_and_does_not_imply_arrival(self):
        with (self.path / "trace.csv").open("w", newline="") as file:
            rows = csv.writer(file)
            rows.writerow("seconds x y z active arrived swimming jump health prompt".split())
            rows.writerow([0, 0, 0, 0, 1, 0, 0, 0, 50, 0])
            rows.writerow([10, 0, 3000, 0, 0, 0, 0, 0, 50, 0])
        case = explore.door_case("base", "Start", "End", "up", "Town", [0, 0, 0], [0, 0, 600], "door")
        for connected in (0, 1):
            (self.path / "openmw.log").write_text(
                f"autowalk mesh from goal points=34 checkpoints=3 connected={connected}\n"
                "autowalk progress check elapsed=10 remaining=13000 best=150\n"
                "autowalk test refusal Target. #{Interface:AutoWalkNoProgress}\n", encoding="utf-8")
            row = explore.evidence(self.path, ("safe-stop", 10, 0))
            self.assertEqual(row["outcome"], "stop")
            self.assertEqual(row["reason"], "AutoWalkNoProgress")
            self.assertTrue(row["stalled"])
            result = explore.summarize({"k": (case, row)})
            self.assertEqual(result["goal_detours"], ["k"] if connected else [])
            self.assertFalse(result["recovered_stalls"])

    def test_dialogue_or_a_menu_can_interrupt_a_walk_after_an_incomplete_search(self):
        (self.path / "openmw.log").write_text(
            "autowalk decision result=refused reason=AutoWalkExitSearchLimit limited=1 ms=300\n"
            "autowalk wading exit detour clear=0\n"
            "autowalk test interrupted mode=2\n", encoding="utf-8")
        with (self.path / "trace.csv").open("w", newline="") as file:
            rows = csv.writer(file)
            rows.writerow("seconds x y z active arrived swimming jump health prompt forward side".split())
            rows.writerow([0, 0, 0, 0, 1, 0, 0, 0, 50, 0, 0, 0])
        for status in ("dialogue-opened", "menu-opened"):
            row = explore.evidence(self.path, (status, 1, 0))
            self.assertEqual(row["outcome"], "stop")
            self.assertEqual(row["reason"], status)
            self.assertFalse(row["wading_exits"])
            self.assertFalse(row["stalled"])

    def test_a_newly_loaded_bank_can_resolve_an_initial_refusal(self):
        (self.path / "openmw.log").write_text(
            "autowalk decision result=refused reason=AutoWalkExitSearchLimit limited=1 ms=720\n"
            "autowalk waiting for shore tiles missing=20\n"
            "autowalk rechecking swim after navigation update missing=0 elapsed=2\n"
            "autowalk decision result=offer reason=none channels=2 limited=0 ms=101\n"
            "autowalk crossing offered swim=3000\n"
            "autowalk crossing confirmed damage=0 swim=3000\n"
            "autowalk wading exit detour clear=1 points=3\n", encoding="utf-8")
        case = explore.door_case("base", "Start", "End", "up", "Town", [0, 0, 0], [0, 0, 600], "door")
        with (self.path / "trace.csv").open("w", newline="") as file:
            rows = csv.writer(file)
            rows.writerow("seconds x y z active arrived swimming jump health prompt forward side".split())
            rows.writerow([0, 0, 0, 0, 1, 0, 1, 0, 50, 0, 0, 0])
            rows.writerow([50, 0, 0, 600, 0, 1, 0, 0, 50, 0, 0, 0])
        row = explore.evidence(self.path, ("pass", 50, 0))
        self.assertEqual(row["shore_waits"], 1)
        self.assertEqual(row["shore_rechecks"], 1)
        self.assertEqual(row["channel_guides"], 2)
        self.assertEqual(row["total_search_ms"], 821)
        self.assertEqual(row["outcome"], "arrival")
        self.assertFalse(row["reason"])
        result = explore.summarize({"k": (case, row)})
        self.assertEqual(result["waited_for_shore"], ["k"])
        self.assertEqual(result["rechecked_shore"], ["k"])
        self.assertEqual(result["channel_guides"], ["k"])
        self.assertEqual(result["wading_exits"], ["k"])
        self.assertEqual(result["recovered_stalls"], ["k"])
        self.assertFalse(result["waited_for_detour"])
        self.assertEqual(result["limited"], ["k"])

    def write_walk_trace(self, arrived=False):
        with (self.path / "trace.csv").open("w", newline="") as file:
            rows = csv.writer(file)
            rows.writerow("seconds x y z active arrived swimming jump health prompt forward side".split())
            rows.writerow([0, 0, 0, 600, 1, 0, 0, 0, 50, 0, 0, 0])
            if arrived:
                rows.writerow([50, 0, 0, 0, 0, 1, 0, 0, 50, 0, 0, 0])

    def test_loading_notice_keeps_the_refusal_reason(self):
        self.write_walk_trace()
        (self.path / "openmw.log").write_text(
            "autowalk incomplete map reason=AutoWalkDescentSearchLimit missing=77 remaining=48\n"
            "autowalk route failed reason=AutoWalkDescentSearchLimit initial=0 recheck=0 mesh-retries=0\n"
            "autowalk test refusal Target. #{Interface:AutoWalkDescentSearchLimit} #{Interface:AutoWalkMapLoading}\n",
            encoding="utf-8")
        case = explore.door_case("base", "Start", "End", "down", "Town", [0, 0, 600], [0, 0, 0], "door")
        row = explore.evidence(self.path, ("unreachable", 1, 0))
        self.assertEqual(row["reason"], "AutoWalkDescentSearchLimit")
        result = explore.summarize({"k": (case, row)})
        self.assertEqual(result["map_loading"], ["k"])
        self.assertFalse(result["updated_goals"])
        self.assertFalse(result["waited_for_detour"])

    def test_updated_goal_is_distinct_from_a_reverse_guide_or_refusal(self):
        self.write_walk_trace(arrived=True)
        (self.path / "openmw.log").write_text(
            "autowalk decision result=refused reason=AutoWalkDescentSearchLimit limited=1 ms=100\n"
            "autowalk found walk after projecting the updated destination\n", encoding="utf-8")
        case = explore.door_case("base", "Start", "End", "down", "Town", [0, 0, 600], [0, 0, 0], "door")
        row = explore.evidence(self.path, ("pass", 50, 0))
        self.assertEqual(row["outcome"], "arrival")
        self.assertFalse(row["reason"])
        result = explore.summarize({"k": (case, row)})
        self.assertEqual(result["updated_goals"], ["k"])
        self.assertFalse(result["goal_detours"])
        self.assertFalse(result["map_loading"])

    def test_waiting_for_a_turn_to_load_does_not_imply_a_connection_or_a_stall(self):
        self.write_walk_trace()
        (self.path / "openmw.log").write_text(
            "autowalk mesh from goal points=6 connected=0 loading=1 revision=190\n"
            "autowalk waiting for detour tiles\n"
            "autowalk waiting for detour tiles\n"
            "autowalk route failed reason=AutoWalkAscentSearchLimit\n", encoding="utf-8")
        case = explore.door_case("base", "Start", "End", "up", "Town", [0, 0, 0], [0, 0, 600], "door")
        row = explore.evidence(self.path, ("unreachable", 9, 0))
        self.assertEqual(row["outcome"], "refusal")
        self.assertEqual(row["detour_waits"], 2)
        self.assertFalse(row["stalled"])
        result = explore.summarize({"k": (case, row)})
        self.assertEqual(result["waited_for_detour"], ["k"])
        self.assertFalse(result["map_loading"])
        self.assertFalse(result["goal_detours"])

    def test_short_turns_cover_the_original_request_and_the_recheck(self):
        self.write_walk_trace()
        case = explore.door_case("base", "Start", "End", "up", "Town", [0, 0, 0], [0, 0, 600], "door")
        for counts, total in (("", 0), ("fineSteps=0", 0), ("fineSteps=13", 26)):
            (self.path / "openmw.log").write_text(
                f"autowalk decision result=offer {counts} ms=243\n"
                f"autowalk decision result=refused reason=CrossingChannelChanged {counts} ms=191\n",
                encoding="utf-8")
            row = explore.evidence(self.path, ("safe-stop", 1, 0))
            self.assertEqual(row["fine_steps"], total)
            result = explore.summarize({"k": (case, row)})
            self.assertEqual(result["refined_starts"], ["k"] if total else [])

    def test_completed_walk_overrides_an_earlier_refused_search(self):
        (self.path / "openmw.log").write_text(
            "autowalk decision result=refused reason=AutoWalkAscentSearchLimit steep=300 limited=1\n"
            "autowalk mesh from goal points=34 connected=1\n", encoding="utf-8")
        with (self.path / "trace.csv").open("w", newline="") as file:
            rows = csv.writer(file)
            rows.writerow("seconds x y z active arrived swimming jump health prompt".split())
            rows.writerow([0, 0, 0, 0, 1, 0, 0, 0, 51, 0])
            rows.writerow([32, 0, 2000, 200, 0, 1, 0, 0, 51, 0])
        row = explore.evidence(self.path, ("pass", 32, 0))
        self.assertTrue(row["goal_detour"])
        self.assertTrue(row["limited"])
        self.assertFalse(row["blocked_steps"])
        self.assertFalse(row["reason"])
        self.assertEqual(row["outcome"], "arrival")

    def test_planning_wait_and_knockback_are_not_movement_or_a_stall(self):
        (self.path / "openmw.log").write_text(
            "autowalk decision result=refresh reason=meshChanged limited=0 ms=20\n"
            "autowalk decision result=refused reason=AutoWalkSearchLimit limited=1 ms=140\n"
            "autowalk route failed reason=AutoWalkSearchLimit\n", encoding="utf-8")
        with (self.path / "trace.csv").open("w", newline="") as file:
            rows = csv.writer(file)
            rows.writerow("seconds x y z active arrived swimming jump health prompt forward side".split())
            rows.writerow([0, 1, 2, 3, 1, 0, 0, 0, 50, 0, 0, 0])
            rows.writerow([8, 3, 2, 3, 1, 0, 0, 0, 45, 0, 0, 0])
        outcome = explore.evidence(self.path, ("safe-stop", 8, 0))
        self.assertEqual(outcome["outcome"], "refusal")
        self.assertEqual(outcome["reason"], "AutoWalkSearchLimit")
        self.assertEqual(outcome["max_search_ms"], 140)
        self.assertEqual(outcome["total_search_ms"], 160)
        self.assertEqual(outcome["refreshes"], 1)
        self.assertTrue(outcome["limited"])
        self.assertFalse(outcome["stalled"])
        self.assertIsNone(outcome["first_command"])

    def test_refused_searches_retain_different_obstacle_patterns_for_replay(self):
        def sample(key, counts):
            (self.path / "openmw.log").write_text(
                "autowalk decision result=refresh noSupport=1000\n"
                "autowalk decision result=refused reason=AutoWalkSearchLimit " + counts + "\n", encoding="utf-8")
            with (self.path / "trace.csv").open("w", newline="") as file:
                rows = csv.writer(file)
                rows.writerow("seconds x y z active arrived swimming jump health prompt".split())
                rows.writerow([0, 0, 0, 0, 0, 0, 0, 0, 51, 0])
            case = dict(plugin="test", group="level", key=key, route=dict(start=[0, 0, 0]))
            return case, explore.evidence(self.path, ("unreachable", 0, 0))

        rows = dict(a=sample("a", "clearance=50 steep=1 noSupport=0"), b=sample("b", "steep=30 clearance=2"),
                    c=sample("c", "clearance=4 waterBlocked=3"))
        summary = explore.summarize(rows)
        self.assertEqual(rows["a"][1]["blocked_steps"], dict(clearance=50, steep=1))
        self.assertEqual(summary["frequent_blocks"], dict(clearance=["a", "c"], steep=["b"]))
        self.assertEqual([c["key"] for c in explore.replay_cases(rows, summary)], ["a", "b"])
        summary["details"] = {key: row for key, (_, row) in rows.items()}
        text = explore.overview(summary, [])
        self.assertIn("Initial refusals", text)
        self.assertIn("Insufficient body or head clearance (2)", text)
        self.assertIn("Slope too steep (1)", text)
        self.assertEqual(explore.blocked_steps(["result=refused steep=2", "result=offer steep=5"]), {})

    def test_an_alternate_route_on_confirmation_is_a_stop(self):
        (self.path / "openmw.log").write_text(
            "autowalk crossing offered Hazardous descent\n"
            "autowalk route failed reason=CrossingChanged initial=1 recheck=1\n"
            "autowalk crossing changed reason=CrossingAlternateRoute new proposal=0\n", encoding="utf-8")
        with (self.path / "trace.csv").open("w", newline="") as file:
            rows = csv.writer(file)
            rows.writerow("seconds x y z active arrived swimming jump health prompt".split())
            rows.writerow([0, 1, 2, 3, 1, 0, 0, 0, 50, 1])
            rows.writerow([1, 1, 2, 3, 0, 0, 0, 0, 50, 0])
        outcome = explore.evidence(self.path, ("stopped", 1, 0))
        self.assertEqual(outcome["outcome"], "stop")
        self.assertEqual(outcome["reason"], "CrossingAlternateRoute")
        self.assertEqual(outcome["confirmed"], 0)

    def test_an_actor_probe_is_only_a_reason_when_the_walk_stops_there(self):
        with (self.path / "trace.csv").open("w", newline="") as file:
            rows = csv.writer(file)
            rows.writerow("seconds x y z active arrived swimming jump health prompt".split())
            rows.writerow([0, 0, 0, 0, 1, 0, 0, 0, 50, 0])
            rows.writerow([2, 0, 30, 0, 0, 0, 0, 0, 50, 0])
        for reason in ("AutoWalkActorAhead", "AutoWalkTrapped", "AutoWalkMovingTarget"):
            (self.path / "openmw.log").write_text(
                "autowalk recovery stall actor at 40,50,0 half=30,30,65\n"
                "autowalk recovery stall detour 3 around actor\n"
                f"autowalk stopped short reason={reason} position=0,30,0\n", encoding="utf-8")
            outcome = explore.evidence(self.path, ("stopped", 2, 0))
            self.assertEqual(outcome["outcome"], "stop")
            self.assertEqual(outcome["reason"], reason)
        (self.path / "openmw.log").write_text("autowalk recovery stall actor at 0,40,0\n", encoding="utf-8")
        self.assertEqual(explore.evidence(self.path, ("stopped", 2, 0))["reason"], "")

    def test_an_unreachable_replan_after_movement_is_a_stop(self):
        (self.path / "openmw.log").write_text(
            "autowalk route failed reason=AutoWalkNoConnection initial=0\n", encoding="utf-8")
        with (self.path / "trace.csv").open("w", newline="") as file:
            rows = csv.writer(file)
            rows.writerow("seconds x y z active arrived swimming jump health prompt forward side".split())
            rows.writerow([0, 1, 2, 3, 1, 0, 0, 0, 50, 0, 1, 0])
            rows.writerow([2, 1, 420, 3, 0, 0, 0, 0, 50, 0, 0, 0])
        outcome = explore.evidence(self.path, ("unreachable", 2, 0))
        self.assertEqual(outcome["outcome"], "stop")
        self.assertEqual(outcome["reason"], "AutoWalkNoConnection")

    def test_nearby_starts_use_actual_feet_after_a_refusal(self):
        case = explore.door_case("base", "Start", "End", "water", "Town", [1, 0, 700], [1200, 0, 0], "door")
        key = case["key"]
        result = dict(outcome="refusal", first_position=[2, 0, 550])
        args = SimpleNamespace(run=self.path, manifest=self.path / "nearby.json", step=8, keys=[key])
        point = dict(ground="1", swimming="0", submerged="0")
        with patch.object(explore, "load_run", return_value=(["base"], {key: (case, result)})), \
                patch.object(explore, "trace_rows", return_value=[point]), patch("builtins.print"):
            explore.nearby(args)
            point["submerged"] = "1"
            with self.assertRaisesRegex(ValueError, "No starts"):
                explore.nearby(args)
            args.keys = ["unknown"]
            with self.assertRaisesRegex(ValueError, "Unknown"):
                explore.nearby(args)
        cases = json.loads(args.manifest.read_text(encoding="utf-8"))["cases"]
        self.assertEqual(len({c["key"] for c in cases}), 4)
        self.assertEqual([c["route"]["start"] for c in cases],
                         [[10, 0, 550], [-6, 0, 550], [2, 8, 550], [2, -8, 550]])
        for variant in cases:
            self.assertEqual(variant["parent"], key)
            self.assertFalse(variant["route"]["doorExit"])
            self.assertEqual(variant["restart"], "walk")
            self.assertEqual(variant["route"]["target"], case["route"]["target"])
        self.assertTrue(case["route"]["doorExit"])

    def test_nearby_starts_require_distinct_positions_and_retain_a_successful_control(self):
        case = explore.door_case("base", "Start", "End", "water", "Town", [8, 0, 0], [1200, 0, 0], "door")
        case.update(parent="original", restart="walk", offset=[8, 0])
        file = self.path / "trace.csv"

        def play(x, status):
            file.write_text("seconds,x,y,z,active,arrived,swimming,ground,submerged,jump,health,prompt,forward\n"
                            f"0,{x},0,0,1,{int(status == 'pass')},0,1,0,0,50,0,0\n", encoding="utf-8")
            return explore.evidence(self.path, (status, 2, 0), case)

        arrival, refusal, pushed = play(7, "pass"), play(10, "unreachable"), play(1, "unreachable")
        self.assertEqual(pushed["status"], "invalid-offset")
        rows = {k: (dict(case, key=k), row) for k, row in zip("abc", (arrival, refusal, pushed))}
        summary = explore.summarize(rows)
        self.assertEqual(summary["offsets"]["original"], dict(arrival=["a"], refusal=["b"], setup=["c"]))
        self.assertEqual({q["key"] for q in explore.replay_cases(rows, summary)}, {"a", "b"})
        summary["details"] = {key: row for key, (_, row) in rows.items()}
        self.assertIn("1 had both an arrival", explore.overview(summary, []))
        del rows["b"]
        self.assertFalse(explore.replay_cases(rows, explore.summarize(rows)))

    def test_restarts_use_continuous_intermediate_stretches_only(self):
        rows = [dict(x=x, y=0, z=0, swimming=str(int(700 <= x <= 1800)),
                     ground=str(int(x < 700 or x > 1800)), active="1", prompt="0", submerged="0")
                for x in range(0, 3001, 100)]
        self.assertEqual(list(explore.restart_positions(rows)), [("swim", [1300, 0, 0]), ("walk", [2300, 0, 0])])
        for r in rows[7:19]:
            r["submerged"] = "1"
        for r in rows[19:24]:
            r["prompt"] = "1"
        self.assertEqual(list(explore.restart_positions(rows)), [])

    def test_named_containers_and_ingredients_only_in_loaded_exterior_neighbourhood(self):
        def definition(tag, name, extra=b""):
            body = field(b"NAME", name) + field(b"FNAM", b"Plant") + field(b"MODL", b"fern.nif") + extra
            return struct.pack("<4sIII", tag, len(body), 0, 0) + body

        def placement(name, x):
            return (field(b"FRMR", b"\\1\\0\\0\\0") + field(b"NAME", name) +
                    field(b"DATA", struct.pack("<6f", x, 500, -210, 0, 0, 0)))

        base, mod = self.path / "base.esm", self.path / "mod.esp"
        base.write_bytes(definition(b"CONT", b"fern") + definition(b"INGR", b"moss") +
                         definition(b"CONT", b"deleted") + definition(b"STAT", b"rock"))
        mod.write_bytes(record(b"", (0, 0), False, placement(b"FERN", 1200) + placement(b"moss", 2000) +
                               placement(b"rock", 3000) + placement(b"deleted", 4000)) +
                        record(b"", (2, 0), False, placement(b"fern", 17000)) +
                        record(b"House", (0, 0), True, placement(b"fern", 1500)) +
                        definition(b"CONT", b"deleted", field(b"DELE", b"")))
        found = explore.nearby_objects([base, mod], {(0, 0)})
        self.assertEqual(found, {(0, 0): {(1200, 500, -210): ("Plant", "FERN"),
                                         (2000, 500, -210): ("Plant", "moss")}})

    def test_object_sample_uses_known_footing_even_after_a_refusal(self):
        case = explore.door_case("base.esm", "Fort", "Bay", "level", "Town", [1, 0, 700], [1200, 0, 0], "door")
        start = [2, 0, 550]
        result = dict(outcome="refusal", first_position=start)
        end = (2200, 0, -160)
        args = SimpleNamespace(run=self.path, manifest=self.path / "objects.json", seed=1, count=10)
        plugin = self.path / "base.esm"
        goals = {(0, 0): {end: ("Plant", "fern")}}
        point = dict(ground="1", swimming="0")
        with patch.object(explore, "load_run", return_value=(["base.esm"], {case["key"]: (case, result)})), \
                patch.object(explore, "trace_rows", return_value=[point]), \
                patch.object(explore, "logged_plugins", return_value=[plugin]), \
                patch.object(explore, "nearby_objects", return_value=goals):
            explore.objects(args)
            point["ground"] = "0"
            with self.assertRaisesRegex(ValueError, "grounded"):
                explore.objects(args)
        saved, = json.loads(args.manifest.read_text(encoding="utf-8"))["cases"]
        self.assertEqual(saved["parent"], case["key"])
        self.assertEqual(saved["group"], "descent-dive")
        self.assertEqual(saved["restart"], "walk")
        self.assertEqual(saved["destination"], "Plant")
        self.assertEqual(saved["route"], dict(cell="Town", kind="object", record="fern", start=start,
                                              target=list(end), tolerance=3, timeout=120, crossings=["confirm"] * 6))
        self.assertEqual(explore.object_group([0, 0, 0], end), "dive")
        self.assertEqual(explore.object_group([0, 0, 0], start), "climb")
        self.assertEqual(explore.object_group(start, [0, 0, 0]), "descent")

    def test_observed_submersion_is_independent_of_the_terrain_hint(self):
        with (self.path / "trace.csv").open("w", newline="") as file:
            rows = csv.writer(file)
            rows.writerow("seconds x y z active arrived swimming submerged jump health prompt".split())
            rows.writerow([0, 0, 0, 0, 1, 0, 0, 0, 0, 51, 0])
            rows.writerow([10, 0, 700, -250, 1, 0, 1, 1, 0, 51, 0])
            rows.writerow([21, 0, 2100, 50, 0, 1, 0, 0, 0, 51, 0])
        row = explore.evidence(self.path, ("pass", 21, 0))
        case = dict(plugin="test", group="level", key="k", route=dict(start=[0, 0, 0]))
        result = explore.summarize({"k": (case, row)})
        self.assertEqual(result["submerged"], ["k"])
        self.assertEqual(result["arrived_after_swim"], ["k"])
        row["outcome"] = "stop"
        self.assertFalse(explore.summarize({"k": (case, row)})["arrived_after_swim"])

    def test_uphill_return_uses_settled_endpoints_and_no_approvals(self):
        case = explore.door_case("base.esm", "A", "B", "inside-down", "Hall",
                                 [0, 0, 640], [1200, 1, 200], "door", "Hall")
        result = dict(outcome="arrival", damage=0, jumped=False, swam=False, prompts=0, combat_hits=0)
        route = self.path / "returns.json"
        args = SimpleNamespace(run=self.path, manifest=route, min_rise=256)
        points = [dict(x=x, y=8, z=z, ground="1", submerged="0", prompt="0")
                  for x, z in ((4, 560), (600, 412), (1160, 304))]
        with patch.object(explore, "load_run", return_value=(["base.esm"], {case["key"]: (case, result)})), \
                patch.object(explore, "trace_rows", return_value=points):
            explore.returns(args)
            args.min_rise += 1
            with self.assertRaisesRegex(ValueError, "downhill"):
                explore.returns(args)
        saved, = json.loads(route.read_text(encoding="utf-8"))["cases"]
        self.assertEqual(saved["parent"], case["key"])
        self.assertEqual((saved["source"], saved["destination"], saved["restart"]), ("B", "A", "walk"))
        start, end = [1160, 8, 304], [4, 8, 560]
        self.assertEqual(saved["key"], explore.journey_key(start, end, "Hall"))
        self.assertEqual(saved["route"], dict(cell="Hall", kind="point", start=start, target=end,
                                              tolerance=64, timeout=120))

    def test_uphill_return_skips_unsafe_or_incomplete_walks(self):
        case = explore.door_case("base.esm", "A", "B", "down", "Town", [0, 0, 520], [1200, 0, 20], "door")
        result = dict(outcome="arrival", damage=0, jumped=False, swam=False, prompts=0, combat_hits=0)
        args = SimpleNamespace(run=self.path, manifest=self.path / "returns.json", min_rise=256)
        points = [dict(x=x, y=8, z=z, ground="1", submerged="0", prompt="0")
                  for x, z in ((4, 520), (600, 300), (1160, 20))]
        for field, value in (("outcome", "stop"), ("damage", 1), ("jumped", True), ("swam", True),
                             ("prompts", 1), ("combat_hits", 1), ("ground", "0"), ("submerged", "1")):
            row = dict(result, **{field: value})
            trace = [points[0], dict(points[1], **{field: value}), points[-1]]
            data = [], {"key": (case, row)}
            with self.subTest(field=field), patch.object(explore, "load_run", return_value=data), \
                    patch.object(explore, "trace_rows", return_value=trace):
                with self.assertRaisesRegex(ValueError, "downhill"):
                    explore.returns(args)

    def test_verifies_actual_load_order_including_extra_scripts(self):
        sources = ["base.esm", "location.esp"]
        order = ["Base.esm", "fixture.omwscripts", "location.esp"]
        entry = dict(loaded=order, outcome="arrival")
        self.assertEqual(explore.check_content(sources, [entry]), tuple(order))
        with self.assertRaises(ValueError):
            explore.check_content(sources[::-1], [entry])
        with self.assertRaises(ValueError):
            explore.check_content(sources, [entry, dict(entry, loaded=sources)])

    def test_setup_errors_do_not_mask_content_mismatches(self):
        item = dict(outcome="setup", loaded=["base.esm"])
        self.assertEqual(explore.check_content(["base.esm"], [item]), ("base.esm",))
        with self.assertRaisesRegex(ValueError, "missing or out of order"):
            explore.check_content(["other.esm"], [item])
        with self.assertRaisesRegex(ValueError, "inconsistent"):
            explore.check_content(["base.esm"], [item, dict(item, loaded=["base.esm", "script"])])
        with self.assertRaisesRegex(ValueError, "No usable journeys"):
            explore.check_content(["base.esm"], [dict(item, loaded=[])])

    def test_report_saves_setup_diagnostics_and_requires_comparable_starts(self):
        case = explore.door_case("base", "Start", "End", "level", "Town", (0, 0, 0), (1000, 0, 0), "door")
        key = case["key"]

        def record_run(name, start):
            run = self.path / name
            profile = run / key
            profile.mkdir(parents=True)
            explore.save(run / "manifest.json", dict(content=["base"], cases=[case]))
            explore.save(profile / "route.json", case["route"])
            (profile / "openmw.log").write_text("Loading content file base\n", encoding="utf-8")
            status = "invalid-exit"
            if start is not None:
                status = "pass"
                (profile / "trace.csv").write_text(
                    f"seconds,x,y,z,active,arrived,swimming,jump,health,prompt\n0,0,0,{start},0,1,0,0,50,0\n",
                    encoding="utf-8")
            explore.save(run / "summary.json", [dict(key=key, status=status, seconds=0, engine_exit=0)])
            return run

        failed, old, updated = record_run("bad", None), record_run("old", 0), record_run("updated", 100)
        with patch("builtins.print"):
            self.assertEqual(explore.report(SimpleNamespace(run=failed, before=None)), 1)
            self.assertEqual(explore.report(SimpleNamespace(run=updated, before=old)), 1)
        text = (failed / "report.md").read_text(encoding="utf-8")
        self.assertIn("## Setup failures", text)
        self.assertIn(f"[invalid-exit]({key}/openmw.log) (1)", text)
        self.assertNotIn("Initial refusals", text)
        self.assertIn("No comparable starts", (updated / "report.md").read_text(encoding="utf-8"))

    def test_replay_prioritizes_regressions_and_groups_repeat_failures(self):
        def case(key, outcome, reason="", check="", **fields):
            return (dict(key=key, route={"cell": key}, **fields),
                    dict(outcome=outcome, reason=reason, check=check, status=outcome))

        rows = dict(a=case("a", "arrival"), b=case("b", "refusal", "limit"),
                    c=case("c", "refusal", "limit"), d=case("d", "setup"),
                    e=case("e", "stop", "changed", "bank"), f=case("f", "stop", "changed", "channel"),
                    g=case("g", "refusal", "limit", restart="swim"), h=case("h", "arrival"))
        result = dict(comparison=dict(changes=dict(lost=["c"])), over_estimate=["h"], stalls=["h"])
        replay = explore.replay_cases(rows, result)
        self.assertEqual([(c["key"], c["review"]) for c in replay],
                         [("c", "lost"), ("h", "over_estimate"), ("e", "changed"),
                          ("f", "changed"), ("g", "limit")])
        self.assertEqual(replay, explore.replay_cases(dict(reversed(list(rows.items()))), result))
        self.assertEqual(replay[-1]["restart"], "swim")
        self.assertEqual(replay[0]["route"], rows["c"][0]["route"])
        self.assertNotIn("review", rows["c"][0])
        self.assertEqual(explore.replay_cases({"a": rows["a"]}, {}), [])

    def test_overview_separates_matched_results_and_links_to_concrete_replays(self):
        key = "1234567890abcdef"
        case = dict(plugin="test", group="drop", source="Test [A]", destination="Door\n2", key=key,
                    route=dict(start=[0, 0, 0]))
        row = dict(status="safe-stop", reason="AutoWalkStalled", outcome="stop", check="approach",
                   stalled=True, damage=0)
        data = explore.summarize({key: (case, row)})
        data["details"] = {key: row}
        self.assertNotIn("Matched journeys", explore.overview(data, []))
        data["comparison"] = dict(before=dict(arrival=1), after=dict(stop=1), changes=dict(lost=[key]))
        text = explore.overview(data, [dict(case, review="lost")])
        self.assertIn("| arrival | 1 | 0 |", text)
        self.assertIn("| stop | 0 | 1 |", text)
        self.assertIn(r"[Test \[A\] to Door 2](" + key + "/openmw.log)", text)
        self.assertIn("lost, AutoWalkStalled, approach", text)

    def test_overview_distinguishes_the_same_failure_before_and_after_a_prompt(self):
        case = dict(plugin="test", group="up", room="Hall [1]", source="A", destination="B", route={})
        row = dict(status="unreachable", reason="AutoWalkSearchLimit", check="", stalled=False, damage=0)
        rows = {key: (case, dict(row, outcome=result)) for key, result in
                (("first", "refusal"), ("second", "stop"), ("third", "stop"))}
        data = explore.summarize(rows)
        data["details"] = {key: value for key, (_, value) in rows.items()}
        text = explore.overview(data, [dict(case, key="second", review="lost")])
        self.assertIn("Initial refusals\n\n- AutoWalkSearchLimit (1)", text)
        self.assertIn("Stops after an offer or movement\n\n- AutoWalkSearchLimit (2)", text)
        self.assertIn(r"[A to B inside Hall \[1\]](second/openmw.log)", text)

    def test_timing_pairs_require_the_same_start_and_both_measurements(self):
        def sample(ms, entry, z=0):
            case = dict(plugin="test", group="up", route=dict(start=[0, 0, 0]))
            row = dict(outcome="arrival", first_position=[0, 0, z], damage=0, stalled=False,
                       total_search_ms=ms, first_command=entry)
            return case, row

        earlier = dict(a=sample(1000, 0), b=sample(0, None), c=sample(None, 4), d=sample(3000, 15))
        now = dict(a=sample(2500, 1), b=sample(500, 7), c=sample(2900, 2), d=sample(3000, 9, 60))
        result = explore.summarize(now)
        result["comparison"] = explore.matched_outcomes(earlier, now)
        values = result["comparison"]["timings"]
        self.assertEqual(values["total_search_ms"],
                         dict(count=2, earlier=dict(median=500, p95=1000), current=dict(median=1500, p95=2500)))
        self.assertEqual(values["first_command"]["count"], 2)
        self.assertEqual(values["first_command"]["earlier"]["median"], 2)
        self.assertNotIn("map_wall_seconds", values)
        self.assertEqual(result["timings"]["total_search_ms"]["count"], 4)
        self.assertIn("| Total search time | 2 | 0.50 | 1.50 | 1.00 | 2.50 |", explore.overview(result, []))

    def test_timing_uses_nearest_rank_for_the_95th_percentile(self):
        rows = {k: ({}, dict(map_wall_seconds=k / 10)) for k in range(1, 21)}
        values = explore.timings(rows, rows.keys())["map_wall_seconds"]
        self.assertEqual(values["current"]["p95"], 1.9)
        self.assertNotIn("earlier", values)

    def test_distance_groups_compare_only_the_same_starts_and_separate_stops(self):
        def row(outcome, z=0):
            return dict(outcome=outcome, first_position=[0, 0, z], damage=0, stalled=False,
                        reason="", status=outcome, check="")

        before, rows = {}, {}
        # A steep rise can have a very short horizontal distance.
        for key, group, metres, old, new in (("a", "up", 12, "refusal", "arrival"),
                                             ("b", "up", 49, "refusal", "stop"),
                                             ("c", "up", 50, "arrival", "refusal"),
                                             ("d", "up", 100, "stop", "arrival"),
                                             ("e", "down", 10, "arrival", "arrival"),
                                             ("f", "up", 10, "refusal", "setup"),
                                             ("g", "up", 10, "refusal", "arrival")):
            route = dict(start=[0, 0, 0], target=[0, metres * explore.UNITS_PER_METRE, 7200])
            case = dict(plugin="test", group=group, route=route)
            before[key] = case, row(old)
            rows[key] = case, row(new, 60 if key == "g" else 0)

        data = explore.summarize(rows)
        data["details"] = {k: r for k, (_, r) in rows.items()}
        data["comparison"] = explore.matched_outcomes(before, rows)
        bands = data["comparison"]["by_distance"]
        self.assertEqual(bands["Under 50 m"]["up"], dict(before=dict(refusal=2), after=dict(arrival=1, stop=1)))
        self.assertEqual(bands["Under 50 m"]["down"]["after"], dict(arrival=1))
        self.assertEqual(bands["50 to under 100 m"]["up"]["after"], dict(refusal=1))
        self.assertEqual(bands["100 m and above"]["up"]["before"], dict(stop=1))
        text = explore.overview(data, [])
        self.assertIn("| up | 2 | 0 | 1 | 2 | 0 | 1 |", text)
        self.assertLess(text.index("Under 50 m"), text.index("100 m and above"))

    def test_earlier_refusals_that_turn_into_stops_stay_visible_for_replay(self):
        def pair(key, outcome, z=0):
            case = dict(key=key, plugin="test", group="up", source="A", destination="B", route=dict(start=[0, 0, 0]))
            row = dict(outcome=outcome, first_position=[0, 0, z], damage=0, stalled=False,
                       reason="limit" if outcome != "arrival" else "", status="test", check="")
            return case, row

        before = {k: pair(k, "refusal") for k in "abcdef"}
        rows = {k: pair(k, o) for k, o in zip("abcde", ["arrival", "stop", "stop", "timeout", "refusal"])}
        rows["f"] = pair("f", "arrival", 100)
        data = explore.summarize(rows)
        data["details"] = {k: row for k, (_, row) in rows.items()}
        comparison = explore.matched_outcomes(before, rows)
        self.assertEqual(comparison["before"], dict(refusal=5))
        self.assertEqual(comparison["after"], dict(arrival=1, stop=2, timeout=1, refusal=1))
        self.assertEqual(comparison["transitions"]["refusal"],
                         dict(arrival=["a"], stop=["b", "c"], timeout=["d"], refusal=["e"]))
        data["comparison"] = comparison
        replay = explore.replay_cases(rows, data)
        self.assertEqual([item["key"] for item in replay], ["b", "c", "d", "e"])
        self.assertEqual(replay[1]["review"], "earlier refusal")
        text = explore.overview(data, replay)
        self.assertIn("What happened to previously refused journeys", text)
        self.assertIn("- Arrival (1)\n- Refusal (1)\n- Stop (2)\n- Timeout (1)", text)

    def test_comparison_excludes_missing_target_or_different_starts(self):
        def pair(outcome, z=0):
            return {"route": {}}, dict(outcome=outcome, first_position=[0, 0, z], damage=0, stalled=False)

        before = dict(a=pair("arrival"), b=pair("refusal"), c=pair("setup"), d=pair("arrival", 100))
        after = dict(a=pair("stop"), b=pair("arrival"), c=pair("arrival"), d=pair("stop"))
        changes = explore.compare(before, after)
        self.assertEqual(changes["lost"], ["a"])
        self.assertEqual(changes["gained"], ["b"])
        self.assertEqual(changes["excluded"], ["c", "d"])
        after["b"] = pair("engine-error")
        self.assertEqual(explore.compare(before, after)["new_engine_errors"], ["b"])
        after["b"][1]["first_position"] = None
        changes = explore.compare(before, after)
        self.assertEqual(changes["new_engine_errors"], ["b"])
        self.assertIn("b", changes["excluded"])
        after["b"][0]["route"]["cell"] = "elsewhere"
        with self.assertRaises(ValueError):
            explore.compare(before, after)


if __name__ == "__main__":
    unittest.main()
