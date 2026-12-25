# Starts the whole network and shows a menu for sending queries.
# In Visual Studio: set "demo" as the startup project and press F5.
param([string]$Bin = "build-vs\Debug")   # folder with the .exe files

$ErrorActionPreference = "Stop"
Set-Location (Split-Path $PSScriptRoot -Parent)
$Bin = (Resolve-Path $Bin).Path
$topology = "config\example.topology"
$host.UI.RawUI.WindowTitle = "IKP demo - menu"

# Remove leftovers of a previous demo (they would hold the same ports).
Get-Process aggregator, data_destination -ErrorAction SilentlyContinue |
    Where-Object { $_.Path -and (Split-Path $_.Path) -eq $Bin } | Stop-Process -Force

# Stations: 1 more voter per second. Only the root window stays open, the others are minimized.
$nodes = @()
foreach ($station in "101 1000", "102 2000", "201 3000") {
    $nodes += Start-Process "$Bin\data_destination.exe" "$topology $station 1000 600" -WindowStyle Minimized -PassThru
}
foreach ($id in 11, 10, 20) {
    $nodes += Start-Process "$Bin\aggregator.exe" "$topology $id" -WindowStyle Minimized -PassThru
}
$nodes += Start-Process "$Bin\aggregator.exe" "$topology 1" -PassThru
"Starting 3 stations and 4 aggregators..."
Start-Sleep 5

$queries = @{ "1" = "country", "0"; "2" = "region", "10"; "3" = "region", "20"; "4" = "station", "101" }
while ($true) {
    ""
    "1 - whole country    2 - region 10    3 - region 20    4 - station 101    0 - stop"
    $choice = Read-Host "Choice"
    if ($choice -eq "0") { break }
    if (-not $queries.ContainsKey($choice)) { continue }
    & "$Bin\data_source.exe" 127.0.0.1 27001 $queries[$choice][0] $queries[$choice][1] 0 1
}

"Press Ctrl+C in the root window (aggregator, node 1). The other nodes stop by themselves."
$nodes | Wait-Process -Timeout 30 -ErrorAction SilentlyContinue
$left = @($nodes | Where-Object { -not $_.HasExited })
if ($left) {
    "Still running after 30 s: $($left.Count). Stopping them."
    $left | Stop-Process -Force
} else { "The whole network has stopped." }
Start-Sleep 3
