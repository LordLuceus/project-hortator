# Repository Guidelines

## Project Structure

- `apps/openmw/` contains the game engine, `apps/opencs/` the editor, and `apps/launcher/` the launcher. Put reusable libraries in `components/`.
- This fork keeps accessibility features in `apps/openmw/mwaccessibility/` and GUI support in `apps/openmw/mwgui/accessibility/`. Route GUI announcements through `MWGui::A11y::say` for consistent localization and speech queuing. Update `ACCESSIBILITY_KEYS.md` when shortcuts change.
- `files/data/` holds Lua scripts, MyGUI layouts, sounds, and textures. Add new game UI strings to the YAML localization files in `files/data/l10n/`.

## Local Windows Build

Reuse `MSVC2022_64`. For initial setup, run `bash run_prebuild.sh` in Git Bash from a checkout without spaces. The wrappers detect VS 2022 or accept `HORTATOR_VCVARS64` pointing to `vcvars64.bat`. In PowerShell, run

```powershell
.\build_dev.bat
.\MSVC2022_64\RelWithDebInfo\openmw.exe
```

`build_dev.bat` builds only the engine. Use `reconfigure_dev.bat` to refresh the revision and disable LTO, `build_openmw.bat` for Release, or `build_esmtool.bat` for esmtool.

## Keep Documentation Current

- Update affected documentation in the same change as the code. Before committing, check the diff for changes to player behaviour, controls, announcements, setup, testing and contributor workflows.
- Record every player-facing fix or feature in `ACCESSIBILITY_CHANGELOG.md` under the appropriate date, newest first. Describe what changed for the player. Update `ACCESSIBILITY_README.md` and `ACCESSIBILITY_KEYS.md` wherever their guidance is affected.
- Keep contributor guides and script READMEs in sync with tooling changes. After editing accessibility docs, run `.\scripts\build_docs.ps1 -Check` and resolve any failures.

## Project Hortator Scripts

- Edit root `ACCESSIBILITY_*.md` sources. Run `.\scripts\build_docs.ps1 -Check` to generate and validate HTML using `scripts/a11y-html/`.
- Under `scripts/`, use `check_doc_keys.ps1` to check documented shortcuts against handlers and `check_cutscene_descriptions.ps1` to verify resource registration.
- Run `.\scripts\preflight_release.ps1` first. `build_beta.bat` builds all tools. `package_beta.bat` builds and smoke-tests a full beta. Reserve `build_patch.bat` for engine-only changes. Both packages include Pandoc-generated docs. ZIPs go to Documents or `HORTATOR_PACKAGE_DIR`. Move existing same-day archives before retrying.

## Separate Ninja Build for Tests

See [CONTRIBUTING.md](CONTRIBUTING.md) for dependencies.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_COMPONENTS_TESTS=ON -DBUILD_OPENMW_TESTS=ON
cmake --build build --target openmw components-tests openmw-tests
```

## Coding Style and Naming

Use C++20, four spaces per indentation level, and the 120-column limit in `.clang-format`. Follow neighboring code for names such as `WorldManager`, `getWorld`, and `mWorld`. Use lowercase filenames for `.cpp` and `.hpp` pairs. CI uses `clang-format-14`. Avoid unrelated formatting changes.

## Autowalk and Navigation

Fix the underlying navigation problem so the same solution works across the base game and mods.
Use specific routes from bug reports as reproductions and regression tests. Never hard-code cell names,
record IDs, coordinates, waypoints or per-route exceptions in navigation logic to make a particular trip pass.
Base decisions on general conditions such as geometry, clearance, door state and movement progress.
Verify the fix on the reported route and a different route that exercises the same behavior.

## Testing

Add Google Test regressions under `apps/components_tests/`, `apps/openmw_tests/`, or `apps/opencs_tests/`. Register new files in the suite's `CMakeLists.txt`. Follow local patterns such as `testcompressedbsafile.cpp` and `TEST(CompressedBSAFileTest, shouldHandleEmpty)`.

Run `./build/components-tests` and `./build/openmw-tests`. To isolate one suite, use `./build/components-tests --gtest_filter="CompressedBSAFileTest.*"`. For editor tests, enable `BUILD_OPENCS_TESTS`, build and run `openmw-cs-tests`.

### In-game autowalk tests

For autowalk and navigation changes, use the [route harness](scripts/autowalk/README.md) to reproduce the issue and check the fix in OpenMW. Rebuild with `.\build_dev.bat` after engine changes. To test another route, copy and edit a JSON example in `scripts/autowalk/`. Route edits need no rebuild.

```powershell
python scripts/test_autowalk.py scripts/autowalk/balmora-guild.json
```

The Balmora example uses Morrowind. The MW-5 regression in `bank-exit.json` requires Tamriel Rebuilt. The runner uses isolated profiles and suppresses audio and speech. On Windows, add `--visible` to watch. Check the printed run directory for `summary.json` and each profile's `trace.csv` and `openmw.log`. A pass requires arrival, the target-specific distance check and a clean engine exit.

## Commits and Merge Requests

Use short, imperative subjects such as `Add watchdog unit tests`. Keep each GitLab merge request focused on one fix or feature. Link the issue with `Closes #123` or `Related to #123`.

The upstream template requires contributors to write their own descriptions without AI. Explain the rationale and test steps, attach before-and-after screenshots or video for visual changes, and verify local behavior and CI on your fork.
