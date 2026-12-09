# ideOverlay M7 soak, run from an UNELEVATED shell against the real (elevated) overlay.
# Windows blocks WM_CLOSE and commands from here to the elevated app, so this version
# can't cycle settings, toggle CPU temp or close the summary; see soak.ps1 for the full one.
#   - a test game (pacer.exe, windowed, monitor 2) every 1-2 min; half run 130-160 s
#     (a summary expected: the summary window's picture must change), half 60-100 s
#   - halfway: restart Explorer, check the tray icon comes back
#   - every minute: private/working-set memory, handles, threads, GDI/USER objects,
#     topmost/visible, tray icon present, locked, wall-clock gaps
# Keeps the display on while it runs (no settings changed). Writes log.csv, events.txt, report.txt.
param([double]$Hours = 4, [switch]$NoExplorer)
$ErrorActionPreference = 'Stop'

$Dir = Split-Path -Parent $MyInvocation.MyCommand.Path
$Out = Join-Path $Dir ("soak-" + (Get-Date -Format 'yyyyMMdd-HHmm'))
New-Item -ItemType Directory -Force $Out | Out-Null
$Csv = Join-Path $Out 'log.csv'; $Events = Join-Path $Out 'events.txt'; $Report = Join-Path $Out 'report.txt'
$Pacer = Join-Path (Split-Path -Parent $Dir) 'pacer\pacer.exe'

Add-Type -ReferencedAssemblies System.Drawing @"
using System; using System.Drawing; using System.Runtime.InteropServices;
public static class S8 {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [StructLayout(LayoutKind.Sequential)] public struct NID { public uint cbSize; public IntPtr hWnd; public uint uID; public Guid guidItem; }
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string t);
  [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern uint GetGuiResources(IntPtr p, uint flags);
  [DllImport("kernel32.dll")] public static extern IntPtr OpenProcess(uint access, bool inherit, uint pid);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  [DllImport("kernel32.dll")] public static extern uint SetThreadExecutionState(uint f);
  [DllImport("shell32.dll")] public static extern int Shell_NotifyIconGetRect(ref NID id, out RECT r);
  public static bool TrayIcon(IntPtr hwnd) {
    var id = new NID(); id.cbSize = (uint)Marshal.SizeOf(id); id.hWnd = hwnd; id.uID = 1;
    RECT r; return Shell_NotifyIconGetRect(ref id, out r) == 0;
  }
  public static uint Gui(uint pid, uint which) {
    IntPtr h = OpenProcess(0x1000, false, pid); if (h == IntPtr.Zero) return 0;
    uint n = GetGuiResources(h, which); CloseHandle(h); return n;
  }
  // A cheap fingerprint of what the window shows on screen.
  public static long Picture(IntPtr hwnd) {
    RECT r; if (hwnd == IntPtr.Zero || !GetWindowRect(hwnd, out r)) return 0;
    int w = r.R - r.L, h = r.B - r.T; if (w <= 0 || h <= 0) return 0;
    using (var b = new Bitmap(w, h)) {
      using (var g = Graphics.FromImage(b)) g.CopyFromScreen(r.L, r.T, 0, 0, b.Size);
      long sum = 17; for (int y = 0; y < h; y += 3) for (int x = 0; x < w; x += 3) sum = sum * 31 + b.GetPixel(x, y).ToArgb();
      return sum;
    }
  }
}
"@
function Win([string]$c) { [S8]::FindWindow($c, [NullString]::Value) }
function Note([string]$s) { $line = "{0}  {1}" -f (Get-Date -Format 'HH:mm:ss'), $s; Add-Content $Events $line; Write-Host $line }
function Overlay { Get-Process ideOverlay -EA SilentlyContinue | Select-Object -First 1 }
function Wait-For([scriptblock]$cond, [int]$seconds) {
  $end = (Get-Date).AddSeconds($seconds)
  while ((Get-Date) -lt $end) { if (& $cond) { return $true }; Start-Sleep -Milliseconds 250 }
  return $false
}
function Restart-Overlay {
  schtasks /end /tn '\ideOverlay' | Out-Null; Start-Sleep 2
  schtasks /run /tn '\ideOverlay' | Out-Null
  if (-not (Wait-For { (Overlay) -and (Win 'ideOverlay.Controller') -ne [IntPtr]::Zero } 15)) { throw 'overlay did not start from its task' }
  Start-Sleep 3
}

[void][S8]::SetThreadExecutionState([uint32]2147483651)  # ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED
Note "soak start: $Hours h (unelevated edition), output $Out"
Restart-Overlay   # a fresh start, and closes anything left open
$proc = Overlay
Note "overlay pid $($proc.Id)"
'time,minute,pid,private_mb,ws_mb,handles,threads,gdi,user,topmost,visible,tray,locked,gap_s,game,summary_open' | Set-Content $Csv

$start = Get-Date; $end = $start.AddHours($Hours)
$rng = New-Object Random
$game = $null; $expect = $false; $nextGame = $start.AddSeconds(20); $before = 0
$nextLog = $start; $explorerDone = $false; $lastTick = Get-Date; $wasLocked = $false
$stats = @{ games = 0; expected = 0; seen = 0; unexpected = 0; topmostLost = 0; restarts = 0; gaps = 0; trayMissing = 0 }

