# dwm - i3 light look and controls

dwm 6.8 with the look and key bindings of my default i3 session (mostly for backup).

## Features

- **Frames and title bars** - 18px title bar with a real 16px
  `_NET_WM_ICON`, or the icon theme's icon for the window class (PNG, or SVG
  rendered with the bundled nanosvg; no empty slot when there is none),
  i3-style border and colors. Drag the title to move, Win+Space toggles
  floating, Button3 resizes (on borders). Windows with client-side
  decorations (`_MOTIF_WM_HINTS`) get no title bar; ARGB windows get a 32-bit
  frame, so transparency survives. `showtitlebar = 0` in `config.h` hides
  the title bar of every window (move with `Mod`+drag); a stacked/tabbed
  container then shows its strip only while it holds the focused window, as
  one line with that window's icon and title; with `notabstrip = 1` as well,
  not even that strip is shown, so no window has any title line.
- **Built-in compositor and animations** - dwm composites the screen itself
  (XComposite, XDamage, XRender; no picom needed): a window fades in when it
  opens and out when it closes, in `fadeduration` seconds (0.25, `config.h`),
  including when the application closes itself. The same goes for windows
  of a tag or task being left or shown, minimized or restored, a tab
  selected in a stacked/tabbed container, the overview and colour picker
  popups, the tab strips and the focus outline (which fades out where it
  was and in where it goes). Windows that a layout change moves or resizes
  slide there in `slideduration` seconds (0.2; 0 makes them jump); moving
  or resizing with the mouse follows the pointer at once. A window that
  covers the whole screen (a fullscreen game or video) bypasses the
  compositor while nothing is drawn over it or animating, so it reaches the
  screen without the extra copy or frame of latency (`unredirfullscreen`).
  ARGB windows are blended
  over what is below them. `compositor = 0` in `config.h` (or commenting
  `COMPOSITOR` in `config.mk`) leaves compositing to an external one; dwm
  also steps aside when another compositor already owns `_NET_WM_CM_S0`.
  The desktop colour is `compbg` unless a wallpaper sets `_XROOTPMAP_ID`.
  With `vsync = 1` each frame goes out through the Present extension at the
  next vblank, so nothing tears; on several monitors the server paces it
  to one of them.
