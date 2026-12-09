# ideOverlay

A small performance overlay for Windows: FPS, frame times, lows and CPU, GPU and RAM
stats over your games, in terminal colours. It doesn't inject anything into games, so
there's nothing for a game update or anti-cheat to break.

<p>
  <img src="docs/screenshots/overlay.png" alt="The overlay over a game: FPS, frame time, GPU, CPU and RAM" height="190">
  &nbsp;
  <img src="docs/screenshots/drawer.png" alt="The settings drawer" height="420">
</p>

## Features

- **FPS from Windows itself.** Frame data comes from the frame events Windows already
  records for every game (ETW, through Intel's PresentMon library). Works with any
  graphics API and doesn't hook the game.
- **Frame generation shown honestly:** with DLSS or FSR frame generation on, FPS reads
  `238 (60)`, the rate you see and the rate the game actually renders.
- **Frame time, 1% and 0.1% lows, and a frame-time graph.**
- **GPU:** usage, temperature, VRAM, clock. Read from Windows (the same source as Task
  Manager), so no vendor library is loaded.
- **CPU:** usage, per-core bars and temperature (AMD Ryzen, through PawnIO; see below).
  **RAM** used and total.
- **Stays visible.** It puts itself back on top when another window takes over. A game
  in exclusive fullscreen can't be drawn over by any overlay that doesn't inject; when
  that happens ideOverlay moves to your other monitor (optional).
- **A session summary** after each game: average FPS, 1% and 0.1% lows, and FPS over
  the whole session (optional).
- **Settings in a side drawer:** block or one-line layout, presets, text size, six value
  colours, shadow or outline, background opacity, eight positions, which monitor.
- **Light:** about 12–15 MB of memory and under 0.5% of one CPU core while a game runs.
  One `.exe`, no service, no telemetry.

## Install

Download from [Releases](https://github.com/ideobyte/ideOverlay/releases/latest):

- **`ideOverlay-setup-<version>.exe`**: installs to Program Files, can start with Windows,
  and updates itself from the tray.
- **`ideOverlay-<version>.zip`**: portable. Unzip anywhere and run `ideOverlay.exe`. It
  tells you when there's a new version, but you download it yourself.

Windows 11, 64-bit (Windows 10 should work, but hasn't been tested). Developed with an
NVIDIA card; GPU stats come from Windows, so AMD and Intel cards should work too but
haven't been tested.

**SmartScreen:** the files aren't code-signed (a certificate costs money every year), so
Windows may say it "protected your PC". Choose **More info**, then **Run anyway**. Updates
from the tray are checked with ideOverlay's own signature before they install.

## Using it

It lives in the tray. Left-click the icon for the settings drawer; right-click for the
menu.

| Hotkey | Does |
|---|---|
| `Alt+Shift+O` | Show or hide the overlay |
| `Alt+Shift+L` | Switch layout |
| `Alt+Shift+P` | Lock FPS to the current game until it exits, even if another app in front renders |
| `Alt+Shift+S` | Open the settings drawer |

All four can be changed in the drawer.

### Why it asks for administrator rights

- **FPS:** Windows only lets administrators (or the "Performance Log Users" group) read
  the frame events. Without admin rights the frame stats (FPS, frame time, lows, graph)
  and CPU temperature are off; the rest works.
- **CPU temperature:** read through PawnIO's driver, which only opens for administrators.

The setup's **Start with Windows** option creates a Task Scheduler task that starts
ideOverlay with admin rights at sign-in, so there's no UAC prompt every time.

### CPU temperature and PawnIO

Windows has no standard way to read CPU temperature. ideOverlay uses
[PawnIO](https://pawnio.eu), a small open-source, signed driver that hardware monitors
(such as LibreHardwareMonitor) use instead of the old WinRing0 driver. You install it
once; the drawer offers to download its official installer. ideOverlay only opens it
while CPU temperature is shown.

Supported: AMD Ryzen (Zen 1 to Zen 5). Intel CPUs show no temperature for now.

### Anti-cheat

ideOverlay never opens a game's memory: it only asks Windows for the game's name. Even
so, some anti-cheat systems may dislike an overlay window or a hardware driver like
PawnIO. Add the game under **Excluded games** in the drawer to hide the overlay, turn
off CPU temperature, or both, while that game runs.

### Updates and privacy

With **Check for updates** on (the default), ideOverlay asks GitHub once a day whether
there's a newer release. That request, and downloading PawnIO when you ask for it, are
its only network use. Nothing about you or your PC is sent. Turn it off in the drawer's
settings page.

Settings are kept in `%APPDATA%\ideOverlay\settings.ini`.

## Building from source

Needs Visual Studio Build Tools 2022 or newer with the **Desktop development with C++**
workload (it brings CMake and Ninja).

```powershell
.\build.ps1 release
```

The exe is `build\release\ideOverlay.exe`. `.\build.ps1 installer` also builds the setup
and the portable zip into `dist\` (needs [Inno Setup 6](https://jrsoftware.org/isinfo.php)).
`tools\` has the test tools.

## License

MIT; see [LICENSE](LICENSE). Third-party code (Dear ImGui, PresentMon's PresentData,
PawnIO's AMD module) and its licenses are listed in
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
