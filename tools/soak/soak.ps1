# ideOverlay M7 soak: 4 hours of sped-up use against the real (elevated) overlay.
# Run from an ADMIN PowerShell (posting commands to the elevated overlay needs the same level):
#   powershell -NoProfile -ExecutionPolicy Bypass -File <this file> [-Hours 4]
#
# What it does, on a loop:
#   - a test "game" (pacer.exe, windowed, monitor 2) every 1-2 min: half of them run 130-160 s
#     (a session summary is expected), half 60-100 s (none expected); random fps, spikes on
#   - every 10 min: open settings, check it appeared, close it, check it went
#   - every 10 min (offset 5): toggle the CPU temp stat (PawnIO open/close)
#   - at the halfway mark: restart Explorer, check the tray icon comes back
#   - every minute: log private/working-set memory, handles, threads, GDI/USER objects,
#     topmost/visible, tray icon present, locked, and any wall-clock gap (sleep)
# You do sleep/wake and lock/unlock once yourself; the log notes both.
# At the end (or Ctrl+C): stop the game, close the overlay, restore settings.ini, start the
# overlay again from its task, and write report.txt.
param([double]$Hours = 4)
$ErrorActionPreference = 'Stop'

$Dir = Split-Path -Parent $MyInvocation.MyCommand.Path
$Out = Join-Path $Dir ("soak-" + (Get-Date -Format 'yyyyMMdd-HHmm'))
New-Item -ItemType Directory -Force $Out | Out-Null
$Csv = Join-Path $Out 'log.csv'
$Events = Join-Path $Out 'events.txt'
$Report = Join-Path $Out 'report.txt'
$Pacer = Join-Path (Split-Path -Parent $Dir) 'pacer\pacer.exe'
$Ini = "$env:APPDATA\ideOverlay\settings.ini"
$IniBak = Join-Path $Out 'settings.ini.bak'
$Exe = Join-Path (Split-Path -Parent (Split-Path -Parent $Dir)) 'build\release\ideOverlay.exe'

$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { throw 'Run this from an admin PowerShell: the overlay runs elevated and ignores commands from a normal one.' }
if (-not (Test-Path $Pacer)) { throw "Missing $Pacer" }

Add-Type @"
using System; using System.Runtime.InteropServices;
public static class Soak {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [StructLayout(LayoutKind.Sequential)] public struct NOTIFYICONIDENTIFIER { public uint cbSize; public IntPtr hWnd; public uint uID; public Guid guidItem; }
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string t);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern uint GetGuiResources(IntPtr p, uint flags);
  [DllImport("shell32.dll")] public static extern int Shell_NotifyIconGetRect(ref NOTIFYICONIDENTIFIER id, out RECT r);
  public static bool TrayIcon(IntPtr hwnd) {
    var id = new NOTIFYICONIDENTIFIER(); id.cbSize = (uint)Marshal.SizeOf(id); id.hWnd = hwnd; id.uID = 1;
    RECT r; return Shell_NotifyIconGetRect(ref id, out r) == 0;
  }
}
"@

$WM_CLOSE = 0x10; $WM_APP_COMMAND = 0x8004
$CmdSettings = 1004; $CmdCpuTemp = 1220 + 9
function Win([string]$c) { [Soak]::FindWindow($c, [NullString]::Value) }
function Note([string]$s) { $line = "{0}  {1}" -f (Get-Date -Format 'HH:mm:ss'), $s; Add-Content $Events $line; Write-Host $line }
function Cmd([int]$id) { [void][Soak]::PostMessage((Win 'ideOverlay.Controller'), $WM_APP_COMMAND, [IntPtr]$id, [IntPtr]::Zero) }
function Overlay { Get-Process ideOverlay -EA SilentlyContinue | Where-Object { $_.Path -eq $Exe } | Select-Object -First 1 }
function Wait-For([scriptblock]$cond, [int]$seconds) {
  $end = (Get-Date).AddSeconds($seconds)
  while ((Get-Date) -lt $end) { if (& $cond) { return $true }; Start-Sleep -Milliseconds 250 }
  return $false
}
function Stop-Overlay {
  $p = Overlay; if (-not $p) { return }
  [void][Soak]::PostMessage((Win 'ideOverlay.Controller'), $WM_CLOSE, [IntPtr]::Zero, [IntPtr]::Zero)
  if (-not $p.WaitForExit(10000)) { Note 'overlay did not exit on WM_CLOSE; killing it'; $p.Kill() }
}
function Start-Overlay {
  schtasks /run /tn '\ideOverlay' | Out-Null
  if (-not (Wait-For { (Overlay) -and (Win 'ideOverlay.Controller') -ne [IntPtr]::Zero } 15)) { throw 'overlay did not start from its task' }
  Start-Sleep 2
}

