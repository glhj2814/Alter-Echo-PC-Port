<# Runs the built game for a while, saves screenshots of its window only, then closes that process.
   run_test.ps1 -Out folder [-Seconds 40] [-Every 5] [-Exe path] [-DumpAt seconds: press F3, a frame capture and thread dump] #>
param([Parameter(Mandatory)][string]$Out, [int]$Seconds = 40, [double]$Every = 5,
      [string]$Exe = '', [int]$DumpAt = 0, [string]$GameArgs = '', [int]$Instance = 0, [switch]$OffScreen, [switch]$Sound)
$ErrorActionPreference = 'Stop'
if (-not $Exe) { $Exe = Join-Path (Split-Path -Parent $PSScriptRoot) 'out\build\release\AlterEcho.exe' }
# a level the game does not have ends as a crash while it loads
if ($GameArgs -match '\b(L\d\d_\w+)') {
    $clf = Join-Path (Split-Path -Parent $Exe) 'assets\ODB Data\ODB MEDIA\clf'
    if ((Test-Path $clf) -and -not (Test-Path (Join-Path $clf "$($Matches[1]).clf"))) { throw "No level $($Matches[1]): the names are those of the files in $clf" }
}
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class Win {
  [StructLayout(LayoutKind.Sequential)] public struct R { public int L, T, Rt, B; }
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out R r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int t, uint f);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
'@
[void][Win]::SetProcessDPIAware()
[void][Win]::SetThreadDpiAwarenessContext([IntPtr]-4)  # per monitor: real pixels, also for a window off-screen beside a scaled monitor
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$list = @(); if (-not $Sound) { $list += '--mute' }; if ($Instance) { $list += "--instance $Instance" }; if ($GameArgs) { $list += "--game $GameArgs" }
$more = @{}; if ($list) { $more.ArgumentList = $list -join ' ' }
$p = Start-Process @more -FilePath $Exe -WorkingDirectory (Split-Path -Parent $Exe) -PassThru
$null = $p.Handle
$start = Get-Date; $n = 0
if ($OffScreen) {  # out of the user's way, without taking the focus
    while (-not $p.HasExited -and ((Get-Date) - $start).TotalSeconds -lt 10) {
        $p.Refresh(); if ($p.MainWindowHandle -ne [IntPtr]::Zero) { [void][Win]::SetWindowPos($p.MainWindowHandle, [IntPtr]1, -20000, 0, 0, 0, 0x15); Start-Sleep -Milliseconds 700 }
        if (((Get-Date) - $start).TotalSeconds -gt [math]::Min(4, 2 * $Every)) { break }; Start-Sleep -Milliseconds 50
    }
}
while (((Get-Date) - $start).TotalSeconds -lt $Seconds) {
    if ($p.WaitForExit([int]($Every * 1000))) { break }
    $p.Refresh(); $h = $p.MainWindowHandle; $r = New-Object Win+R; $n++
    if ($DumpAt -and ((Get-Date) - $start).TotalSeconds -ge $DumpAt) { [void][Win]::PostMessage($h, 0x100, [IntPtr]0x72, [IntPtr]1); $DumpAt = 0 }
    $state = "t=$([int]((Get-Date) - $start).TotalSeconds)s cpu=$([math]::Round($p.TotalProcessorTime.TotalSeconds,1)) mem=$([int]($p.WorkingSet64/1MB))MB title='$($p.MainWindowTitle)' responding=$($p.Responding)"
    if ($h -ne [IntPtr]::Zero -and [Win]::GetClientRect($h, [ref]$r) -and $r.Rt -gt 0) {
        $b = New-Object Drawing.Bitmap $r.Rt, $r.B; $g = [Drawing.Graphics]::FromImage($b); $dc = $g.GetHdc()
        [void][Win]::PrintWindow($h, $dc, 3); $g.ReleaseHdc($dc); $g.Dispose()
        $b.Save((Join-Path $Out ('shot_{0:d2}.png' -f $n))); $b.Dispose(); $state += " shot=$n"
    }
    $state
}
if ($p.HasExited) { "exited by itself, code 0x{0:X8}" -f $p.ExitCode } else { $p.Kill(); $p.WaitForExit(); 'still running, closed by the test' }
