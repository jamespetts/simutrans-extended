---
status: draft
verified: ex-15 @ 3a6bf6293c, UI automation hooks with the cursor-free SIMUTRANS_UI_SHOT_MOVE, Replace window capture notes, focus-safe launching, crop-based coordinate measurement and click-arrival verification (2026-12-12); ex-15 @ b57a988cd6, depot-window capture recipe (2026-12-21); ex-15 @ fa01b666f3 (2026-12-21, scenario scripting GUI limitation); ex-15 @ 8c4b31b656 (2026-12-21, Modern (large size) theme finance-window width note)
---
# Visual feedback for GUI work

**Covers:** the UI-automation hooks in simmain.cc (compiled only under
`SIMUTRANS_UI_AUTOMATION`), the screenshot mechanism (display/simgraph16.cc, pathes.h),
and the build gates in Simutrans-Extended.vcxproj, Makefile, CMakeLists.txt +
cmake/SimutransCompileOptions.cmake.

This procedure is mandatory for every UI design change; the requirement is stated in
[GUI](../gui.md#mandatory-visual-verification). Read when an agent or developer needs
rendered-pixel feedback on a dialog, or wants to iterate GUI design autonomously:
design → build → screenshot → examine → refine → screenshot → present. For text-only geometry
verification (no pixels) see [gui-layout-dump](layout-dump.md).

## Why a compiled hook

Scenario scripting has no direct GUI control (→ [scripting-and-tests](../scripting-and-tests.md)):
a scenario can call game tools, and a tool can open a window as a side effect (for example
`player_x.create_line()` opens the line management window), but the script cannot send mouse or
keyboard events to a window [CODE ex-15 @ fa01b666f3]. The automation surface is therefore two
small hooks in the simmain.cc main loop, compiled ONLY when `SIMUTRANS_UI_AUTOMATION` is defined,
so shipped and CI binaries never carry it. The feature is for UI iteration only; do not grow it
into gameplay/test automation.

## Build gates

- MSVC: the `Profile|x64` configuration of Simutrans-Extended.vcxproj defines
  `SIMUTRANS_UI_AUTOMATION` (deliberately only that configuration; Debug/Release unaffected).
- GNU make: `make UI_AUTOMATION=1` adds `-DSIMUTRANS_UI_AUTOMATION` (Makefile, next to the
  PROFILE gate).
- CMake: `-DSIMUTRANS_UI_AUTOMATION=ON` (option in cmake/SimutransCompileOptions.cmake;
  `add_definitions` in CMakeLists.txt).

## Environment contract

All variables are read in the simmain.cc main loop (`while (!env_t::quit_simutrans)`):

- `SIMUTRANS_UI_SHOT_TOOL=<id>` — before the loop, opens the dialogue tool with
  `tool_t::dialog_tool[id]->init()` on the public player. Guarded: only ids below the
  dialog-tool count whose `get_id()` carries the `DIALOG_TOOL` mask are accepted; anything
  else is a no-op. Tool ids: simmenu.h (`DIALOG_PRICES` = 130). Dialogue tools only, so
  opening the window never alters game state.
- `SIMUTRANS_UI_SHOT` (any value) — once `welt->interactive()` returns in the main loop:
  dismiss transient `news_img` boxes and `news_window` message boxes left on top by loading,
  move the top window to `(0, pin_y)` so it clears the in-game toolbar (the strip of tool
  icons at the top of the screen) and any secondary tool strip that toolbar has opened (the
  strip that appears when a toolbar group is selected), render two frames (the pair
  `view->display(true)` and `intr_refresh_display(true)`, run twice), call `display_snapshot()`
  on the top window's rect (full screen if no window is open), then set
  `env_t::quit_simutrans = true` (clean exit; no savegame is written). `pin_y` is
  `max(0, min(120, display height - window height - status bar height))`: 120 for a window
  that fits below that line, and higher up the screen for a taller window, so the whole
  window stays above the status bar. The toolbar and those secondary strips draw above
  windows and consume clicks in their area, so a window left at a cascaded position can be
  obscured and clicks can reach the toolbar instead. Two frames are rendered because a
  window can resize itself during its first draw: the first frame paints the pre-resize size
  and the second paints the settled size.
- `SIMUTRANS_UI_SHOT_CLICKS="x,y;x,y;..."` — optional. Window-relative left-click points
  injected as paired EVENT_CLICK + EVENT_RELEASE events via `queue_event`, pumped through
  `eventmanager->check_events()` synchronously in the same pass, then captured. Use it to
  switch tabs/pages; one run can carry several clicks in order (e.g. top tab then sub-tab).
  Coordinates are window-relative from the window's top-left INCLUDING the title bar, so
  read them off the previous screenshot PNG (the crop is anchored at `win_get_pos(top)` and
  PNG pixels equal click coordinates). Re-derive them from each fresh PNG; estimates from
  older screenshots drift. Image viewers and vision models render a PNG scaled, so positions
  eyeballed from a rendered image can be off by tens of pixels; measure exact coordinates by
  cropping the PNG region at known offsets (e.g. with System.Drawing) and magnifying the crop.
  The top window is pinned (see `pin_y` above) before the clicks;
  after the clicks, `news_img` and `news_window` boxes raised by gameplay while the clicks
  were pumped are dismissed and the new top window is pinned again before the redraw.
  Injected events bypass `fill_event` in simevent.cc, so they are delivered exactly as queued
  and never combine into double-click or triple-click meta events.
  A component that acts on the press (`IS_LEFTCLICK`), such as `gui_image_list_t`, can miss
  the first injected click when another component holds the keyboard focus:
  `gui_container_t::infowin_event` routes every event to the focused component first, and
  that component can consume the press to clear its focus. This applies to a text input and
  equally to a selected list row: the first click on an outside button after a list-row
  selection can be consumed. Send a click on an inert area
  first, then the click under test, or send the click under test twice.
  To verify that a click reached its target rather than guessing from an unchanged
  screenshot, pair the run with a TEST-marked `printf` in the target's handler, or use an odd
  number of clicks on a toggling control so the end state differs.
- `SIMUTRANS_UI_SHOT_MOVE="x,y"` — optional. Window-relative point (same convention as
  `SIMUTRANS_UI_SHOT_CLICKS`, title bar included) where the mouse is placed without clicking,
  for capturing hover-driven UI such as the Replace window's preview-strip specifications.
  The harness writes the point straight into `sys_event.mx` and `sys_event.my`, which
  `get_mouse_pos()` reads, and leaves the real cursor alone: captures run while the player
  uses the computer, and moving the cursor would interrupt the player's own mouse use. No OS event
  poll runs between this write and the capture render, so the position survives to the
  snapshot; a queued MOVE event alone would be overwritten by the next poll. Consumed once
  per run. Prefer it over clicks wherever a click would change the state under test, for
  example on the Replacement consist strip, where a click removes the vehicle.

Clicks are processed synchronously before the snapshot in the same loop pass. Deferring the
shot by one extra `interactive()` pass via `continue` does not work — `interactive()` returns
immediately once `quit_month` is reached (and sets `env_t::quit_simutrans`, exiting the main
loop), and a single NORMAL-mode step never pumps GUI events.

The snapshot rect is computed after both render passes, not before: a frame may resize itself
during its first draw (e.g. `prices_frame_t` fits to its content), and a rect read earlier would
capture the pre-fit size. The pin is applied before those passes, so the back
buffer and the snapshot rect agree.

## Run recipe (verified on Windows, Profile|x64)

- cwd = repo root. ALWAYS pass `-until <year>.<month>`: it exists only in DEBUG/PROFILE
  builds (simmain.cc), and is what makes `karte_t::interactive(quit_month)` return
  autonomously once the game month reaches the target. Without it the main loop never
  returns and no shot is taken. Use a target at or below the save's date (e.g. `1900.1`
  for a 2010 save) so it returns immediately with no fast-forward.