# --- setup: session summaries on (settings.ini is restored at the end) ---
Note "soak start: $Hours h, output $Out"
Stop-Overlay
Copy-Item $Ini $IniBak -Force
$lines = @(Get-Content $Ini)
if ($lines -match '^session_summary=') { $lines = $lines -replace '^session_summary=.*', 'session_summary=1' } else { $lines += 'session_summary=1' }
[IO.File]::WriteAllLines($Ini, [string[]]$lines, (New-Object Text.UTF8Encoding $false))
Start-Overlay
$proc = Overlay
Note "overlay pid $($proc.Id)"

'time,minute,alive,pid,private_mb,ws_mb,handles,threads,gdi,user,topmost,visible,tray,locked,gap_s,game,summary_open' | Set-Content $Csv

$start = Get-Date; $end = $start.AddHours($Hours)
$rng = New-Object Random
$game = $null; $gameExpectSummary = $false; $nextGame = $start.AddSeconds(20)
$nextLog = $start; $nextSettings = $start.AddMinutes(10); $nextTemp = $start.AddMinutes(5)
$explorerDone = $false; $lastTick = Get-Date
$stats = @{ games = 0; summariesExpected = 0; summariesSeen = 0; summariesUnexpected = 0; settingsOk = 0; settingsFail = 0;
            topmostLost = 0; restarts = 0; gaps = 0; trayMissing = 0 }
$wasLocked = $false; $closeSummary = $true

