<#
Pushes crash reports (CrashLogs\*.txt) to a GitHub repository. Off until enabled.

  push_crash_logs.ps1 -Enable -Repo owner/name   turn on: the game also pushes pending reports at its next start
  push_crash_logs.ps1 -Disable                   turn off
  push_crash_logs.ps1 -Preview                   show exactly what would be sent, send nothing
  push_crash_logs.ps1 -Push                      send pending reports now

Uses your own GitHub CLI login (gh auth login). Reports go to crash-logs/ on the crash-logs branch.
Names, folders, e-mail and IP addresses are removed first. Memory dumps (.dmp) are never sent.
#>
param([switch]$Enable, [switch]$Disable, [switch]$Preview, [switch]$Push, [string]$Repo,
      [string]$Root = '', [string]$Gh = 'gh')
$ErrorActionPreference = 'Stop'
if (-not $Root) { $Root = Split-Path -Parent $PSScriptRoot }
$config = Join-Path $Root 'crash_upload.json'
$logs = Join-Path $Root 'CrashLogs'
$utf8 = New-Object Text.UTF8Encoding($false)
$valid = '^[A-Za-z0-9][A-Za-z0-9-]*/[A-Za-z0-9._-]+$'

function Protect-Text([string]$t) {
    $swap = @(@($Root, '<game>'), @($env:USERPROFILE, '<home>'))
    foreach ($s in $swap) {
        if (-not $s[0]) { continue }
        foreach ($p in @($s[0], $s[0].Replace('\', '/'), $s[0].Replace('\', '\\'))) {
            $t = [regex]::Replace($t, [regex]::Escape($p), $s[1], 'IgnoreCase')
        }
    }
    $t = [regex]::Replace($t, '(?i)([\\/]+Users[\\/]+)[^\\/\r\n"<>|:]+', '$1<user>')
    $t = [regex]::Replace($t, '[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)+', '<email>')
    $t = [regex]::Replace($t, '(?<![\d.])(\d{1,3}\.){3}\d{1,3}(?![\d.])', '<ip>')
    foreach ($n in @($env:USERNAME, $env:COMPUTERNAME)) {
        if ($n -and $n.Length -ge 3) { $t = [regex]::Replace($t, '(?<![A-Za-z0-9])' + [regex]::Escape($n) + '(?![A-Za-z0-9])', '<name>', 'IgnoreCase') }
    }
    $t
}
function Invoke-Gh([string[]]$a) {
    $ErrorActionPreference = 'Continue'
    $out = & $Gh @a 2>$null
    if ($LASTEXITCODE -ne 0) { return $null }
    if ($null -eq $out) { return '' }
    ($out -join "`n")
}

if ($Disable) { if (Test-Path -LiteralPath $config) { Remove-Item -LiteralPath $config }; 'Crash log push is off.'; exit 0 }
if ($Enable) {
    if ($Repo -notmatch $valid) { 'Give the repository: -Enable -Repo owner/name'; exit 2 }
    [IO.File]::WriteAllText($config, (@{ repo = $Repo } | ConvertTo-Json), $utf8)
    "Crash log push is on for $Repo. If that repository is public, anyone can read the reports."; exit 0
}
$files = @(Get-ChildItem -LiteralPath $logs -Filter 'crash_*.txt' -File -ErrorAction SilentlyContinue | Sort-Object Name | Select-Object -First 10)
if ($Preview) {
    foreach ($f in $files) { "===== $($f.Name)"; Protect-Text ([IO.File]::ReadAllText($f.FullName)) }
    "$($files.Count) report(s) pending. Nothing was sent."; exit 0
}
if (-not $Push) { Get-Help $PSCommandPath; exit 0 }
if (-not (Test-Path -LiteralPath $config)) { 'Crash log push is off. Turn it on with -Enable -Repo owner/name'; exit 3 }
$target = (Get-Content -LiteralPath $config -Raw | ConvertFrom-Json).repo
if ($target -notmatch $valid) { 'crash_upload.json has no valid repository.'; exit 2 }
if ($files.Count -eq 0) { 'No pending crash reports.'; exit 0 }
if (-not (Get-Command $Gh -ErrorAction SilentlyContinue)) { 'GitHub CLI (gh) was not found.'; exit 4 }

if ($null -eq (Invoke-Gh @('api', "repos/$target/git/ref/heads/crash-logs"))) {
    $default = Invoke-Gh @('api', "repos/$target", '--jq', '.default_branch')
    if (-not $default) { "Cannot reach $target. Check the name and run: gh auth login"; exit 5 }
    $sha = Invoke-Gh @('api', "repos/$target/git/ref/heads/$default", '--jq', '.object.sha')
    if (-not $sha -or $null -eq (Invoke-Gh @('api', '--method', 'POST', "repos/$target/git/refs", '-f', 'ref=refs/heads/crash-logs', '-f', "sha=$sha"))) {
        "Could not create the crash-logs branch in $target."; exit 5
    }
}
$sent = Join-Path $logs 'sent'; New-Item -ItemType Directory -Force -Path $sent | Out-Null
$failed = 0
foreach ($f in $files) {
    $text = Protect-Text ([IO.File]::ReadAllText($f.FullName))
    $body = @{ message = "Add crash log $($f.BaseName)"; branch = 'crash-logs'; content = [Convert]::ToBase64String($utf8.GetBytes($text)) } | ConvertTo-Json
    $tmp = [IO.Path]::GetTempFileName()
    try {
        [IO.File]::WriteAllText($tmp, $body, $utf8)
        if ($null -eq (Invoke-Gh @('api', '--method', 'PUT', "repos/$target/contents/crash-logs/$($f.Name)", '--input', $tmp))) { $failed++; "Failed: $($f.Name)" }
        else { Move-Item -LiteralPath $f.FullName -Destination $sent -Force; "Pushed: $($f.Name)" }
    } finally { Remove-Item -LiteralPath $tmp -ErrorAction SilentlyContinue }
}
if ($failed) { exit 6 }