- Copy the fixture into `simutrans\save\` first: `-load` resolves relative to the save
  directory, not cwd. A save with long economic history suits economy/inflation UI; e.g.
  `ai\temp\perf\save\bb6-apr-2010.sve` (loads with recoverable vehicle-desc errors).
- `-objects` path is relative to the data dir: use `pak128.Britain-Ex/`, NOT
  `simutrans\pak128.Britain-Ex\` (the latter double-resolves and silently fails to load
  the pakset).
- Pass `-screensize 1280x720` or larger. `display_snapshot()` clips the capture to the
  display, so a dialog wider than the display is silently cropped on the right. In the
  Modern (large size) theme the finance window needs 780 pixels on the cash basis and 875 on
  the accrual basis.
- With `-singleuser` the user dir is the data dir, so screenshots land in
  `simutrans\screenshot\simscrNN.png` (NN = lowest unused index in the current process)
  and settings write to `simutrans\settings-extended.xml`. Delete `simscr*.png` before each
  run for deterministic numbering, and ensure the `screenshot\` directory exists beforehand
  (otherwise the write fails silently).
- The capture never needs the game window visible or focused, and must not steal the
  player's keyboard focus while the player is using the computer. `display_snapshot()`
  copies pixels from the in-memory back buffer (`textur` in display/simgraph16.cc), so an
  occluded or background window captures correctly, and the injected clicks are game-internal
  queued events that never touch OS input. The interference risk is the game window
  activating itself, at startup and again later, for example when loading finishes; while
  it holds focus, the player's keystrokes reach the game (observed as a stray Keyboard Help
  window). Guard against it in the launching script for the whole run, not once: record
  `GetForegroundWindow()` before `Start-Process`; then poll until the process exits, and
  whenever it has a `MainWindowHandle`, call
  `SetWindowPos(hwnd, HWND_BOTTOM, 0,0,0,0, SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE)`
  to sink the game window without activating it, and call `SetForegroundWindow(previous)`
  whenever `GetForegroundWindow()` returns the game window, to restore the window the
  player was using. A short sleep (about 100 ms) between polls keeps the guard cheap.
- Example (PowerShell, repo root; all env vars in the SAME call as the launch — they do
  not persist between separate shell/tool calls):

```powershell
Copy-Item ai\temp\perf\save\bb6-apr-2010.sve simutrans\save\ -Force
Remove-Item simutrans\screenshot\simscr*.png -ErrorAction SilentlyContinue
$env:SIMUTRANS_UI_SHOT = "1"
$env:SIMUTRANS_UI_SHOT_TOOL = "130"          # DIALOG_PRICES
$env:SIMUTRANS_UI_SHOT_CLICKS = "60,25;255,40"  # optional: Graphs tab, then Fuel prices sub-tab
$p = Start-Process .\simutrans\Simutrans-Extended-Profile.exe -ArgumentList "-singleuser","-objects","pak128.Britain-Ex/","-load","bb6-apr-2010.sve","-until","1900.1","-lang","en","-debug","1","-fps","100","-nosound","-nomidi","-screensize","1280x720" -PassThru -RedirectStandardOutput ai\temp\shot-out.log -RedirectStandardError ai\temp\shot-err.log
$p.WaitForExit(180000); if (-not $ok) { $p.Kill() }
```

  Success criterion = PNG exists + `UI-AUTO:` lines in stdout (`queued clicks` /
  `clicks processed` / `capturing …` / `display_snapshot returned 1`). Afterwards clear the
  variables (`Remove-Item Env:\SIMUTRANS_UI_SHOT*`) so unrelated runs do not shoot.
- Run ONE game process at a time (concurrent launches exhaust memory). Check
  `Get-Process -Name Simutrans*` before and after.
- Do not trust `$p.ExitCode` from `Start-Process` (observed blank even on success). For a
  numeric exit code use `cmd /c "set ... && exe args & echo EXIT %ERRORLEVEL%"` instead.
- Telemetry `printf`s (`UI-AUTO: …`, `fflush`ed) live inside the ifdef; harmless, keep them
  while iterating.
- Build: `MSBuild.exe Simutrans-Extended.vcxproj /p:Configuration=Profile /p:Platform=x64 /m /v:q /nologo`,
  then grep the log for `: error`. Do NOT pipe MSBuild output into `Select-Object -First`
  (orphaned cl.exe processes observed).

## Loop procedure

1. Edit GUI code; rebuild the gated configuration (incremental builds suffice).
2. Delete `simutrans\screenshot\simscr*.png`; run the recipe (plus
   `SIMUTRANS_UI_SHOT_CLICKS` for the view under test).
3. Examine the PNG with the Read tool (it renders images).
4. List defects (alignment, clipping, overlap, padding, text overflow) → fix code → repeat
   from 1. Present final views to the user.

Verified click coordinates for the Prices-and-rates window (Old Railway theme,
`-theme oldrailway.tab`, fixture `bb6-apr-2010.sve`, `-screensize 1560x1040`): the Graphs
top-level tab is at `(87,66)`; the sub-tabs are Interest and tax rates `(180,88)`, Fuel prices
`(287,88)` and Staff wages `(370,88)`; for example `"370,88"` opens the Staff wages table.
The window fits itself to the active sub-tab, but the top tabs and sub-tabs sit above the
fitted page, so their coordinates stay the same from one sub-tab to the next. Window
geometry is theme- and content-dependent; re-derive it from a fresh PNG for other dialogs
or themes.

Verified click coordinates for the Line Management window (Pak128.Britain-Ex theme,
`SIMUTRANS_UI_SHOT_TOOL=3` = `DIALOG_LINEOVERVIEW`, fixture `bb6-apr-2010.sve`): Train tab
`(82,37)` in the icon strip above the line list (the strip filters lines by transport type;
which icons appear depends on the ways and vehicles the pakset defines); line-list rows at
`(150,60)` for the first row and +20 y per further row; the Consists tab is active when the
window opens (static `selected_convoy_tab` in gui/schedule_list.cc starts at 0 in each
process); the display-mode button at `(697,155)` cycles the `gui_convoy_formation_t` modes
appearance, capacities, formation, one step per click. Row heights follow the convoy preview
content, so re-derive y coordinates after layout changes.

## Constraints

- Only the TOP window is captured; runs show a real window on the desktop during fast forward
  (GDI; overlap is harmless — the shot reads the back buffer, not the desktop).
- The captured rect is clipped to screen size; a dialog taller or wider than the display is
  cut off at the bottom or right — check `min_windowsize` against `-screensize`.
- `-generate_map` opens a modal banner that blocks the loop; always use `-load`.
- `SIMUTRANS_UI_SHOT_CLICKS` is consumed once per run; multi-view inspection means multiple
  runs (several clicks per run are fine).
- Loading the fixture can occasionally pop the message centre on top of the dialog under
  test (fixture server/admin message spam). `news_img` boxes and `news_window` message boxes
  are auto-dismissed while more than one window is open (`news_loc` location messages derive
  from `news_window` and are covered); the message centre itself (`message_frame_t`) is a
  different class and stays. If a capture shows the wrong window, just re-run.
- `ai\temp\perf\save\Rollmaterial 2018.sve` crashes during load on current ex-15 Profile;
  unresolved — use `bb6-apr-2010.sve` for price-history UI until that is investigated.
- The dialog-tool hook passes the public player to `init()`. In `bb6-apr-2010.sve` the
  public player owns no lines, so Line Management opens with an empty line list. The Line
  Management coordinates above were verified with a local change passing the player owning
  the most lines to `init()` (a TESTING change under [AGENTS rule 10](../../AGENTS.md);
  revert it afterwards). Reproducing the populated views requires that local change or a
  fixture whose public player owns lines.
- Tool 15 (`DIALOG_LIST_CONVOI`, Vehicle List) opens with an empty convoy-row area when
  `-until` returns immediately; use the Line Management Consists tab for convoy-row captures.
- A capture can occasionally show the loading screen although every `UI-AUTO:` line reports
  success; re-run.
- The forced redraw renders two frames, so a size-changing component shows its settled size:
  the first frame paints the pre-resize size and the second paints the size after the frame has
  fitted itself to its content.
- The depot window (`depot_frame_t`) has no dialogue tool. To capture the depot
  specification, add a temporary `simmain.cc` hook under `SIMUTRANS_UI_AUTOMATION` that walks
  `depot_t::get_depot_list()` and calls `create_win(new depot_frame_t(dep), w_info,
  (ptrdiff_t)dep)` for the depot index named by an environment variable; print each index and
  its owner, way type and consist count while choosing one; mark the hook TEST per
  [AGENTS rule 10](../../AGENTS.md) and remove it after the captures. The fixture
  `bb6-apr-2010.sve` holds a railway depot with 19 consists and a fixture-specific list of
  locomotives and brake carriages; in one run of that fixture it was depot index 44 in
  `depot_t::get_depot_list()` order. `SIMUTRANS_UI_SHOT_MOVE` with a point
  over a vehicle picture in the list shows that vehicle's specification. The capture loop
  forces the top window to its minimum size, so a depot capture shows the specification as
  it appears in the shortest allowed depot window.
- The Replace window (`fleet_replace_frame_t`) needs a player-owned consist, and no shipped
  automation variable opens it: it has no dialogue tool. In `bb-10-sep-2023.sve` the largest
  track consist is a 23-vehicle GWR consist owned by company nr 10, and the active player
  after loading (nr 12) owns no track consist, so a hook must scan `welt->convoys()` for the
  largest consist of the wanted waytype among the non-public companies and use its owner;
  picking the active player or a fixed player index finds nothing. Capturing the Replace
  window therefore requires a temporary simmain.cc hook under `SIMUTRANS_UI_AUTOMATION`
  that calls `create_win(new fleet_replace_frame_t(owner, tab, settings), ...)` on the
  chosen consist; mark it TEST per [AGENTS rule 10](../../AGENTS.md) and remove it after the
  captures. The window sizes itself per tab (`fleet_replace_frame_t::fitted_tab_height()`):
  both pages open at their content height, clamped to the usable screen, widened to the
  specification's three columns (1092 pixels in the pak128.Britain-Ex theme). The
  composition page's specification viewport is sized to the current specification content
  plus `D_MARGIN_BOTTOM`, and the vehicle list takes the remaining height up to its content
  height (`gui_convoy_assembler_t::fit_spec_viewport()`). On a tall screen the whole
  specification is visible without a scrollbar; on a short screen the specification
  viewport and the vehicle list scroll inside themselves while the decision controls stay
  visible. A click sequence
  that first switches the window's tab and then clicks a control on the newly shown page
  does not reach that control in one run, while the same control click succeeds when the
  window opens on that page directly; capture each page in its own run and re-derive the
  click coordinates from a capture of the page as it appears at open. In that fixture
  several listed vehicles cost more than the company can afford; the purchase list marks
  those with a dark-orange bar and refuses the click, so choose a vehicle with a green or
  yellow bar when verifying an add.

## Open questions

- Is a headless GDI backend possible (render without a visible desktop window)?
- Would multi-window views (two dialogs open at once) ever be needed by the loop?
