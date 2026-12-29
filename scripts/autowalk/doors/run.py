"""Verify door activation, dialogue and speech in isolated profiles."""
import argparse
import re
from pathlib import Path
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))
from test_autowalk import DEFAULT_ENGINE, ROOT, read_route, run_route

CASES = ("correct", "wrong", "none", "removed", "trap", "veto", "unlocked", "bank", "keyless")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--guild", type=Path, help="Directory containing Barristers Guild OE Questline.esp")
    parser.add_argument("--cases", nargs="+", choices=CASES, default=CASES)
    args = parser.parse_args()
    output = ROOT / "build-autowalk"
    output.mkdir(exist_ok=True)
    root = Path(tempfile.mkdtemp(dir=output, prefix="keys-"))
    print(root, flush=True)
    failed = []
    for case in args.cases:
        bank = case in ("bank", "keyless")
        route = read_route(HERE.parent / "bank-locked-cell.json" if bank else HERE / "varadrin.json")
        if case in ("veto", "unlocked"):
            route["start"] = [900, 9000, 1217]
        data = root / (case + "-data")
        (data / "scripts").mkdir(parents=True)
        setup = (HERE / "setup.lua").read_text(encoding="utf-8")
        (data / "scripts/keys.lua").write_text(f"local case = '{case}'\n" + setup, encoding="utf-8")
        (data / "keys.omwscripts").write_text("GLOBAL: scripts/keys.lua\n", encoding="utf-8")
        config = f'data="{data.as_posix()}"\n'
        if not bank and args.guild:
            config += f'data="{args.guild.resolve().as_posix()}"\ncontent=Barristers Guild OE Questline.esp\n'
        profile = root / case
        status, seconds, code = run_route(
            DEFAULT_ENGINE, profile, route, False, config=config + "content=keys.omwscripts\n"
        )
        log = (profile / "openmw.log").read_text(encoding="utf-8", errors="replace")
        success = case in ("correct", "bank", "unlocked")
        expected = "stopped" if case in ("removed", "veto") else "unreachable"
        checks = ["MW48 ready"]
        if success:
            expected = "pass"
            checks.append("MW48 opened")
        else:
            identity = re.search(r"MW48 ready (\S+)", log)
            checks.extend(["Door selected in the scanner.", "same level"])
            if identity:
                checks.append(f"autowalk blocking door {identity[1]} ")
            else:
                checks.append("missing door reference")
            if case in ("none", "wrong", "trap"):
                checks.append("9.5 metres north")
            if bank:
                checks.append("No key is assigned")
            else:
                checks.extend(["Cell Door", "Locked, level 15", "Ebon Tower Prison Level 3 Key"])
                checks.append("You have" if case in ("trap", "veto") else "You don’t have")
            if case == "trap":
                checks.append("Trapped.")
            if case == "removed":
                checks.append("MW48 removed")
            if case == "veto":
                checks.extend(["MW48 veto", "Activate it manually."])
        missing = [marker for marker in checks if marker not in log]
        if success and "autowalk blocking door" in log:
            missing.append("clear route")
        if log.count("MW48 veto") > 1:
            missing.append("single activation")
        if code != 0 or status != expected or missing or ("MW48 opened" in log) != success:
            failed.append(case)
        print(case, status, seconds, code, missing, flush=True)
    if failed:
        sys.exit("Failed cases: " + ", ".join(failed))


if __name__ == "__main__":
    main()