try {
  while ((Get-Date) -lt $end) {
    Start-Sleep -Milliseconds 500
    $now = Get-Date
    $gap = ($now - $lastTick).TotalSeconds; $lastTick = $now
    if ($gap -gt 30) { $stats.gaps++; Note ("wall-clock gap of {0:N0} s (sleep or a stall)" -f $gap); $nextGame = $now.AddSeconds(20) }

    $proc = Overlay
    if (-not $proc) { $stats.restarts++; Note 'OVERLAY NOT RUNNING (crash or exit) - restarting it from the task'; Restart-Overlay; continue }

    $locked = [bool](Get-Process LogonUI -EA SilentlyContinue)
    if ($locked -ne $wasLocked) { Note ($(if ($locked) { 'session locked' } else { 'session unlocked' })); $wasLocked = $locked }

    # --- the test game ---
    if ($game -and $game.HasExited) {
      $stats.games++
      $changed = Wait-For { $p = [S8]::Picture((Win 'ideOverlay.Summary')); $p -ne 0 -and $p -ne $before } 10
      if ($expect) { $stats.expected++; if ($changed) { $stats.seen++ } else { Note 'MISSING summary after a long game' } }
      elseif ($changed) { $stats.unexpected++; Note 'summary changed after a SHORT game (not expected)' }
      $game = $null; $nextGame = $now.AddSeconds($rng.Next(10, 30))
    }
    if (-not $game -and $now -ge $nextGame -and -not $locked) {
      $expect = ($rng.Next(2) -eq 0)
      $secs = if ($expect) { $rng.Next(130, 161) } else { $rng.Next(60, 101) }
      $fps = @(60, 90, 120, 144, 165)[$rng.Next(5)]
      $before = [S8]::Picture((Win 'ideOverlay.Summary'))
      $game = Start-Process $Pacer -ArgumentList $fps, $secs, 'window', 1, 1 -PassThru
      Note "game: $fps fps for $secs s$(if ($expect) { ' (summary expected)' })"
    }

    # --- Explorer restart, once, halfway ---
    if (-not $NoExplorer -and -not $explorerDone -and $now -ge $start.AddHours($Hours / 2)) {
      $explorerDone = $true
      Note 'restarting Explorer'
      Get-Process explorer -EA SilentlyContinue | Stop-Process -Force
      if (-not (Wait-For { Get-Process explorer -EA SilentlyContinue } 10)) { Start-Process explorer.exe }
      $back = Wait-For { [S8]::TrayIcon((Win 'ideOverlay.Controller')) } 30
      Note "tray icon back after Explorer restart: $back"
      if (-not $back) { $stats.trayMissing++ }
    }

    # --- the minute log ---
    if ($now -ge $nextLog) {
      $nextLog = $nextLog.AddMinutes(1)
      $ov = Win 'ideOverlay.Overlay'
      $topmost = ($ov -ne [IntPtr]::Zero) -and (([S8]::GetWindowLong($ov, -20) -band 0x8) -ne 0)
      $visible = ($ov -ne [IntPtr]::Zero) -and [S8]::IsWindowVisible($ov)
      if ($visible -and -not $topmost) { $stats.topmostLost++; Note 'OVERLAY VISIBLE BUT NOT TOPMOST' }
      $tray = [S8]::TrayIcon((Win 'ideOverlay.Controller'))
      $row = @(
        $now.ToString('HH:mm:ss'), [int]($now - $start).TotalMinutes, $proc.Id,
        [math]::Round($proc.PrivateMemorySize64 / 1MB, 2), [math]::Round($proc.WorkingSet64 / 1MB, 2),
        $proc.HandleCount, $proc.Threads.Count, [S8]::Gui([uint32]$proc.Id, 0), [S8]::Gui([uint32]$proc.Id, 1),
        [int]$topmost, [int]$visible, [int]$tray, [int]$locked, [int]$gap, [int]($null -ne $game),
        [int]((Win 'ideOverlay.Summary') -ne [IntPtr]::Zero)
      ) -join ','
      Add-Content $Csv $row
    }
  }
}
finally {
  Note 'soak ending'
  if ($game -and -not $game.HasExited) { $game.Kill() }
  Get-Process pacer -EA SilentlyContinue | Stop-Process -Force
  [void][S8]::SetThreadExecutionState([uint32]2147483648)

  $rows = @(Import-Csv $Csv)
  $r = New-Object System.Collections.Generic.List[string]
  $r.Add("ideOverlay soak (unelevated edition), $(Get-Date -Format 'yyyy-MM-dd'), $([math]::Round(((Get-Date) - $start).TotalHours, 2)) h, $($rows.Count) samples")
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
  $r.Add("games $($stats.games); summaries expected $($stats.expected), seen $($stats.seen), after a short game $($stats.unexpected)")
  $r.Add("overlay restarts (crash/exit) $($stats.restarts); topmost lost $($stats.topmostLost); tray missing after Explorer restart $($stats.trayMissing)")
  $r.Add("wall-clock gaps $($stats.gaps); minutes locked $(@($rows | Where-Object { $_.locked -eq '1' }).Count); minutes without the tray icon $(@($rows | Where-Object { $_.tray -eq '0' }).Count)")
  $r | Set-Content $Report
  $r | ForEach-Object { Write-Host $_ }
  Write-Host "Folder: $Out"
}
