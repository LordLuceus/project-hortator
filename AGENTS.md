# Repository Guidelines

## Project Structure

- `apps/openmw/` contains the game engine, `apps/opencs/` the editor, and `apps/launcher/` the launcher. Put reusable libraries in `components/`.
- This fork keeps accessibility features in `apps/openmw/mwaccessibility/` and GUI support in `apps/openmw/mwgui/accessibility/`. Route GUI announcements through `MWGui::A11y::say` for consistent localization and speech queuing. Update `ACCESSIBILITY_KEYS.md` when shortcuts change.
- `files/data/` holds Lua scripts, MyGUI layouts, sounds, and textures. Add new game UI strings to the YAML localization files in `files/data/l10n/`.

## Local Windows Build

From PowerShell at the repository root, reuse the existing `MSVC2022_64` build tree. The batch files hardcode this checkout and Visual Studio 2022 Build Tools paths.

```powershell
.\build_dev.bat
.\MSVC2022_64\RelWithDebInfo\openmw.exe
```

`build_dev.bat` builds only `openmw`. Run `.\reconfigure_dev.bat` before building to refresh the embedded Git revision with LTO disabled.

## Project Hortator Scripts

- Edit root `ACCESSIBILITY_*.md` sources. Run `.\scripts\build_docs.ps1 -Check` to generate and validate HTML using `scripts/a11y-html/`.
- Under `scripts/`, use `check_doc_keys.ps1` to check documented shortcuts against handlers and `check_cutscene_descriptions.ps1` to verify resource registration.
- Run `.\scripts\preflight_release.ps1` before packaging. `build_beta.bat` builds the engine and companion tools. `package_beta.bat` builds them, regenerates docs, smoke-tests the staged executable, and writes a dated ZIP to Documents. Reserve `build_patch.bat` for executable-only changes.

## Separate Ninja Build for Tests

Install dependencies via [CONTRIBUTING.md](CONTRIBUTING.md), then enable and build both test suites.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_COMPONENTS_TESTS=ON -DBUILD_OPENMW_TESTS=ON
cmake --build build --target openmw components-tests openmw-tests
```

## Coding Style and Naming

Use C++20, four spaces per indentation level, and the 120-column limit in `.clang-format`. Follow neighboring code for names such as `WorldManager`, `getWorld`, and `mWorld`. Use lowercase filenames for `.cpp` and `.hpp` pairs. CI uses `clang-format-14`. Avoid unrelated formatting changes.

## Testing

Add Google Test regressions under `apps/components_tests/`, `apps/openmw_tests/`, or `apps/opencs_tests/`. Register new files in the suite's `CMakeLists.txt`. Follow local patterns such as `testcompressedbsafile.cpp` and `TEST(CompressedBSAFileTest, shouldHandleEmpty)`.

Run `./build/components-tests` and `./build/openmw-tests`. To isolate one suite, use `./build/components-tests --gtest_filter="CompressedBSAFileTest.*"`. For editor tests, enable `BUILD_OPENCS_TESTS`, build and run `openmw-cs-tests`.

## Commits and Merge Requests

Use short, imperative subjects such as `Add watchdog unit tests`. Keep each GitLab merge request focused on one fix or feature. Link the issue with `Closes #123` or `Related to #123`.

The upstream template requires contributors to write their own descriptions without AI. Explain the rationale and test steps, attach before-and-after screenshots or video for visual changes, and verify local behavior and CI on your fork.
