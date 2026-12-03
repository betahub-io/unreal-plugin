# BetaHub Unreal Plugin — working notes

The repository root **is** the shipped plugin: `BetaHubBugReporter.uplugin` sits beside
`Source/` and `Content/`. Anything added at the top level is inside the plugin folder.

## UMG widgets are generated, not hand-edited

`Content/BugReportForm.uasset`, `Content/BugReportFormPopup.uasset` and the report screen's
`Content/BH_*.uasset` are **build output**. The source of truth is `widgets/*.json` — for the
`BH_*` widgets compiled from `widgets/BH_*.umg.xml` and `widgets/BH_Widgets.umg.css`. They are
committed only because Unreal cannot load anything else.

The `BH_*` markup and its stylesheet are generated too: their source is `ui/*.bhui.xml` in
[betahub-io/game-ui](https://github.com/betahub-io/game-ui), shared with the Godot addon. Edit there,
then regenerate (checkouts side by side):

```sh
(cd ../game-ui && python3 -m bhui umg --out ../unreal-plugin/widgets)
python3 tools/umg_markup.py compile widgets/BH_ReportScreen.umg.xml   # each changed asset
python3 tools/umg_markup.py styles && python3 tools/umg_markup.py check
```

The stylesheet's runtime part (theme tokens `--bh-*`, `Type.class` state rules) is compiled into
`Source/.../Private/Generated/BH_WidgetStyles.inl` by `python3 tools/umg_markup.py styles`;
`umg_markup.py check` reports a stale one.

```sh
$EDITOR widgets/BugReportForm.json        # or widgets/<Asset>.umg.xml, compiled by tools/umg_markup.py
python3 tools/validate_widget_json.py widgets/BugReportForm.json   # ~1s, no Unreal
python3 tools/json_to_html.py widgets/BugReportForm.json -o /tmp/p.html   # ~1s, layout within 1px of UE 5.3
# then regenerate on the build box — see tools/README.md
```

Editing the `.uasset` directly in the Unreal Editor is not wrong, but the JSON must be
re-exported afterwards or the next regeneration silently reverts the change.

Full workflow, tool list and gotchas: **`tools/README.md`**.

### Non-negotiable constraints

- **Generate under UE 5.3 only.** Later engines write a format UE 5.3 cannot load, which
  breaks every 5.3 customer. `tools/ue_generate_widgets.py` refuses other versions. This has
  already happened once — commit `0503b80`, "Recreate widgets for Unreal 5.3". The same
  applies to `Content/Fonts/`, built by `tools/ue_import_fonts.py`.
- **`tools/` and `widgets/` are developer-only and must never ship.** They are excluded by
  `RunUAT BuildPlugin` (which copies only the plugin's standard folders plus
  `Config/FilterPlugin.ini`) and by `.gitattributes` for source archives. **Never add a
  second `*.uplugin` to this repo** — that is what would make the dev module discoverable
  and shippable. Its manifest is deliberately stored as `.uplugin.in`.
- **Renaming a widget can break the plugin at runtime.** `meta=(BindWidget)` binds by name;
  a mismatch is a null at runtime, not a build error. The validator checks this — run it.

### Traps that cost real time

- **Two widget trees exist and both resolve by path.** `Asset.Name_C:WidgetTree` is compiled
  output regenerated on load — writes there are silently discarded and the save still
  reports success. Only `Asset.Name:WidgetTree` is authoritative.
- **The `.T3D` export omits defaults**, so a property left at its class default is simply
  absent from the JSON. Six of thirteen text widgets carry no `Font` at all; their real size
  is UMG's default 24 Bold. This goes down to single struct fields: a ButtonSlot `Padding` of
  `{"Left": 2, "Right": 2}` has Top and Bottom at the ButtonSlot default (2), not 0. Never
  infer an absent value — `tools/umg_defaults.json` holds the engine's, dumped from UE 5.3.
- **Slate centres a child with asymmetric padding by the whole difference**, not half of it as
  CSS does (`offset = (allotted - child)/2 + pre - post`). A Border with `Padding: 82 0 82 54`
  and vertical centring put the prompt bar 27px too high. Centre in a sized box and add the
  space as a separate spacer.
- **A runtime state class must not appear in markup.** A `Type.class` rule baked into the asset
  can never be switched off (the runtime only knows the asset's own values); the compiler refuses it.
- **A RoundedBox outline colour shows at 0px width**: Slate antialiases it into the corners. Set
  the colour together with the width.
- **UMG calls `NativeOnInitialized` only for a widget with a local player.** One created with just
  a world (tests, games without a player) never gets it; the report widgets initialise lazily.
- **Never conclude anything about widget generation from a non-5.3 engine.** UE 5.7 added
  `WidgetVariableNameToGuidMap`, which makes programmatic widget creation trip compiler
  ensures. UE 5.3 has no such map and is unaffected.

## Filesystem: physical layer for anything ffmpeg touches

All plugin filesystem work that ffmpeg (an external process) also reads or writes must go
through `IPlatformFile::GetPlatformPhysical()`, **not** the wrapped
`FPlatformFileManager::GetPlatformFile()`. The wrapped layer is a virtualisation shim in
cook-in-editor and staged runs: it reports a redirected path while ffmpeg only ever sees real
disk, so the two disagree and files "exist" that ffmpeg cannot open. Use the physical layer
**consistently** across create / write / enumerate / read / delete; the wrapped layer is for
engine content I/O only.

## Testing

This plugin has a headless **Unreal Automation Test** suite. Tests live in
`Source/BetaHubBugReporter/Private/Tests/` and are guarded by `#if WITH_DEV_AUTOMATION_TESTS`, so they
compile into Development builds — editor *and* game, which `RunUAT BuildPlugin` also compiles, so include
what you use — and are compiled out of Shipping.

Suites: `BetaHub.ReportScreen.*` (the form's model, and the generated widget driven by key and pad events
through `TakeWidget()->OnKeyDown`), `BetaHub.Extension.*` (custom fields, opening the form, the service a
game starts itself; with a real `UGameInstance` from `InitializeStandalone`), `BetaHub.Input.*`, `BetaHub.Submission.*`, `BetaHub.Attachments.*`,
`BetaHub.ProjectLimits.*` (the project's minimum description lengths, over a fake BetaHub), `BetaHub.Modules.*`
(the report modules: switching, collecting with a time limit, hardware samples, ping rounds, over fake readings
and fake pings), `BetaHub.Theme.*`,
`BetaHub.Styler.*`, `BetaHub.Thumbnails.*`, and `BetaHub.VideoEncoder.*`. Opt-in, all off by default:
`-BetaHubPIE` with a real RHI plays the shortcut, the form and the upload toast in a Play In Editor session
(`BetaHub.PlayInEditor.*`; the form asks BetaHub for the configured project's minimums whenever it opens, and
`-BetaHubE2E` adds a check that the demo project's replace the setting's); `-BetaHubGame`, in a game (`-game`)
with a real RHI, checks the upload toast stays out of a report's screenshot where the viewport draws straight
into the window, that the hardware module reads the real machine (frame times, CPU, video memory through
DXGI) and logs its summary, `betahub-performance-v1.json` and `device_info`, and that the network module pings `ping.betahub.io` over ICMP and gets a
country from its endpoint (`BetaHub.Game.*`);
`-BetaHubE2E` sends real reports to the BetaHub demo project and reads its minimums (`BetaHub.E2E.*`, one
report through the widget); `-BetaHubRenders` with a real RHI (no `-nullrhi`) writes the form's states to
`Saved/BH_ScreenRenders/` for comparing with the Unity widget's renders. Add `-BetaHubRenderShot=<jpg>` to
draw the form over that game frame, which also becomes the report's screenshot (images for docs).

`BetaHub.VideoEncoder.*`, in `BH_VideoEncoderTest.cpp`:
- `HappyPath` — drives `BH_VideoEncoder` with a synthetic `FBH_FrameSource` through the real bundled
  ffmpeg, then `MergeSegments`, and asserts a valid mp4 is produced. Exercises the whole segment
  lifecycle end to end **without a GPU/rendering session** — the frames are synthesized, so it does not
  touch the back-buffer capture path.
- `FailFastUnwritableDir` — makes the segments directory unwritable and asserts recording refuses
  cleanly and promptly (a guard against the recording-stop freeze regression).
- `UniqueMergedNames` — records + merges twice and asserts the two merged files are distinct, coexist on
  disk, and carry the `Gameplay_<date>_<time>_<guid>` structure. Guards the per-report unique filename
  that background upload relies on (a second report must not clobber a file the first is still uploading);
  a revert to a timestamp-only name fails the structure check.
- `MergeArgumentsNeverAsk` — the merge's ffmpeg arguments carry `-nostdin -y`: the game waits for the
  merge, so ffmpeg must never stop to ask on stdin.

### Running the tests (headless, Windows)

Build the editor target for a version, then run the automation commandlet:

```
<UE_ROOT>/Engine/Binaries/Win64/UnrealEditor-Cmd.exe <YourProject>.uproject \
  -ExecCmds="Automation RunTests BetaHub.VideoEncoder" \
  -TestExit="Automation Test Queue Empty" \
  -unattended -nullrhi -nosound -nopause -stdout -FullStdOutLogOutput
```

Success looks like `Test Completed. Result={Success}` per test, ending in `Automation Test Queue Empty`.
(The internal Windows build box and its exact paths/aliases are recorded in agent memory, not here.)

### Conventions & gotchas when adding tests here (learned the hard way)

- Tests must compile on **all** supported UE versions. Anything under
  `WITH_DEV_AUTOMATION_TESTS` builds in every editor build, so a version-specific API break in a test
  breaks the plugin build for source users. Verify across versions before committing.
- **`EAutomationTestFlags` mask moved in UE 5.4+**: `EAutomationTestFlags::ApplicationContextMask`
  became the standalone `EAutomationTestFlags_ApplicationContextMask`. Spell out the individual context
  enumerators instead (see `BH_AUTOMATION_TEST_FLAGS`) so it compiles on every version with no guard.
- **The automation framework fails any test that emits a `LogError`.** When a path legitimately logs an
  error (e.g. the fail-fast refusal), declare it with `AddExpectedError(...)`. Never lower the product's
  log level just to satisfy a test — fix the test, not the business logic.
- **Unity builds merge the plugin's files**: two files' anonymous-namespace helpers with one name, or a
  test's file-scope `using namespace`, collide in a clean build (5.3 showed it; an incremental build with the
  files in the git working set does not). Name file-local helpers after their file, and put test
  `using namespace` inside the test function. The engine's own names (`FStats`) collide too.
- **`windows.h` leaks macros that collide with engine identifiers** — `DeleteFile` → `DeleteFileW`
  (notably 5.3, colliding with `IPlatformFile::DeleteFile`) and `Yield` (breaking
  `FPlatformProcess::Yield`). Prefer `#include "Windows/WindowsHWrapper.h"` over raw `<windows.h>`;
  it runs `PostWindowsApi.h`, which undoes them. Where raw inclusion is unavoidable, `#undef` after.

## Testing video capture: editor builds record only the editor window

`UBH_GameRecorder::CaptureBackBuffer` opens with a `#if WITH_EDITOR` block that captures a window
only when its title contains `Unreal Editor`, and returns for anything else. So in an **editor
build**:

- **Play In Editor works** — PIE renders into the `… - Unreal Editor` window.
- **A standalone game launched from the editor records nothing.** Its title is
  `YourProject (64-bit, PCD3D_SM6)`, so every presented frame is discarded one line into the
  capture callback.
- `UnrealEditor.exe <proj> -game` records nothing either, for the same reason.

Packaged builds compile the filter out (`WITH_EDITOR` is 0), which is why customers record fine in
standalone. **Use PIE or a packaged build to exercise the capture path — never `-game`.**

Downstream this looks identical to a broken GPU readback: the encoder starts, logs
`Waiting for the first valid frame...`, and produces no video. Since `aedcb57` a Warning after ~5s
names the rejected window, so check `Saved/Logs/<Project>.log` before suspecting the readback.

A healthy run logs `StartRecording called with FPS: 30` → `video segments directory ready` →
`Preferred FFmpeg options: ...`, then writes `<id>_%06d.mp4` into `Saved/BH_VideoSegments/`.

**Read `Saved/Logs/<Project>.log`, not a `> file` stdout redirect** — the redirect is heavily
buffered and loses everything if the process is force-killed. A second concurrent instance writes
`<Project>_2.log`.

## Releases

`build.bat` on the Windows box packages all engine versions via `RunUAT BuildPlugin`. It is
**untracked on purpose** — it exists only on that machine, not in this repo.

```
build.bat <version>          compile the editor target (fast; needs a BetaHub_X_Y test project)
build.bat package all        normal release zips
build.bat fab all            Fab: strips ThirdParty (ffmpeg), Binaries, Build, Saved
build.bat package 5.7 dirty  package the WORKING TREE for testing (zip suffixed -dirty)
```

Supported UE versions: **5.3, 5.4, 5.5, 5.6, 5.7, 5.8**, listed in the `VERSIONS` variable
near the top of that script.

**`package` and `fab` build from a clean `git archive HEAD`, not from your working tree.** A
published zip therefore always corresponds to a commit, and the script prints the short SHA it
used. If the tree is dirty it warns and lists the files, then builds HEAD anyway — your
uncommitted changes are *not* in that build. Add `dirty` as the third argument to package the
working tree instead; those zips are suffixed `-dirty` so a test build cannot be mistaken for a
release.

Two consequences worth knowing. `.gitattributes` `export-ignore` is honoured, so `tools/` and
`widgets/` contribute no files. And untracked paths cannot enter the build — which matters
because `OUTPUT_DIR` is `dist/` *inside* the plugin folder, and `RunUAT BuildPlugin` copies the
whole plugin folder into its HostProject: packaging a working tree with a populated `dist/`
nests each version's output inside the next. That once produced 135 GB and filled the disk.
Plain `build.bat <version>` still compiles the working tree, which is what you want while
iterating.

## Verification available

Beyond the test suite, generated widgets can be checked against the originals three ways —
semantic `.T3D` diff, measured geometry, and a pixel diff of real Unreal renders. See
`tools/README.md`. Note that a render shows **design-time** state: `NativeConstruct` calls
`SetReportType(Bug)` and collapses several widgets, so the image shows a combination no
player ever sees.

```sh
python3 tools/tests/test_widget_tools.py
python3 tools/tests/test_preview.py   # preview vs real UE 5.3 renders; needs Chrome/Chromium
python3 tools/tests/test_markup.py    # markup compiler, round trip of both shipped widgets
```
