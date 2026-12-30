# Fails when a folder about to be published holds an icon or a picture. The desktop icon and everything it is drawn from
# belong to the player's copy of the game and are made on the player's PC only (docs/desktop_icon.md).
#   powershell -File tools\check_no_art.ps1 <folder> [names in it to leave out, with commas]
param([Parameter(Mandatory = $true)][string]$Folder, [string]$Skip = '')
$ErrorActionPreference = 'Stop'
$names = '.ico', '.cur', '.icns', '.png', '.jpg', '.jpeg', '.bmp', '.gif', '.webp', '.tga', '.dds', '.lnk'
$leave = @($Skip -split ',' | Where-Object { $_ })
$found = New-Object System.Collections.Generic.List[string]

# links are not followed: "assets" may be one to the real game
function Search-Folder([IO.DirectoryInfo]$Dir, [bool]$Top) {
    foreach ($item in $Dir.GetFileSystemInfos()) {
        if ($Top -and $leave -contains $item.Name) { continue }
        if ($item -is [IO.DirectoryInfo]) {
            if (-not ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { Search-Folder $item $false }
            continue
        }
        $bad = $names -contains $item.Extension.ToLowerInvariant()
        if (-not $bad -and $item.Length -ge 6) {
            # one under another name: how an icon, a PNG and a DDS begin
            $head = New-Object byte[] 6
            $file = [IO.File]::Open($item.FullName, 'Open', 'Read', 'ReadWrite')
            try { [void]$file.Read($head, 0, 6) } finally { $file.Dispose() }
            $hex = [BitConverter]::ToString($head)
            $bad = $hex -match '^00-00-01-00-[0-4][0-9A-F]-00$' -or $hex.StartsWith('89-50-4E-47') -or $hex.StartsWith('44-44-53-20')
        }
        if ($bad) { $found.Add($item.FullName) }
    }
}
try { Search-Folder (Get-Item -LiteralPath $Folder) $true } catch { Write-Host "Checking $Folder failed: $_"; exit 1 }
if ($found.Count) {
    Write-Host 'These icons or pictures must not be published:'
    $found | ForEach-Object { Write-Host "  $_" }
    exit 1
}