try {
  while ((Get-Date) -lt $end) {
    Start-Sleep -Milliseconds 500
    $now = Get-Date
    $gap = ($now - $lastTick).TotalSeconds; $lastTick = $now
    if ($gap -gt 30) {
      $stats.gaps++; Note ("wall-clock gap of {0:N0} s (sleep or a stall)" -f $gap)
      # Times scheduled inside the gap would all fire at once; push them past it.
      $nextGame = $now.AddSeconds(20); $nextSettings = $now.AddMinutes(2); $nextTemp = $now.AddMinutes(4)
    }

    # The overlay must stay up.
    $proc = Overlay
    if (-not $proc) {
      $stats.restarts++; Note 'OVERLAY NOT RUNNING (crash or exit) - restarting it from the task'
      Start-Overlay; $proc = Overlay; continue
    }

    $locked = [bool](Get-Process LogonUI -EA SilentlyContinue)
    if ($locked -ne $wasLocked) { Note ($(if ($locked) { 'session locked' } else { 'session unlocked' })); $wasLocked = $locked }

    # --- the test game ---
    if ($game -and $game.HasExited) {
      $stats.games++
      $seen = Wait-For { (Win 'ideOverlay.Summary') -ne [IntPtr]::Zero } 10
      if ($gameExpectSummary) { $stats.summariesExpected++; if ($seen) { $stats.summariesSeen++ } else { Note 'MISSING summary after a long game' } }
      elseif ($seen) { $stats.summariesUnexpected++; Note 'summary after a SHORT game (not expected)' }
      if ($seen) {
        # Alternate: close it, or leave it for the next game's summary to reuse.
        if ($closeSummary) { [void][Soak]::PostMessage((Win 'ideOverlay.Summary'), $WM_CLOSE, [IntPtr]::Zero, [IntPtr]::Zero) }
        $closeSummary = -not $closeSummary
      }
      $game = $null; $nextGame = $now.AddSeconds($rng.Next(10, 30))
    }
    if (-not $game -and $now -ge $nextGame -and -not $locked) {
      $long = ($rng.Next(2) -eq 0)
      $secs = if ($long) { $rng.Next(130, 161) } else { $rng.Next(60, 101) }
      $fps = @(60, 90, 120, 144, 165)[$rng.Next(5)]
      $game = Start-Process $Pacer -ArgumentList $fps, $secs, 'window', 1, 1 -PassThru -WindowStyle Normal
      $gameExpectSummary = $long
      Note "game: $fps fps for $secs s$(if ($long) { ' (summary expected)' })"
    }

    # --- settings open/close ---
    if ($now -ge $nextSettings) {
      Cmd $CmdSettings
      $opened = Wait-For { (Win 'ideOverlay.Settings') -ne [IntPtr]::Zero } 10
      Start-Sleep 3
      [void][Soak]::PostMessage((Win 'ideOverlay.Settings'), $WM_CLOSE, [IntPtr]::Zero, [IntPtr]::Zero)
      $closed = Wait-For { (Win 'ideOverlay.Settings') -eq [IntPtr]::Zero } 10
      if ($opened -and $closed) { $stats.settingsOk++ } else { $stats.settingsFail++; Note "SETTINGS open=$opened closed=$closed" }
      $nextSettings = $now.AddMinutes(10)
    }

    # --- CPU temp on/off ---
    if ($now -ge $nextTemp) { Cmd $CmdCpuTemp; Note 'toggled the CPU temp stat'; $nextTemp = $now.AddMinutes(10) }

    # --- Explorer restart, once, halfway ---
    if (-not $explorerDone -and $now -ge $start.AddHours($Hours / 2)) {
      $explorerDone = $true
      Note 'restarting Explorer'
      Get-Process explorer -EA SilentlyContinue | Stop-Process -Force
      if (-not (Wait-For { Get-Process explorer -EA SilentlyContinue } 10)) { Start-Process explorer.exe }
      $back = Wait-For { [Soak]::TrayIcon((Win 'ideOverlay.Controller')) } 30
      Note "tray icon back after Explorer restart: $back"
      if (-not $back) { $stats.trayMissing++ }
    }

    # --- the minute log ---
    if ($now -ge $nextLog) {
      $nextLog = $nextLog.AddMinutes(1)
      $proc.Refresh()
      $ov = Win 'ideOverlay.Overlay'
      $topmost = ($ov -ne [IntPtr]::Zero) -and (([Soak]::GetWindowLong($ov, -20) -band 0x8) -ne 0)
      $visible = ($ov -ne [IntPtr]::Zero) -and [Soak]::IsWindowVisible($ov)
      if ($visible -and -not $topmost) { $stats.topmostLost++; Note 'OVERLAY VISIBLE BUT NOT TOPMOST' }
      $tray = [Soak]::TrayIcon((Win 'ideOverlay.Controller'))
      $gdi = [Soak]::GetGuiResources($proc.Handle, 0); $user = [Soak]::GetGuiResources($proc.Handle, 1)
      $row = @(
        $now.ToString('HH:mm:ss'), [int]($now - $start).TotalMinutes, 1, $proc.Id,
        [math]::Round($proc.PrivateMemorySize64 / 1MB, 2), [math]::Round($proc.WorkingSet64 / 1MB, 2),
        $proc.HandleCount, $proc.Threads.Count, $gdi, $user, [int]$topmost, [int]$visible, [int]$tray,
        [int]$locked, [int]$gap, [int]($null -ne $game), [int]((Win 'ideOverlay.Summary') -ne [IntPtr]::Zero)
      ) -join ','
      Add-Content $Csv $row
    }
  }
}
finally {
  Note 'soak ending: cleaning up'
  if ($game -and -not $game.HasExited) { $game.Kill() }
  Get-Process pacer -EA SilentlyContinue | Stop-Process -Force
  Stop-Overlay
  Copy-Item $IniBak $Ini -Force
  Note 'settings.ini restored'
  try { Start-Overlay; Note 'overlay started again from its task' } catch { Note "could not restart the overlay: $_" }

  # --- report ---
  $rows = @(Import-Csv $Csv)
  $r = New-Object System.Collections.Generic.List[string]
  $r.Add("ideOverlay soak, $(Get-Date -Format 'yyyy-MM-dd'), $([math]::Round(((Get-Date) - $start).TotalHours, 2)) h, $($rows.Count) samples")
  if ($rows.Count -ge 30) {
    $warm = @($rows | Where-Object { [int]$_.minute -ge 15 })
    $n = [math]::Min(60, [math]::Floor($warm.Count / 2))
    $first = @($warm | Select-Object -First $n); $last = @($warm | Select-Object -Last $n)
    function Med($xs, $f) { $v = @($xs | ForEach-Object { [double]$_.$f } | Sort-Object); if ($v.Count) { $v[[int][math]::Floor($v.Count / 2)] } else { 0 } }
    foreach ($f in 'private_mb', 'ws_mb', 'handles', 'threads', 'gdi', 'user') {
      $a = Med $first $f; $b = Med $last $f
      $max = ($rows | ForEach-Object { [double]$_.$f } | Measure-Object -Maximum).Maximum
      $r.Add(("{0,-11} first {1,8}  last {2,8}  change {3,8:+0.##;-0.##;0}  max {4}" -f $f, $a, $b, ($b - $a), $max))
    }
    $r.Add("(first/last = median of the first and last $n minutes after a 15-minute warm-up)")
  }
  $r.Add("games $($stats.games); summaries expected $($stats.summariesExpected), seen $($stats.summariesSeen), unexpected $($stats.summariesUnexpected)")
  $r.Add("settings open/close ok $($stats.settingsOk), failed $($stats.settingsFail)")
  $r.Add("overlay restarts (crash/exit) $($stats.restarts); topmost lost $($stats.topmostLost); tray missing after Explorer restart $($stats.trayMissing)")
  $r.Add("wall-clock gaps (sleep) $($stats.gaps); minutes with tray icon missing $(@($rows | Where-Object { $_.tray -eq '0' }).Count)")
  $r | Set-Content $Report
  $r | ForEach-Object { Write-Host $_ }
  Write-Host "Log: $Csv"
}