- **i3 container tree** - every workspace (task x tag) is an i3 tree of
  containers. A new window opens after the focused one, in its container;
  `Mod+h`/`Mod+v` (`split h`/`split v`) give the focused window a container
  of its own (or turn its container when it is alone in it), `Mod+e` toggles
  the container between splith and splitv, `Mod+s`/`Mod+w` make it stacked or
  tabbed. Containers nest freely: a tabbed container can hold a splitv one
  and so on. Stacked and tabbed containers have a clickable title strip (one
  row or one tab per child, `V[st firefox]` for a nested container) and only
  show the selected child; their windows have no title bar of their own.
  `Mod+arrows` focus and `Mod+Shift+arrows` move through the tree like i3
  (move into the neighbouring container, out of the current one, or turn the
  workspace when there is nothing that way); focus wraps at the edges. The
  tree is kept across restarts. `Mod+a` (i3's `focus parent`) gives the
  focus to the container of the focused window, outlined as a whole, and
  again to its container; `Mod+q`, `Mod+Shift+arrows`, `Mod+Shift+1..0`,
  moving to a task and the layout keys then act on all of it (closed,
  moved, or sent to another workspace as it is). `Mod+Shift+a`
  (`focus child`) goes back down.
- **Mouse resizing of tiled windows** - `Mod+Button3` on a tiled window
  drags the borders nearest to the pointer: the border with the neighbour in
  the nearest container split that way follows the pointer, the two sides
  share the room and the rest keep theirs (i3). `Button1` on the desktop
  between two tiled windows drags that gap; the pointer shows a double arrow
  over it.
- **Floating containers** - `Mod+space` with a container focused (`Mod+a`)
  floats the whole container, as i3 does: it leaves the tree with its
  layout and windows and is laid out in a rectangle of its own above the
  tiled windows (its size, at most `floatmaxw` x `floatmaxh`, centred). The
  tree keys act inside it (split, layout, focus, focus parent, resize mode),
  while dragging, moving or resizing any of its windows (mouse, move mode,
  `Mod+Shift+arrows`) moves or resizes all of it; a window opened while one
  of its windows has the focus joins it. `Mod+space` on the container tiles
  it again after the focused tiled window; on one of its windows it tiles
  that window alone. Kept across restarts; `get_tree` lists them as
  `floating_nodes`.
- **Bar and taskbar** - 10 tags with the orange active frame, occupied dot,
  clock, 16px tray; taskbar items show real icons, titles, and an orange frame
  on the focused window.
- **Status blocks** - `statusblocks` in `config.h` puts blocks left of the
  clock: built in (`blockbattery`: the batteries' charge, `+` while
  charging, nothing without one; `blockkeyboard`: the XKB layout in use,
  `US`, `BR`, refreshed as soon as it changes, by a layout switch or
  `setxkbmap`) or the first line a command prints (e.g.
  `dwm-volume`, the volume through `wpctl`, or `pactl`), each refreshed
  every `interval` seconds; commands run in the background, so a slow one
  never holds the bar up. A click runs the block's click command with
  `$BUTTON` set (1 left, 2 middle, 3 right, 4 and 5 the wheel) and refreshes
  it; `dwm-msg block refresh NAME` refreshes one at once (for volume keys).
  Empty blocks are not drawn.
- **Window menu** - `Button3` on a taskbar entry, a title bar or a tab, or
  `Alt+Space` for the focused window: Minimize, Floating, Sticky and
  Fullscreen (checked when on), a row of tags and a row of tasks to send the
  window to, and Close. Arrows and `Return`, or a click; `Escape` or a click
  elsewhere closes it.
- **Sticky windows** - `Mod+p` (or a client's `_NET_WM_STATE_STICKY`)
  floats the window on every tag and task of its monitor; after a tag switch
  it only gets the focus when nothing else can. `Mod+p` again leaves it on
  the workspace shown. Kept across restarts.
- **Swallowing** - a window started from a terminal (`swallowterms` in
  `config.h`; its `_NET_WM_PID` descends from the terminal's) takes the
  terminal's place, which is hidden until the window closes and then comes
  back there with the focus, also across restarts. `noswallow` lists classes
  that never swallow; floating windows don't unless `swallowfloating`.
- **Edge snapping** - a floating window dropped with the pointer on a
  screen edge fills that half of the work area, a quarter near a corner, all
  of it on the top edge (an outline shows where while dragging); dragged
  away it gets its size back, under the pointer (`edgesnap`).
- **Docks** - windows of type `_NET_WM_WINDOW_TYPE_DOCK` (polybar, plank)
  are not framed or tiled; their `_NET_WM_STRUT_PARTIAL` (or `_NET_WM_STRUT`)
  is kept out of the work area of the monitors it reaches, and the bar moves
  inside what is left.
- **Minimize** - the taskbar works like Windows': a click on the focused
  window's entry minimizes it (its entry is dimmed, the layout goes on
  without it), a click on a minimized entry restores it exactly as it was
  (same place in the order, floating geometry, tab, fullscreen) with the
  focus, a click on any other entry focuses it. Minimized windows are
  `Iconic` with `_NET_WM_STATE_HIDDEN`; a client's own minimize button
  (`WM_CHANGE_STATE`) and `_NET_ACTIVE_WINDOW` work too, and the state
  survives restarts.
- **Drag from the taskbar** - drag an entry onto a tag to send the window to
  that workspace of its task, or onto a task to send it to that task (same
  tag); the cell under the pointer is framed while dragging. On another
  monitor's bar the window moves to that monitor too. A drop anywhere else
  does nothing.
- **Tasks** - groups of workspaces shown left of the tags. Each task has its
  own tags 1–10 with their own windows, layouts and factors, and remembers
  the viewed tags and the focused window of every monitor; the active task is
  global. `Mod+n` creates a task (up to 12; its label is typed in the bar),
  `Mod+Shift+n` (or `Button3` on the task) renames, `Mod+Shift+Delete`
  removes the active one and hands its windows to the neighbour. The labels
  are kept in `~/.dwm/tasks` (one per line); `deftasks` in `config.h` is only
  the initial list. `Shift+Button3` on a task opens a colour picker for the
  border of that task's windows (the focus outline, and the focused border
  when `borderpx` > 0) on all of its tags, also used for the bar's frames
  around the active task, the viewed tag and the focused taskbar entry: a swatch of `taskpalette` in
  `config.h`, any `#rrggbb` typed in it (`Return` applies, `Delete` goes back
  to the default orange, `Escape` or a click elsewhere closes it), or
  `dwm-msg taskcolor '#rrggbb' [task]`. The colour is kept next to the label
  in `~/.dwm/tasks` (`label<TAB>#rrggbb`). A task with an urgent window has its label marked;
  `Mod+u` goes to the urgent window, whatever its task and tag (i3's
  `[urgent=latest] focus`).
- **Overview** - `Mod+o` shows every task in a panel, one row per task and
  one cell per tag with the icons of its windows (the current workspace
  framed, urgent cells marked), and under the rows the icon and title of
  each window of the selected cell. With the compositor each cell also has a
  live thumbnail of its workspace: the desktop and its windows at their
  place, those of tags not on screen as they last looked (`ovthumbs` in
  `config.h`). The arrows move, `Return` or a
  click goes there, `1..0` go to that tag of the selected task, `Escape` or
  `Mod+o` closes it. Typing searches every window (title, class, instance,
  task; fuzzy, best first): the cells keep the matches, the last line lists
  them, the arrows pick one and `Return` goes there; `Escape` clears the
  search.
- **Launcher** - `Mod+d` opens launcher-rs, built in (`launcher.c`, no
  external process): a strip over the top edge with a prompt, the query and
  a row of the `.desktop` applications of the XDG data directories, with
  their icons (icon theme with `index.theme`, inheritance, the best size,
  SVGs rendered at that size). `Name`, `GenericName`, `Keywords` and
  `Categories` are searched by `fuzzy` (default), `prefix` or `substring`
  matching, sorted by score; `NoDisplay`, `Hidden`, `TryExec`,
  `OnlyShowIn`/`NotShowIn` and localized names are honoured, and `Exec`
  field codes, `Terminal=true` and `Path=` when launching. `Tab` switches to
  the executables of `$PATH`; one of those, and a line typed when nothing
  matches (run with the shell), opens a terminal first unless a `.desktop`
  entry for the program says it is not a terminal application
  (`behavior.terminal_commands` and `behavior.gui_commands` force either
  way). Keys: `Return` runs, `Escape` (or `Mod+d`)
  closes, arrows/`Ctrl+N`/`Ctrl+P`/`PgUp`/`PgDn` move, `Home`/`End`,
  `Ctrl+A E B F H D W U K`, `Alt+B F`, `Ctrl+arrows`, click and wheel.
  Matched characters and the selection's outline take the active task's
  colour (`Shift+Button3` on a task; `col_accent` when it has none) unless
  the configuration sets `highlight_fg` or `selection_border`.
  `launcherdefaults` in `config.h` holds the defaults; the launcher-rs TOML
  file (`$LAUNCHER_CONFIG`, `~/.config/launcher-rs/config.toml`) and the
  flags of `dwm-msg launcher` (all of launcher-rs's: `--theme`, `-b`,
  `--width 60% --align center`, `-m primary`, `--match`, `-nb`..., see
  `dwm-msg launcher --help`) override it; 14 themes
  (`dwm-msg launcher --themes`). dmenu mode:
  `ls | dwm-msg launcher --dmenu -p 'Pick: '` prints the chosen line
  (`--exec` runs it with the shell), exit status 1 when cancelled.
- **Window switcher** - `Alt+Tab` lists every window, most recently focused
  first, whatever task or tag it is on, as a row of thumbnails with icon
  and title. `Tab` (`Shift+Tab` back, or the arrows) moves, releasing `Alt`
  or `Return` goes to the selected window (its task and tag, restored if
  minimized), `Escape` cancels. A quick `Alt+Tab` goes straight to the
  previous window. Typing with `Alt` still held keeps the windows that
  match, best first.
- **Saved layouts** - `dwm-msg layout save NAME` keeps the tree of the
  workspace on screen in `~/.dwm/layouts/NAME`, with each window's class,
  instance and command line; `dwm-msg layout load NAME` puts it back (into
  an empty workspace, or as one more container) with a placeholder per
  window and starts the commands: each window takes its place as it opens
  (i3's `append_layout`). Placeholders not taken in `swallowtimeout`
  seconds go. `layout delete NAME` and `get_layouts` manage them.
- **Rules at run time** - `dwm-msg rule add class=Firefox tag=2`,
  `rule add 'title="two words"' floating=yes`, `rule add class=Slack
  task=work`: rules for new windows applied after those of `config.h`
  (class, instance and title match as substrings; `tag`, `floating`,
  `task`, `monitor`), kept in `~/.dwm/rules`. `get_rules` lists them,
  `rule del N` / `rule del all` removes them.
- **IPC** - a Unix socket (`$XDG_RUNTIME_DIR/dwm-<display>.sock`, or a
  private `/tmp/dwm-<uid>/dwm-<display>.sock` when that is not usable; also
  in `$DWM_SOCKET` and the root property `_DWM_IPC_SOCKET`) takes one
  command per line and answers with one line of JSON: queries (`get_tree`,
  `get_tasks`, `get_tags`, `get_windows`, `get_focused`), commands
  (`focus left`, `move up`, `split v`, `layout tabbed`, `view 3`,
  `task work`, `newtask name`, `exec cmd` (set `ipcexec = 0` in
  `config.h` to disable it), `resize grow width`, ...) and
  `subscribe focus tag task window tree mode` for a stream of events.
  Layouts and rules: `layout save|load|delete NAME`, `get_layouts`,
  `rule add ...`, `rule del N`, `get_rules`. Also `focus parent|child`,
  `sticky`, `menu`, `get_blocks` and `block refresh NAME|all`.
  `dwm-msg` is the client (`dwm-msg get_tree`, `dwm-msg subscribe focus`);
  see `dwm-msg(1)`.
- **Gaps and sizes** - uniform 10px inner and outer gaps. Each container
  child has its own share of its split, changed in resize mode like i3's
  `resize grow width/height`. Each workspace has its own tree, so changing
  one does not change the others (when several tags are viewed together,
  the first one's tree lays them out). `defaultlayout` in `config.h` is the
  layout of empty workspaces (i3's `default_orientation`).
- **Floating windows** - any window that does not tile (floating rules,
  dialog/utility/splash/toolbar/notification types, transients, fixed-size
  prompts, the floating layout) always opens
  centered on its monitor, whatever position the client asked for. Clients
  adopted on a WM restart keep their position.
- **Prompts** - fixed-size GCR/keyring dialogs are floated and centered at
  their hinted size so their buttons are not clipped.
- **Focus outline** - a 2px orange outline around the focused frame, drawn by
  dwm on a shaped, input-transparent overlay; in tabbed mode it follows the
  focused tab with the i3 notch. Nothing external to install. The thickness is
  `outlinepx` in `config.h`; the color is `col_accent`.
- **Focus** - click to focus, no focus-follows-mouse. Switching tags, tabs
  or closing a window hands the keyboard to the newly focused client.
  `_NET_ACTIVE_WINDOW` follows i3's `focus_on_window_activation smart`: a
  window on a visible tag is focused, any other one is marked urgent (as is
  one that sets `_NET_WM_STATE_DEMANDS_ATTENTION`).
- **EWMH** - every tag of every task is an EWMH desktop (`task * 10 + tag`,
  named `task:tag`; `_NET_NUMBER_OF_DESKTOPS`,
  `_NET_DESKTOP_NAMES`, `_NET_CURRENT_DESKTOP`, `_NET_WM_DESKTOP`, all also
  settable by pagers), plus `_NET_CLOSE_WINDOW`, `_NET_WM_MOVERESIZE` (CSD
  apps dragging their own title bar), `_NET_FRAME_EXTENTS` and
  `_NET_WM_SYNC_REQUEST`: a window that takes it gets a request before each
  new size, and a mouse resize sends it no new size before it has drawn the
  last one (100 ms at most), so it keeps up with the pointer instead of
  lagging behind a queue of sizes.
- **Restart** - `Mod+Shift+r` (or `dwm-restart`, i.e. SIGHUP) re-execs dwm in
  place and keeps every window's tags, monitor, floating state and size, the
  window order, the tasks, each tag's layout and factors, the viewed tags and
the focus.
  The state is kept in window properties all the time (the trees in
  `_DWM_TREE` on the root window), so even a crashed dwm is restored.
  Restarting from a dwm before the tree keeps each tag's layout as the
  layout of its workspace. SIGTERM quits cleanly.
- **Session** - `integration/` has autostart, the clock, in-place restart, the
  exit confirmation, and the xsession selector.

Known gaps: compressed `.svgz` icons and SVG features nanosvg does not
render (text, filters) are not shown.

## Build and install

```sh
make
```

Dependencies: `libx11-dev`, `libxext-dev`, `libxft-dev`,
`libxinerama-dev`, `libfontconfig1-dev`, `libpng-dev` (icon theme lookup,
with the bundled `nanosvg/` for SVG icons; comment `ICONTHEME*` in
`config.mk` to build without it), `libxpresent-dev` (move/resize by mouse
paced to the monitor's vblank; comment `PRESENT*` in `config.mk` to build
without it).

```sh
make install
```

`make install` is the per-user install used by this setup. It installs `dwm`,
`dwm-msg` and their man pages under `~/.local` (`PREFIX` defaults to `~/.local`), then
refreshes the session files in `~/.dwm`, the helper symlinks and the xsession
entry via `integration/install.sh`. The binary is replaced atomically, so the
current dwm and X session are not interrupted; the new binary is used on the
next in-place restart (`Mod+Shift+r`) or login. On restart, `dwm-restart` also
stops any external `i3-focus-outline` helper left over from an older install,
since the outline is now part of dwm.

| Target | Purpose |
|---|---|
| `make install` | per-user binary, man page and session files |
| `make install-wm` | per-user binaries and man pages only |
| `make install-session` | per-user session files only |
| `make install-local` | alias for `make install-wm` |
| `make uninstall` | remove the installed binaries and man pages |

For a system-wide binary:

```sh
sudo make install PREFIX=/usr/local
```

That skips the per-user session files; run `./integration/install.sh` as
yourself if they still need installing. To stage a package:

```sh
make install-wm DESTDIR=/tmp/pkg PREFIX=/usr
```

`BINDIR` and `MANPREFIX` can be overridden separately; `DESTDIR` is prepended
to both.

With a display manager, choose the `dwm` session. Without one, `startx` uses
the installed `~/.xsession`:

```sh
startx                 # dwm
SESSION=i3 startx      # the old i3 session
```

Do not add `~/.xinitrc`: it bypasses `/etc/X11/Xsession` (dbus, `xrdb`,
ssh-agent). `Mod+Shift+r` makes dwm re-exec itself, so clients and helpers
stay alive and the newly installed binary takes over. The session wrapper
only starts dwm again if it exits or crashes (with a growing delay when it
keeps crashing) and logs its errors to `~/.dwm/dwm.log`. `dwm-restart` and
`dwm-exit` signal the dwm of the current display only (`dwm-wmpid`).

## Key bindings

`MODKEY = Mod4` (Super).

| Binding | Action |
|---|---|
| `Mod+Return` | start `st` |
| `Mod+f` / `Mod+d` | filebrowser (in `st`) / launcher (built in; `Mod+d` again closes it) |
| `Mod+Shift+s` | flameshot |
| `Mod+q` | close the focused window |
| `Mod+arrows` | focus left/down/up/right through the tree (tabs are left/right, stacked rows up/down) |
| `Mod+Shift+arrows` | move the window (tiled: through the tree; floating: 10px) |
| `Mod+h` / `Mod+v` | split h / split v |
| `Mod+s` / `Mod+w` / `Mod+e` | container stacked / tabbed / toggle split |
| `Mod+u` | focus the urgent window (any task or tag) |
| `Mod+a` / `Mod+Shift+a` | focus parent / focus child |
| `Mod+p` | sticky on / off |
| `Alt+Space` | window menu of the focused window |
| `Mod+o` | task overview |
| `Mod+space` / `Mod+Shift+space` | toggle floating (the whole container after `Mod+a`) / focus the other |
| `Mod+Shift+f` | fullscreen |
| `Mod+1..0` / `Mod+Shift+1..0` | view / move to tags 1–10 |
| `Mod+Tab` | previous tag |
| `Mod+Ctrl+1..0` / `Mod+Alt+Shift+1..0` | switch to / move the window to task 1–10 (the active task again: back and forth) |
| `Mod+F1..F12` | move the window to task 1–12 |
| `Mod+Page_Up` / `Mod+Page_Down` / ``Mod+` `` | previous / next / last task |
| `Mod+n` / `Mod+Shift+n` / `Mod+Shift+Delete` | new / rename / remove task (label typed in the bar: `Return` keeps, `Escape` cancels) |
| `Mod+r` / `Mod+m` | resize / move mode |
| `Mod+Shift+c` / `Mod+Shift+r` | restart dwm in place (state kept) |
| `Mod+Shift+e` | exit with confirmation |
| `Mod+b` / `Mod+j` / `Mod+k` | bar / focus stack |
| click a tab or stacked row | focus that window (or that container's focused one) |
| title `Button1` | focus; drag a floating window |
| `Mod`+title `Button1` | drag a tiled window onto another to swap them, or move a floating one |
| title `Button2` | toggle floating |
| title `Button3`, taskbar entry `Button3`, tab `Button3` | window menu |
| border `Button3` / `Mod`+border `Button1/3` | resize / move or resize |
| `Mod+Button3` on a window | resize (a tiled one: the borders with its neighbours) |
| `Button1` on the gap between tiled windows | drag the gap |
| `Mod+Button1` (or title) drag of a floating window to a screen edge | half, quarter or whole work area |

In resize mode use the arrows or `j/k/l/;` (shrink/grow width and height, as
in i3: a tiled window's branch gets 2 percentage points more or less of the
nearest container split that way); in move mode use the arrows (tiled
windows move through the tree; Shift = 50px for floating). `Return`, `Escape`, `Mod+r` or `Mod+m` leaves.
The mode keys are grabbed, so the focused client does not swallow them.

Bar clicks: tasks switch (`Button3` renames, `Shift+Button3` picks the
border colour of its windows, `Mod`+click moves the window there), tags switch, taskbar entries focus the window (the focused one is
minimized, a minimized one restored) and can be dragged onto a tag or a task to move the window there, the clock area opens the polybar calendar popup.

## Tests

The Docker harness runs dwm in Xvfb; it never touches the live session.
GitHub Actions (`.github/workflows/tests.yml`) builds the image, checks that
`make` (`-Wall -Wextra`) has no warnings and runs every `test/*.sh` below in
its own job on each push and pull request, once as built and once with
AddressSanitizer and UndefinedBehaviorSanitizer (a report in the dwm log
fails the job); the reports and screenshots of a failing test are kept as
the `out-<test>` artifact. For a sanitized build at home:
`make SANFLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g"`
(set `SANFLAGS` in the environment and the test scripts' own rebuilds use
it too).

`make fuzz` builds libFuzzer harnesses (clang, `fuzz/fuzz.c`) for the
parsers of what other programs and files give dwm: `.desktop` files and
their `Exec` lines, the launcher's TOML file and flags, run-time rules,
`_DWM_TREE` as read back at a restart, XKB symbols names and title
truncation. Each runs with `fuzz/fuzz-<target> -max_total_time=60
fuzz/corpus/<target>`; CI runs each one for five minutes.

```sh
docker build -t dwm-test:local -f test/Dockerfile test/

docker run --rm -e SHOW_TRAY=1 -v "$PWD":/src -v /tmp/dwm-out:/out \
    -w /src dwm-test:local sh /src/test/run.sh
```

`test/run.sh` accepts `SHOW_CLIENTS`, `SHOW_ST`, `SHOW_TRAY` and the `TEST_*`
flags. `TEST_OUTLINE=1` (with `SHOW_CLIENTS=1`) checks the in-process focus
outline: geometry around the focused frame, empty input shape, hiding in
fullscreen, and the notched tabbed shape. `test/session.sh` covers
restart/exit; `test/focus.sh` checks that the keyboard really reaches the
focused client (tag switches, tabs, closing, short-lived windows, clicks,
fullscreen-at-map, `_NET_ACTIVE_WINDOW`) and exits non-zero on failure;
`test/icons.sh`, `test/modes.sh`, `test/fixed.sh`, and
`test/taglayouts.sh` cover icons, binding modes, fixed-size prompts, and
per-workspace layouts. `test/restart.sh` checks that a restart (key and SIGHUP)
keeps the state and that SIGTERM hands the windows back; `test/tasks.sh` covers tasks (bar prompt, switching, per-task tags and
layouts, moving windows, EWMH desktops, restart, removal and
`~/.dwm/tasks` at login); `test/taskcolor.sh` covers the per-task border
colour (picker, IPC, file, restart); `test/titlebar.sh` builds with
`showtitlebar = 0` and checks that no window gets a title bar and that only
the focused stacked/tabbed container shows its one-line strip; `test/minimize.sh` covers minimizing from the
taskbar (tiled, floating and tabbed windows, client and pager requests,
restart); `test/taskdrag.sh` covers dragging taskbar entries onto tags and tasks; `test/ewmh.sh`
covers the EWMH/Motif support, ARGB frames, drag-to-swap,
40 tabs and the icon theme fallback (PNG and SVG); `test/tree.sh` covers the
container tree (split, stacked/tabbed strips, toggle split, focus and move
through the tree, resize, restart, empty containers); `test/ipc.sh` covers
the IPC socket and `dwm-msg`, the urgent task label with `Mod+u`, and the
overview; `test/treeresize.sh` covers resizing tiled windows and
their gaps with the mouse and focus parent/child; `test/sticky.sh` sticky
windows, edge snapping and docks; `test/swallow.sh` swallowing (on a copy
built with its test terminal); `test/menu.sh` the window menu and searching
in the overview and Alt+Tab; `test/blocks.sh` the status blocks (on a copy
pointed at a fake `/sys`) and the keyboard layout block; `test/sync.sh`
`_NET_WM_SYNC_REQUEST` (a slow test client resized with the mouse);
`test/floatcont.sh` floating containers.

The audit job (`test/audit.sh`) checks the sources and scripts for network
and telemetry primitives, unexpected `exec` callers, URLs, zero-width
characters and tracked binaries. The build job compiles twice and compares
the hashes, so the same checkout must produce the same bytes.

## Files

| Path | Purpose |
|---|---|
| `config.h` | the deployed configuration |
| `dwm.c` | core: setup, events, clients, focus, monitors, the event loop |
| `bar.c` | text widths, window icons, the bar and its taskbar |
| `tree.c`, `deco.c`, `treeresize.c` | the container tree, its title strips and title bars, resizing it with the mouse |
| `mouse.c`, `outline.c` | moving/resizing with the mouse (edge snap, vblank pacing), the focus outline |
| `floatcont.c`, `sync.c` | floating containers, `_NET_WM_SYNC_REQUEST` |
| `fuzz/` | libFuzzer harnesses and their seeds (`make fuzz`) |
| `state.c`, `tasks.c` | restart state, tasks and the bar prompt |
| `swallow.c`, `dock.c` | swallowing, docks and struts |
| `overview.c`, `colorpick.c`, `alttab.c`, `menu.c`, `search.c` | overview, task colour picker, Alt+Tab, window menu, window search |
| `comp.c`, `launcher.c`, `status.c` | compositor, launcher, status blocks |
| `ipc.c`, `layouts.c` | the IPC socket, saved layouts and run-time rules |

The `.c` files other than `drw.c`, `icontheme.c`, `util.c` and `dwm-msg.c`
are included by `dwm.c` (one translation unit, every function static).
| `dwm-msg.c` | the IPC client |
| `nanosvg/` | bundled SVG parser and rasterizer (zlib license) |
| `patches/` | upstream patches applied verbatim (`systray`) |
| `integration/` | session wrapper, autostart, clock, volume block, restart/exit |
| `test/` | Docker/Xvfb harness and helpers |
