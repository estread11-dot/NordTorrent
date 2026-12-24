# Проверяет готовые ZIP и установщик в «Песочнице Windows» — чистой системе без Visual Studio и Qt.
# Запуск:  powershell -ExecutionPolicy Bypass -File packaging\sandbox\run.ps1
# Результат: tests\sandbox-results\log.txt и снимки экрана рядом.
param([string]$Python = '', [int]$QuietSeconds = 90, [string]$Suites = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$results = Join-Path $root 'tests\sandbox-results'
if (Test-Path $results) { Get-ChildItem $results -Force | Remove-Item -Recurse -Force }
New-Item -ItemType Directory -Force $results | Out-Null
if ($Suites) { Set-Content (Join-Path $results 'suites.txt') $Suites }  # только эти наборы, через запятую
if (-not $Python) { $Python = Split-Path (Get-Command python).Source -Parent }

# Сборка для проверок отличается от обычной только каналом управления; ей нужен ещё Qt6Test.
$testBin = Join-Path $root 'dist-test'
if (Test-Path $testBin) { Remove-Item $testBin -Recurse -Force }
Copy-Item (Join-Path $root 'dist\NordTorrent') $testBin -Recurse
Copy-Item (Join-Path $root 'build\bin\NordTorrentTest.exe'), (Join-Path $root 'build\bin\Qt6Test.dll'), (Join-Path $root 'build\bin\make_video.exe') $testBin

$map = {
    param($from, $to, $ro)
    "<MappedFolder><HostFolder>$from</HostFolder><SandboxFolder>$to</SandboxFolder><ReadOnly>$ro</ReadOnly></MappedFolder>"
}
$xml = @"
<Configuration>
  <Networking>Disable</Networking>
  <MemoryInMB>6144</MemoryInMB>
  <MappedFolders>
    $(& $map (Join-Path $root 'dist') 'C:\nord\dist' 'true')
    $(& $map $testBin 'C:\nord\test-bin' 'true')
    $(& $map (Join-Path $root 'tests\e2e') 'C:\nord\e2e' 'true')
    $(& $map (Join-Path $root 'tests\media') 'C:\nord\media' 'true')
    $(& $map $PSScriptRoot 'C:\nord\sandbox' 'true')
    $(& $map $Python 'C:\Python' 'true')
    $(& $map $results 'C:\results' 'false')
  </MappedFolders>
  <LogonCommand><Command>powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Minimized -File C:\nord\sandbox\inside.ps1</Command></LogonCommand>
</Configuration>
"@
$wsb = Join-Path $results 'nordtorrent.wsb'
[IO.File]::WriteAllText($wsb, $xml)

# Окно песочницы уходит под остальные и не отбирает клавиатуру: рядом могут работать или смотреть кино.
Add-Type -Namespace Nord -Name Win -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int how);
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
[DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
public delegate bool Each(IntPtr h, IntPtr p);
[DllImport("user32.dll")] static extern bool EnumWindows(Each each, IntPtr p);
public static System.Collections.Generic.List<IntPtr> Of(System.Collections.Generic.HashSet<uint> pids) {
    var list = new System.Collections.Generic.List<IntPtr>();
    EnumWindows((h, p) => { uint pid; GetWindowThreadProcessId(h, out pid); if (pids.Contains(pid) && IsWindowVisible(h)) list.Add(h); return true; }, IntPtr.Zero);
    return list;
}
'@
$started = Get-Date
Start-Process $wsb -WindowStyle Minimized
$lowered = New-Object 'System.Collections.Generic.HashSet[IntPtr]'
while (((Get-Date) - $started).TotalSeconds -lt $QuietSeconds) {
    $pids = New-Object 'System.Collections.Generic.HashSet[uint32]'
    Get-Process -Name 'WindowsSandbox*' -ErrorAction SilentlyContinue | Where-Object { $_.StartTime -ge $started.AddSeconds(-2) } | ForEach-Object { [void]$pids.Add([uint32]$_.Id) }
    if ($pids.Count) {
        $front = [Nord.Win]::GetForegroundWindow()
        foreach ($h in [Nord.Win]::Of($pids)) {
            if ($h -eq $front -or $lowered.Add($h)) {
                [void][Nord.Win]::ShowWindow($h, 6)  # свернуть: активным снова станет прежнее окно
                [void][Nord.Win]::ShowWindow($h, 4)  # вернуть, не делая активным; свёрнутая песочница перестаёт рисовать
                [void][Nord.Win]::SetWindowPos($h, [IntPtr]1, 0, 0, 0, 0, 0x13)
            }
        }
    }
    Start-Sleep -Milliseconds 60
}
Write-Host "Песочница запущена. Ход проверки: $results\log.txt"
