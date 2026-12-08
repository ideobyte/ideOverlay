# Dear ImGui

Draws the settings window and nothing else. The overlay itself never uses it.

- Upstream: https://github.com/ocornut/imgui
- Pinned: tag `v1.93.1`, commit `1ddd7ee13d12cf2663ca175141e38398fab39711`
- License: MIT (`LICENSE.txt`)

## What is here

All of these are from upstream, unmodified:

| Path | Purpose |
|---|---|
| `imgui.cpp`, `imgui_draw.cpp`, `imgui_tables.cpp`, `imgui_widgets.cpp` | Core library |
| `imgui.h`, `imgui_internal.h`, `imconfig.h`, `imstb_*.h` | Core headers (`imconfig.h` is the stock one) |
| `backends/imgui_impl_win32.*` | Win32 input and window messages |
| `backends/imgui_impl_dx11.*` | Direct3D 11 renderer |

`imgui_demo.cpp`, the other backends, the examples, the docs and the misc folder are left out.

## Build

`CMakeLists.txt` builds a static `imgui` library at `/W1`. It defines these for both
the library and the app:

| Define | Why |
|---|---|
| `IMGUI_DISABLE_DEMO_WINDOWS`, `IMGUI_DISABLE_DEBUG_TOOLS` | Not shipped |
| `IMGUI_DISABLE_OBSOLETE_FUNCTIONS` | Only the current API is used |
| `IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS` | There are no text fields, so no IME |
| `IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS` | No links to open |
| `IMGUI_IMPL_WIN32_DISABLE_GAMEPAD` | No XInput DLL load |

The app delay-loads `d3d11.dll`, `dxgi.dll`, `d3dcompiler_47.dll` and `dwmapi.dll`. They
load the first time the settings window opens, not at startup.

## Updating

Replace the files above with the ones from the new tag. Then update the pin here and the
version in `CMakeLists.txt`, and build. The custom widgets in
`src/settings/SettingsWindow.cpp` use the `ImDrawList` API directly, which upstream
sometimes renames: 1.93 renamed `ImDrawFlags_RoundCorners*` and swapped the `AddPolyline`
arguments.
