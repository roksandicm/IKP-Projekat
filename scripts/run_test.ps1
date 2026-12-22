# Starts the whole network (3 stations + 4 aggregators), runs data_source once, prints a summary.
# "once" makes the root stop after that source, which stops the whole network.
# Example: .\scripts\run_test.ps1 -Query "region 10 0 5"
param(
    [string]$Query = "country 0 0 5",   # arguments after host and port of data_source
    [int]$Updates = 50,                 # updates each station publishes
    [int]$Interval = 1,                 # ms between station updates
    [string]$Out = ""                   # optional file for the full data_source output
)

Set-Location (Split-Path $PSScriptRoot -Parent)
$topology = "config\example.topology"

# Remove leftovers of a previous run.
Get-Process aggregator, data_destination -ErrorAction SilentlyContinue | Stop-Process -Force

$stations = @{ 101 = 1000; 102 = 2000; 201 = 3000 }
foreach ($id in $stations.Keys) {
    Start-Process .\build\data_destination.exe "$topology $id $($stations[$id]) $Interval $Updates" -WindowStyle Minimized
}
foreach ($id in 11, 10, 20, 1) {
    Start-Process .\build\aggregator.exe "$topology $id 1000 once" -WindowStyle Minimized
}
Start-Sleep 5

$srcArgs = @("127.0.0.1", "27001") + ($Query -split ' ')
$output = & .\build\data_source.exe @srcArgs 2>&1 | ForEach-Object { "$_" }

if ($Out) { $output | Out-File $Out -Encoding utf8 }

$requests = @($output | Where-Object { $_ -match '^request=' })
$updatesSeen = @($output | Where-Object { $_ -match '^update=' }).Count
"Query:            $Query"
"Requests answered: $($requests.Count)"
"Updates received:  $updatesSeen"
"First answer:      $($requests | Select-Object -First 1)"
"Last answer:       $($requests | Select-Object -Last 1)"
$output | Where-Object { $_ -match '^Completed|rror|Missing|Cannot' }
