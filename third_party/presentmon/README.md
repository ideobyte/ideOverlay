# PresentData (from Intel PresentMon)

Turns Windows' ETW graphics events into per-process presents. This is what gives the
overlay its frame rate, without injecting anything into games.

- Upstream: https://github.com/GameTechDev/PresentMon
- Pinned: tag `v2.6.1`, commit `95d0312ab564d89f4b98278a3501ba347259f6cb`
- License: MIT (`LICENSE.txt`)

## What is here

| Path | Source |
|---|---|
| `PresentData/` (sources and `ETW/` headers) | Upstream, unmodified |
| `IntelPresentMon/CommonUtilities/` `Hash.*`, `Qpc.*`, `Macro.h`, `Meta.h`, `SampleStatistics.h` | Upstream, unmodified |
| `IntelPresentMon/CommonUtilities/` `win/WinAPI.h`, `log/Log.h`, `str/String.h`, `Exception.h`, `PrecisionWaiter.h` | **Our shims** |

The shims replace Intel's logging, string, exception and timing utilities, which would
otherwise pull in a large part of their codebase:

- **`log/Log.h`:** every `pmlog_*` macro expands to an entry whose methods do nothing.
  Logging is off; there is no log file or log thread.
- **`str/String.h`:** `ToNarrow` / `ToWide` only.
- **`Exception.h`:** a minimal exception type plus the `PM_DEFINE_EX*` and `pmquell` macros.
- **`PrecisionWaiter.h`:** waits with `Sleep`. It is only used when replaying ETL files,
  which we never do.
- **`win/WinAPI.h`:** includes `<windows.h>`.

## Build

`CMakeLists.txt` compiles these sources into a static library, `presentdata`, with
warnings at `/W1` (it is not our code). Upstream builds with MSBuild.

## Updating

Copy the same files from a newer tag. Only the files listed above are needed. Check
whether the shims still cover what `PresentData` includes, then re-run the M3 checks.
