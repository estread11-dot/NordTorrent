# Собирает готовую к запуску папку, ZIP и установщик из build\bin.
# Запуск:  powershell -ExecutionPolicy Bypass -File packaging\pack.ps1
param(
    [string]$Version = '1.1.0',
    [string]$Deps = '.deps\installed\x64-windows-nord',
    [string]$Iscc = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root
$bin = Join-Path $root 'build\bin'
$dist = Join-Path $root 'dist'
$app = Join-Path $dist 'NordTorrent'

if (Test-Path $app) { Remove-Item $app -Recurse -Force }
New-Item -ItemType Directory -Force $app | Out-Null

# ---- Программа и всё, что ей нужно для запуска
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$redist = Get-ChildItem "$vs\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" -Directory | Sort-Object FullName | Select-Object -Last 1
$dumpbin = Get-ChildItem "$vs\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe" | Sort-Object FullName | Select-Object -Last 1

$queue = New-Object System.Collections.Queue
$seen = @{}
function Add-Program([string]$from, [string]$to) {
    New-Item -ItemType Directory -Force (Split-Path $to -Parent) | Out-Null
    Copy-Item $from $to
    $queue.Enqueue($to)
}
Add-Program "$bin\NordTorrent.exe" "$app\NordTorrent.exe"
Add-Program "$bin\platforms\qwindows.dll" "$app\platforms\qwindows.dll"
Add-Program "$bin\styles\qmodernwindowsstyle.dll" "$app\styles\qmodernwindowsstyle.dll"
Add-Program "$bin\tls\qschannelbackend.dll" "$app\tls\qschannelbackend.dll"
Add-Program "$bin\multimedia\ffmpegmediaplugin.dll" "$app\multimedia\ffmpegmediaplugin.dll"
while ($queue.Count) {
    $file = $queue.Dequeue()
    foreach ($line in (& $dumpbin.FullName /nologo /dependents $file)) {
        $name = $line.Trim()
        if ($name -notmatch '^[\w\.\-\+]+\.dll$' -or $seen[$name.ToLower()]) { continue }
        $seen[$name.ToLower()] = $true
        foreach ($place in @($bin, $redist.FullName)) {
            if (Test-Path "$place\$name") { Add-Program "$place\$name" "$app\$name"; break }
        }
        if (-not (Test-Path "$app\$name") -and -not (Test-Path "$env:SystemRoot\System32\$name") -and $name -notlike 'api-ms-*') {
            throw "Не найдена библиотека $name (нужна файлу $file)"
        }
    }
}

# ---- Тексты лицензий
$lic = New-Item -ItemType Directory -Force "$app\licenses"
$names = [ordered]@{ 'libtorrent' = 'libtorrent-rasterbar'; 'qtbase' = 'Qt'; 'openssl' = 'OpenSSL'; 'boost-system' = 'Boost'; 'zlib' = 'zlib'; 'libpng' = 'libpng'
    'freetype' = 'FreeType'; 'harfbuzz' = 'HarfBuzz'; 'brotli' = 'Brotli'; 'bzip2' = 'bzip2'; 'md4c' = 'md4c'; 'double-conversion' = 'double-conversion'
    'qtmultimedia' = 'Qt Multimedia'; 'ffmpeg' = 'FFmpeg'; 'dav1d' = 'dav1d'; 'signalsmith-stretch' = 'Signalsmith Stretch'; 'signalsmith-dsp' = 'Signalsmith DSP' }
foreach ($k in $names.Keys) { Copy-Item "$Deps\share\$k\copyright" "$lic\$($names[$k]).txt" }
Copy-Item 'docs\licenses\*' $lic
Copy-Item 'docs\licenses.md' "$lic\Сведения о лицензиях.md"

# ---- Инструкция
Copy-Item 'docs\Инструкция.txt' "$app\Инструкция.txt"

# ---- ZIP
$zip = Join-Path $dist "NordTorrent-$Version-win-x64.zip"
if (Test-Path $zip) { Remove-Item $zip }
# Compress-Archive в Windows PowerShell пишет имена с обратной чертой, поэтому архив собираем сами.
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::Open($zip, 'Create', [Text.Encoding]::UTF8)
foreach ($f in Get-ChildItem $app -Recurse -File | Sort-Object FullName) {
    $entry = $f.FullName.Substring($dist.Length + 1).Replace('\', '/')
    [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $f.FullName, $entry, 'Optimal')
}
$archive.Dispose()

# ---- Установщик
if (-not $Iscc) {
    $Iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe") |
        Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $Iscc) { throw 'Inno Setup 6 не найден: https://jrsoftware.org/isdl.php' }
& $Iscc /Qp "/DAppVersion=$Version" "/DSource=$app" "$PSScriptRoot\NordTorrent.iss"
if ($LASTEXITCODE -ne 0) { throw "Установщик не собран, код $LASTEXITCODE" }

Get-ChildItem $dist -File | ForEach-Object {
    '{0}  {1:N1} МБ  SHA-256 {2}' -f $_.Name, ($_.Length / 1MB), (Get-FileHash $_.FullName -Algorithm SHA256).Hash
}
