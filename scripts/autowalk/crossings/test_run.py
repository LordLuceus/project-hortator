"""Check saved-game isolation and the crossing measurements without starting OpenMW."""

import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock, patch

if __package__:
    from . import run
else:
    import run


class CrossingHarness(unittest.TestCase):
    def test_only_loads_a_private_copy_of_the_save(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            profile = root / "test"
            save = root / "original.omwsave"
            save.write_bytes(b"untouched")

            def play(command, **options):
                copy = command[command.index("--load-savegame") + 1]
                self.assertEqual(copy, profile / "replay.omwsave")
                self.assertEqual(copy.read_bytes(), save.read_bytes())
                self.assertEqual(command[command.index("--user-data") + 1], profile)
                self.assertNotIn(save, command)
                self.assertEqual(options["env"]["OPENMW_AUTOWALK_TEST"], "1")
                copy.write_bytes(b"test only")
                (profile / "trace.csv").touch()
                (profile / "result.txt").write_text("cancelled 2.5", encoding="utf-8")
                return Mock(returncode=0)

            with patch("test_autowalk.subprocess.run", side_effect=play):
                result = run.run_route(root / "openmw", profile, {"cell": "test"}, True, replay=save)
            self.assertEqual(result, ("cancelled", 2.5, 0))
            self.assertEqual(save.read_bytes(), b"untouched")

    def test_load_applies_without_a_spell_or_health_override(self):
        with tempfile.TemporaryDirectory() as directory:
            job = Path(directory)
            case = run.Case("para-ad", walk=True, burden=45)
            run.prepare(job, "loaded", case, "off1")
            data = job / "fixtures" / "loaded"
            manifest = (data / "collision.omwscripts").read_text(encoding="utf-8")
            self.assertIn("PLAYER: scripts/crossings/effects.lua", manifest)
            script = (data / "scripts" / "crossings" / "effects.lua").read_text(encoding="utf-8")
            self.assertIn("effect, duration, burden = '', nil, 45", script)

    def test_manual_return_requires_a_door_or_object(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "route.json"
            route = dict(cell="test", start=[0, 0, 0], target=[0, 0, -100], kind="point", measureReturn=True)
            path.write_text(json.dumps(route), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "measureReturn"):
                run.read_route(path)
            route.update(kind="object", record="test")
            path.write_text(json.dumps(route), encoding="utf-8")
            self.assertEqual(run.read_route(path), route)

    def test_approach_excludes_pauses_and_keeps_the_first_forecast(self):
        log = """
autowalk dive estimate toDive=40 breath=20 breathing=45 coverage=5
autowalk crossing confirmed risk=drowning-risk walkSeconds=3
autowalk dive estimate toDive=2 breath=20 breathing=0 coverage=0
autowalk crossing confirmed risk=combat walkSeconds=49
autowalk diving elapsed=0.1 breath=20 coverage=0 walkSeconds=49.1
autowalk crossing completed acceptedLoss=0 walkSeconds=58.6
autowalk test manual return seconds=12.3 minBreath=0 turns=1 reason=death-on-return
"""
        rows = [dict(seconds="55", submerged="0", breath="20"), dict(seconds="64", submerged="1", breath="11")]
        result = run.dive_measurements(log, rows)
        self.assertEqual([e["coverage"] for e in result["estimates"]], [5, 0])
        self.assertEqual(result["confirmations"], 2)
        self.assertEqual(result["approach_seconds"], 46.1)
        self.assertEqual(result["dive_seconds"], 9.5)
        self.assertEqual(result["submerged_seconds"], 9)
        self.assertEqual(result["breath_left"], 11)
        self.assertEqual(result["manual_return"]["failure"], "death-on-return")
        self.assertEqual(result["manual_return"]["seconds"], 12.3)

    def test_route_timeout_accounts_for_scripted_holds(self):
        def seconds(name):
            return run.decision_seconds(run.responses(run.CASES[name]))

        self.assertEqual(seconds("actor-side"), 0)
        self.assertEqual(seconds("island-exhausted-go"), 2)
        self.assertEqual(seconds("high-delay-cancel"), 10 + 4)
        self.assertEqual(seconds("tall-terraces-delay-first"), 25 + 6)
        self.assertEqual(seconds("para-ad-interrupt"), 2)

    def test_warning_alone_is_not_a_dive(self):
        log = "autowalk dive estimate toDive=15 breath=20 breathing=inf coverage=inf"
        result = run.dive_measurements(log, [])
        self.assertEqual(result["estimates"][0]["coverage"], "permanent")
        self.assertEqual(result["confirmations"], 0)
        self.assertNotIn("at_dive", result)
        self.assertNotIn("manual_return", result)


if __name__ == "__main__":
    unittest.main()
