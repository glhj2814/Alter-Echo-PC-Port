<# Drives the real launcher window off-screen with posted keys and saves pictures of it.
   drive.ps1 -Exe path -Out folder -Do 'shot start','key Down Enter','text C:\x','wait 500','click 100 200','shot end' [-Page name]
   Closes the launcher at the end unless -Keep; -Attach drives the one with that process id. #>
param([Parameter(Mandatory)][string]$Exe, [Parameter(Mandatory)][string]$Out, [string[]]$Do = @(), [string]$Page = '', [int]$Attach = 0,
      [switch]$Keep, [int]$Width = 0, [int]$Height = 0)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class Drive {
  [StructLayout(LayoutKind.Sequential)] public struct R { public int L, T, Rt, B; }
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out R r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int t, uint f);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
'@
[void][Drive]::SetProcessDPIAware()
New-Item -ItemType Directory -Force -Path $Out | Out-Null
if ($Attach) { $p = Get-Process -Id $Attach }
else {
    $a = '--offscreen'; if ($Page) { $a += " --page $Page" }
    $p = Start-Process -FilePath $Exe -ArgumentList $a -WorkingDirectory (Split-Path -Parent $Exe) -PassThru
}
$null = $p.Handle
for ($i = 0; $i -lt 100; $i++) { $p.Refresh(); if ($p.HasExited) { "exited, code $($p.ExitCode)"; exit 1 }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { break }; Start-Sleep -Milliseconds 100 }
$h = $p.MainWindowHandle
if ($Width) { [void][Drive]::SetWindowPos($h, [IntPtr]1, -20000, 0, $Width, $Height, 0x10) }
Start-Sleep -Milliseconds 900
[void][Drive]::PostMessage($h, 7, [IntPtr]0, [IntPtr]0)  # as if it had the focus
$vk = @{ Up = 0x26; Down = 0x28; Left = 0x25; Right = 0x27; Enter = 0x0D; Esc = 0x1B; Space = 0x20; Tab = 0x09; Home = 0x24; End = 0x23; Back = 0x08; PageDown = 0x22 }
foreach ($step in $Do) {
    if ($p.HasExited) { "exited, code $($p.ExitCode)"; exit 1 }
    $verb, $rest = $step -split ' ', 2
    switch ($verb) {
        'key' { foreach ($k in $rest -split ' ') {
                [void][Drive]::PostMessage($h, 0x100, [IntPtr]$vk[$k], [IntPtr]1); Start-Sleep -Milliseconds 70
                [void][Drive]::PostMessage($h, 0x101, [IntPtr]$vk[$k], [IntPtr]1); Start-Sleep -Milliseconds 110 } }
        'text' { foreach ($c in $rest.ToCharArray()) { [void][Drive]::PostMessage($h, 0x102, [IntPtr][int]$c, [IntPtr]1) }; Start-Sleep -Milliseconds 300 }
        'wait' { Start-Sleep -Milliseconds ([int]$rest) }
        'click' { $x, $y = $rest -split ' '; $l = [IntPtr](([int]$y -shl 16) -bor [int]$x)
                  [void][Drive]::PostMessage($h, 0x200, [IntPtr]0, $l); [void][Drive]::PostMessage($h, 0x201, [IntPtr]1, $l); Start-Sleep -Milliseconds 80
                  [void][Drive]::PostMessage($h, 0x202, [IntPtr]0, $l); Start-Sleep -Milliseconds 200 }
        'shot' {
            $r = New-Object Drive+R; [void][Drive]::GetClientRect($h, [ref]$r)
            # minimized while the game runs: wait for it to come back
            for ($i = 0; $r.Rt -eq 0 -and $i -lt 50; $i++) { Start-Sleep -Milliseconds 200; [void][Drive]::GetClientRect($h, [ref]$r) }
            if ($r.Rt -eq 0) { "shot $rest skipped: still minimized"; continue }
            $b = New-Object Drawing.Bitmap $r.Rt, $r.B; $g = [Drawing.Graphics]::FromImage($b); $dc = $g.GetHdc()
            [void][Drive]::PrintWindow($h, $dc, 3); $g.ReleaseHdc($dc); $g.Dispose()
            $b.Save((Join-Path $Out "$rest.png")); $b.Dispose(); "shot $rest $($r.Rt)x$($r.B)" }
    }
}
if ($Keep) { "pid $($p.Id)" }
else { [void][Drive]::PostMessage($h, 0x10, [IntPtr]0, [IntPtr]0); if ($p.WaitForExit(8000)) { "closed, code $($p.ExitCode)" } else { try { $p.Kill(); 'did not close, ended' } catch { 'closing, but Windows has not ended it yet' } } }
