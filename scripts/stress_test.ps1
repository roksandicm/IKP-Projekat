# Two stress tests with Windows Performance Counters. Build the Release version first.
#   Test 1 "flood":   3 stations publish without pause while the source sends queries.
#   Test 2 "failure": 4 regions with 40 stations; 8 stations are killed while queries run.
# Example: .\scripts\stress_test.ps1            (both tests)
#          .\scripts\stress_test.ps1 -Test 2    (only the second one)
param(
    [ValidateSet("1", "2", "all")][string]$Test = "all",
    [string]$Bin = "",                                  # folder with the .exe files
    [string]$Out = (Join-Path $env:TEMP "ikp_stress"),  # raw answers and counter samples
    [int]$FloodUpdates = 1500000,                       # test 1: updates per station
    [int]$FloodQueries = 15000,
    [int]$FailureQueries = 20000
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
if (-not $Bin) {
    $Bin = "build-vs\Release", "build\Release", "build-vs\Debug", "build\Debug", "build" |
        ForEach-Object { Join-Path $root $_ } |
        Where-Object { Test-Path (Join-Path $_ "aggregator.exe") } | Select-Object -First 1
    if (-not $Bin) { throw "Programs not found. Build the project or pass -Bin." }
}
$Bin = (Resolve-Path $Bin).Path
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$script:allPassed = $true

function Test-Check([string]$Name, [bool]$Ok) {
    if (-not $Ok) { $script:allPassed = $false }
    "  [{0}] {1}" -f $(if ($Ok) { "PASS" } else { "FAIL" }), $Name
}

# Sums over all aggregator processes, so the changing "aggregator#N" names do not matter.
function Get-Sample([double]$Seconds) {
    $names = "% Processor Time", "Private Bytes", "Handle Count", "Thread Count"
    try {
        $samples = (Get-Counter ($names | ForEach-Object { "\Process(aggregator*)\$_" })).CounterSamples |
            Where-Object InstanceName -match '^aggregator(#\d+)?$'   # not Windows AggregatorHost
    } catch { Start-Sleep -Milliseconds 200; return }  # a process ended or counters are unavailable
    $sum = @{}
    foreach ($n in $names) {
        $sum[$n] = ($samples | Where-Object { $_.Path -like "*\$n" } | Measure-Object CookedValue -Sum).Sum
    }
    [pscustomobject]@{
        Second = [math]::Round($Seconds, 1); CpuPercent = [math]::Round($sum["% Processor Time"])
        PrivateKB = [math]::Round($sum["Private Bytes"] / 1KB)
        Handles = $sum["Handle Count"]; Threads = $sum["Thread Count"]
    }
}

# Nodes: Id, Parent, Region, Kind. Waves: second -> station IDs to kill.
function Invoke-Stress($Name, $Nodes, $Registered, $Updates, $Queries, $Waves, $BasePort) {
    $topology = Join-Path $Out "$Name.topology"
    $port = $BasePort
    $Nodes | ForEach-Object { "$($_.Id) $($_.Parent) $($_.Region) $($_.Kind) 127.0.0.1 $port"; $port++ } |
        Set-Content $topology -Encoding ascii
    $process = @{}
    $source = $null
    $killed = @()
    $counters = @()
    $answers = Join-Path $Out "$Name.answers.txt"
    $errors = Join-Path $Out "$Name.errors.txt"
    try {
        foreach ($n in ($Nodes | Sort-Object { $_.Kind -eq "agr" }, { -$_.Id })) {
            if ($n.Kind -eq "station") { $exe = "data_destination.exe"; $tail = "$Registered 0 $Updates" }
            else { $exe = "aggregator.exe"; $tail = "1000 once" }
            $p = Start-Process (Join-Path $Bin $exe) "`"$topology`" $($n.Id) $tail" -PassThru -WindowStyle Hidden
            $null = $p.Handle   # keeps ExitCode readable after the process ends
            $process[$n.Id] = $p
        }
        $limit = (Get-Date).AddSeconds(20)
        $ip = [Net.NetworkInformation.IPGlobalProperties]::GetIPGlobalProperties()
        while (-not ($ip.GetActiveTcpListeners() | Where-Object Port -eq $BasePort)) {
            if ((Get-Date) -gt $limit) { throw "The root did not start." }
            Start-Sleep -Milliseconds 50
        }
        $source = Start-Process (Join-Path $Bin "data_source.exe") "127.0.0.1 $BasePort country 0 0 $Queries" `
            -PassThru -WindowStyle Hidden -RedirectStandardOutput $answers -RedirectStandardError $errors
        $null = $source.Handle
        $clock = [Diagnostics.Stopwatch]::StartNew()
        while (-not $source.HasExited) {
            foreach ($second in @($Waves.Keys | Sort-Object)) {
                if ($clock.Elapsed.TotalSeconds -ge $second -and $killed -notcontains $Waves[$second][0]) {
                    foreach ($id in $Waves[$second]) { $process[$id].Kill(); $killed += $id }
                }
            }
            $sample = Get-Sample $clock.Elapsed.TotalSeconds
            if ($sample) { $counters += $sample }
            if ($clock.Elapsed.TotalSeconds -gt 300) { $source.Kill(); break }
        }
        $source.WaitForExit()
        $limit = (Get-Date).AddSeconds(20)
        foreach ($p in $process.Values) {
            $null = $p.WaitForExit([math]::Max(0, [int]($limit - (Get-Date)).TotalMilliseconds))
        }
        $survivors = @($process.Keys | Where-Object { $killed -notcontains $_ })
        $clean = @($survivors | Where-Object { $process[$_].HasExited -and $process[$_].ExitCode -eq 0 }).Count
    } finally {
        # Stop only what this script started.
        foreach ($p in @($process.Values) + $source) { if ($p -and -not $p.HasExited) { $p.Kill() } }
    }
    $counters | Export-Csv (Join-Path $Out "$Name.counters.csv") -NoTypeInformation

    $status = @{}
    $answered = 0; $updatesSeen = 0; $ordered = $true; $valid = $true
    $lastRegistered = [long]::MaxValue; $voted = [long]0; $firstVoted = $null
    $total = @($Nodes | Where-Object Kind -eq "station").Count
    foreach ($line in [IO.File]::ReadLines($answers)) {
        if ($line.StartsWith("update=")) { $updatesSeen++; continue }
        if ($line -notmatch '^request=(\d+) status=(\d) registered=(\d+) voted=(\d+)') { continue }
        $answered++
        if ([long]$Matches[1] -ne $answered) { $ordered = $false }
        $code = [int]$Matches[2]; $reg = [long]$Matches[3]; $voted = [long]$Matches[4]
        $status[$code] = 1 + $status[$code]
        if ($null -eq $firstVoted) { $firstVoted = $voted }
        # Ok only with every station; a missing station must be visible as Partial.
        $missing = $total - $reg / $Registered
        if ($reg % $Registered -or $reg -gt $lastRegistered -or $missing -gt $killed.Count -or
            $code -ne $(if ($missing) { 1 } else { 0 })) { $valid = $false }
        $lastRegistered = $reg
    }
    $alive = $total - $killed.Count
    ""
    "=== $Name ==="
    "  Programs:  $Bin"
    "  Network:   $(@($Nodes).Count - $total) aggregators, $total stations, $($killed.Count) killed"
    "  Published: $($total * [long]$Updates) updates; $updatesSeen combined updates reached the source"
    "  Source:    $(((Get-Content $errors) -join ' ').Trim())"
    "  Answers:   Ok=$([int]$status[0]) Partial=$([int]$status[1]) NotFound=$([int]$status[2]) Failed=$([int]$status[3])"
    "  Voted:     first $firstVoted, last $voted"
    if ($counters) {
        $cpu = $counters | Measure-Object CpuPercent -Average -Maximum
        "  CPU of all aggregators: average {0:N0}%, maximum {1:N0}% (100% = one logical core)" -f $cpu.Average, $cpu.Maximum
        foreach ($c in "PrivateKB", "Handles", "Threads") {
            $m = $counters | Measure-Object $c -Minimum -Maximum
            "  {0}: first {1}, last {2}, minimum {3}, maximum {4}" -f $c, $counters[0].$c, $counters[-1].$c, $m.Minimum, $m.Maximum
        }
    }
    Test-Check "all $Queries queries answered in order" ($answered -eq $Queries -and $ordered -and $source.ExitCode -eq 0)
    Test-Check "status matches the stations included in every answer" $valid
    Test-Check "last answer has the exact final sum" ($lastRegistered -eq $alive * [long]$Registered -and $voted -eq $alive * [long]$Updates)
    if ($killed) { Test-Check "stations were killed while queries were running" ([int]$status[0] -gt 0 -and [int]$status[1] -gt 0) }
    Test-Check "$($survivors.Count) remaining processes stopped with exit code 0" ($clean -eq $survivors.Count)
}

function New-Node($Id, $Parent, $Region, $Kind) {
    [pscustomobject]@{ Id = $Id; Parent = $Parent; Region = $Region; Kind = $Kind }
}

if ($Test -ne "2") {
    $nodes = (New-Node 1 0 0 agr), (New-Node 10 1 10 agr), (New-Node 20 1 20 agr), (New-Node 11 10 11 agr),
             (New-Node 101 11 11 station), (New-Node 102 10 10 station), (New-Node 201 20 20 station)
    Invoke-Stress "flood" $nodes 2000000 $FloodUpdates $FloodQueries @{} 28001
}
if ($Test -ne "1") {
    $nodes = @(New-Node 1 0 0 agr)
    foreach ($r in 10, 20, 30, 40) {
        $nodes += New-Node $r 1 $r agr
        foreach ($s in 1..10) { $nodes += New-Node ($r * 10 + $s) $r $r station }
    }
    Invoke-Stress "failure" $nodes 10000 1000 $FailureQueries @{ 3 = 101, 201, 301, 401; 6 = 102, 202, 302, 402 } 28101
}
""
"Raw data: $Out"
if ($script:allPassed) { "RESULT: PASS"; exit 0 } else { "RESULT: FAIL"; exit 1 }
