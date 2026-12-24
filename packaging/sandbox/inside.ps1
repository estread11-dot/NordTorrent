# Выполняется внутри «Песочницы Windows». Проверяет ZIP, установщик, ассоциации и удаление.
$ErrorActionPreference = 'Continue'
$res = 'C:\results'
$log = "$res\log.txt"
$script:failed = 0
function Say($t) { Add-Content -Path $log -Value ('{0:HH:mm:ss} {1}' -f (Get-Date), $t) -Encoding UTF8 }
function Check($name, $ok, $detail = '') {
    if (-not $ok) { $script:failed++ }
    Say ("  $(if ($ok) { [char]0x2713 } else { [char]0x2717 }) $name" + $(if ($detail) { " — $detail" } else { '' }))
}
Add-Type -AssemblyName System.Drawing, System.Windows.Forms
Add-Type @'
using System; using System.Text; using System.Collections.Generic; using System.Runtime.InteropServices;
public static class W {
  delegate bool Cb(IntPtr h, IntPtr p);
  [DllImport("user32.dll")] static extern bool EnumWindows(Cb c, IntPtr p);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int t, bool r);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int x, int y, uint d, UIntPtr extra);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr LoadKeyboardLayout(string id, uint flags);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr GetKeyboardLayout(uint thread);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr h, int a, out RECT r, int n);
  [DllImport("shlwapi.dll", CharSet=CharSet.Unicode)] static extern int AssocQueryString(int f, int s, string a, string e, StringBuilder o, ref uint n);
  [DllImport("shell32.dll", CharSet=CharSet.Unicode)] static extern uint ExtractIconEx(string f, int i, IntPtr[] l, IntPtr[] s, uint n);
  public static RECT Frame(IntPtr h) { RECT r; DwmGetWindowAttribute(h, 9, out r, 16); return r; }
  public static uint ThreadOf(IntPtr h) { uint p; return GetWindowThreadProcessId(h, out p); }
  public static List<KeyValuePair<IntPtr,string>> Of(int pid) {
    var r = new List<KeyValuePair<IntPtr,string>>();
    EnumWindows((h, p) => { uint o; GetWindowThreadProcessId(h, out o);
      if (o == pid && IsWindowVisible(h)) { var s = new StringBuilder(400); GetWindowText(h, s, 400); if (s.Length > 0) r.Add(new KeyValuePair<IntPtr,string>(h, s.ToString())); }
      return true; }, IntPtr.Zero);
    return r; }
  public static string Assoc(int what, string ext) { uint n = 2000; var s = new StringBuilder(2000); return AssocQueryString(0, what, ext, null, s, ref n) == 0 ? s.ToString() : ""; }
  public static bool HasIcon(string f, int i) { var l = new IntPtr[1]; return ExtractIconEx(f, i, l, null, 1) == 1 && l[0] != IntPtr.Zero; }
  public static void Press(byte mod, byte vk) { keybd_event(mod,0,0,UIntPtr.Zero); keybd_event(vk,0,0,UIntPtr.Zero); keybd_event(vk,0,2,UIntPtr.Zero); keybd_event(mod,0,2,UIntPtr.Zero); }
}
'@
function Shot($file, $hwnd = [IntPtr]::Zero) {
    if ($hwnd -ne [IntPtr]::Zero) { $r = [W]::Frame($hwnd); $x = $r.L; $y = $r.T; $w = $r.R - $r.L; $h = $r.B - $r.T }
    else { $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds; $x = 0; $y = 0; $w = $b.Width; $h = $b.Height }
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    # Окно песочницы спрятано под окнами пользователя, и снимок экрана может не получиться: это не ошибка программы.
    try { $g.CopyFromScreen($x, $y, 0, 0, $bmp.Size); $bmp.Save("$res\$file") } catch { Say "  (снимок $file не сделан: окно песочницы скрыто)" }
}
function WaitWindow($like, $seconds = 25) {
    for ($i = 0; $i -lt $seconds * 4; $i++) {
        foreach ($p in Get-Process NordTorrent -ErrorAction SilentlyContinue) {
            foreach ($w in [W]::Of($p.Id)) { if ($w.Value -like $like) { return $w } }
        }
        Start-Sleep -Milliseconds 250
    }
    return $null
}
# Выводит окно вперёд: свернуть и развернуть Windows разрешает даже программе, работающей в фоне.
function Focus($hwnd) {
    for ($i = 0; $i -lt 5 -and [W]::GetForegroundWindow() -ne $hwnd; $i++) {
        [W]::ShowWindow($hwnd, 6) | Out-Null
        Start-Sleep -Milliseconds 250
        [W]::keybd_event(0x1B, 0, 0, [UIntPtr]::Zero); [W]::keybd_event(0x1B, 0, 2, [UIntPtr]::Zero) # Esc: в песочнице иногда само открывается меню «Пуск» и забирает клавиатуру
        [W]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [W]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero) # после нажатия Alt Windows разрешает сменить активное окно
        [W]::ShowWindow($hwnd, 9) | Out-Null
        [W]::SetForegroundWindow($hwnd) | Out-Null
        Start-Sleep -Milliseconds 350
        if ([W]::GetForegroundWindow() -ne $hwnd) { # Windows не отдаёт клавиатуру по просьбе — щёлкаем по заголовку окна, как человек
            $r = [W]::Frame($hwnd)
            [W]::SetCursorPos($r.L + 160, $r.T + 14) | Out-Null
            [W]::mouse_event(2, 0, 0, 0, [UIntPtr]::Zero); [W]::mouse_event(4, 0, 0, 0, [UIntPtr]::Zero)
            Start-Sleep -Milliseconds 350
        }
    }
}
function CloseDialogs {
    foreach ($w in Get-Process NordTorrent -ErrorAction SilentlyContinue | ForEach-Object { [W]::Of($_.Id) }) {
        if ($w.Value -notlike 'NordTorrent*') { [W]::PostMessage($w.Key, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null }
    }
    Start-Sleep -Milliseconds 700
}
function Quit($exe) { $p = Start-Process $exe '--quit' -PassThru -Wait; $p.ExitCode }

try {
    $os = Get-CimInstance Win32_OperatingSystem
    Say "Система: $($os.Caption) $($os.Version), $($env:USERNAME)"
    $dev = @('C:\Program Files (x86)\Microsoft Visual Studio', 'C:\Program Files\Microsoft Visual Studio', 'C:\Qt') | Where-Object { Test-Path $_ }
    Check 'среда разработки не установлена' (-not $dev -and -not (Test-Path 'C:\Windows\System32\msvcp140.dll')) 'нет Visual Studio, Qt и библиотек Visual C++'

    # При первом запуске Windows спрашивает, пускать ли программу в сеть. Этот вопрос затемняет весь
    # экран и забирает клавиатуру, поэтому внутри песочницы отвечаем на него заранее. Вашей системы
    # это не касается.
    netsh advfirewall set allprofiles settings inboundusernotification disable | Out-Null
    foreach ($known in 'C:\portable\NordTorrent\NordTorrent.exe', "$env:LOCALAPPDATA\Programs\NordTorrent\NordTorrent.exe", 'C:\nord\test-bin\NordTorrentTest.exe', 'C:\Python\python.exe') {
        netsh advfirewall firewall add rule name="Проверка NordTorrent" dir=in action=allow enable=yes program="$known" | Out-Null
    }

    Say '1. ZIP'
    $zip = Get-ChildItem C:\nord\dist\*.zip | Select-Object -First 1
    Expand-Archive $zip.FullName C:\portable
    $exe = 'C:\portable\NordTorrent\NordTorrent.exe'
    Check 'ZIP распакован, программа на месте' (Test-Path $exe)
    Start-Process $exe
    $main = WaitWindow 'NordTorrent*'
    Check 'программа из ZIP запускается' ($null -ne $main) $(if ($main) { $main.Value })
    Start-Sleep 2
    Shot 'zip.png'
    Check 'программа завершается по команде с сохранением' ((Quit $exe) -eq 0 -and -not (Get-Process NordTorrent -ErrorAction SilentlyContinue))
    Remove-Item "$env:APPDATA\NordTorrent" -Recurse -Force -ErrorAction SilentlyContinue

    Say '2. Установка'
    $before = [W]::Assoc(20, '.torrent')
    $setup = Get-ChildItem C:\nord\dist\*-setup.exe | Select-Object -First 1
    $p = Start-Process $setup.FullName '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG=C:\results\setup.log' -PassThru -Wait
    $app = "$env:LOCALAPPDATA\Programs\NordTorrent"
    $exe = "$app\NordTorrent.exe"
    Check 'установщик отработал' ($p.ExitCode -eq 0 -and (Test-Path $exe)) $app
    $menu = "$env:APPDATA\Microsoft\Windows\Start Menu\Programs\NordTorrent.lnk"
    Check 'значки в меню «Пуск» и на рабочем столе созданы' ((Test-Path $menu) -and (Test-Path "$env:USERPROFILE\Desktop\NordTorrent.lnk"))
    Check 'автозапуск без спроса не включён' (-not (Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -ErrorAction SilentlyContinue).NordTorrent)
    $command = [W]::Assoc(1, '.torrent')
    Check 'файлы .torrent связаны с программой' ($command -like "*$exe*") $command
    Check 'magnet-ссылки связаны с программой' ([W]::Assoc(1, 'magnet') -like "*$exe*")
    $icon = [W]::Assoc(15, '.torrent')
    Check 'у файлов .torrent наш значок' ($icon -like "*NordTorrent.exe,-2" -and [W]::HasIcon($exe, -2)) $icon

    Say '3. Двойной щелчок'
    New-Item -ItemType Directory C:\files -Force | Out-Null
    & C:\Python\python.exe -X utf8 -c "import sys; sys.path.insert(0, r'C:\nord\e2e'); import pathlib; from bt import make_torrent; s = pathlib.Path(r'C:\files\Мой альбом'); s.mkdir(); [ (s / n).write_bytes(n.encode() * 90000) for n in ('01 Первая песня.mp3', '02 Вторая песня.mp3', 'обложка.jpg') ]; make_torrent(s, r'C:\files\Мой альбом.torrent', ['http://127.0.0.1:9/announce'])" 2>> "$res\errors.txt"
    Copy-Item 'C:\files\Мой альбом.torrent' "$env:USERPROFILE\Desktop\"
    Start-Sleep 3
    Shot 'desktop.png'
    Start-Process "$env:USERPROFILE\Desktop\Мой альбом.torrent"
    $add = WaitWindow 'Мой альбом*Добавить новый торрент*'
    Check 'двойной щелчок по .torrent открывает окно добавления в NordTorrent' ($null -ne $add) $(if ($add) { $add.Value })
    Start-Sleep 1
    Shot 'double-click.png'
    CloseDialogs
    Start-Process 'magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567&dn=%D0%9F%D1%80%D0%BE%D0%B2%D0%B5%D1%80%D0%BA%D0%B0'
    $magnet = WaitWindow '*Добавить новый торрент*'
    for ($i = 0; $i -lt 20 -and @(Get-Process NordTorrent).Count -gt 1; $i++) { Start-Sleep -Milliseconds 250 } # вторая копия передала ссылку и выходит
    Check 'magnet-ссылка открывается в уже запущенной программе' ($null -ne $magnet -and @(Get-Process NordTorrent).Count -eq 1)
    Start-Sleep 1
    Shot 'magnet.png'
    CloseDialogs

    Say '4. Клавиши при русской раскладке'
    $main = WaitWindow 'NordTorrent*'
    Focus $main.Key
    $ru = [W]::LoadKeyboardLayout('00000419', 1)
    [W]::PostMessage($main.Key, 0x50, [IntPtr]::Zero, $ru) | Out-Null
    Start-Sleep 1
    $layout = ([W]::GetKeyboardLayout([W]::ThreadOf($main.Key)).ToInt64() -band 0xffff)
    foreach ($case in @(@(0x55, 'Ctrl+U', '*Добавить торрент из URL*'), @(0x4E, 'Ctrl+N', '*Создать новый торрент*'), @(0x50, 'Ctrl+P', '*Настройки*'))) {
        Focus $main.Key
        [W]::Press(0x11, $case[0])
        $w = WaitWindow $case[2] 6
        if (-not $w) { Shot "keys-$($case[1]).png" }
        Check "$($case[1]) работает при русской раскладке" ($null -ne $w -and $layout -eq 0x419) $(if ($w) { $w.Value } else { 'открыты окна: ' + ((Get-Process NordTorrent | ForEach-Object { [W]::Of($_.Id) } | ForEach-Object { $_.Value }) -join '; ') + ('; раскладка {0:x}, впереди главное окно: {1}' -f $layout, ([W]::GetForegroundWindow() -eq $main.Key)) })
        CloseDialogs
    }

    Say '5. Крестик и обновление'
    $silent = '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART'
    $run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
    function Autostart { (Get-ItemProperty $run -ErrorAction SilentlyContinue).NordTorrent }
    function Windows { @(Get-Process NordTorrent -ErrorAction SilentlyContinue | ForEach-Object { [W]::Of($_.Id) } | Where-Object { $_.Value -like 'NordTorrent*' }) }
    [W]::PostMessage((WaitWindow 'NordTorrent*').Key, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    Start-Sleep 2
    Check 'крестик прячет окно, программа работает дальше' ((Windows).Count -eq 0 -and @(Get-Process NordTorrent -ErrorAction SilentlyContinue).Count -eq 1)
    Start-Process $exe
    $main = WaitWindow 'NordTorrent*'
    Check 'повторный запуск возвращает окно' ($null -ne $main)
    [W]::PostMessage($main.Key, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    Start-Sleep 2
    New-Item $run -Force -ErrorAction SilentlyContinue | Out-Null
    Set-ItemProperty $run NordTorrent "`"$exe`" --minimized"  # автозапуск включили в настройках программы
    $p = Start-Process $setup.FullName $silent -PassThru -Wait
    Check 'обновление закрыло программу, спрятанную возле часов, и заменило файлы' ($p.ExitCode -eq 0 -and -not (Get-Process NordTorrent -ErrorAction SilentlyContinue) -and (Test-Path $exe))
    Check 'автозапуск, включённый в программе, обновление сохранило' ([bool](Autostart)) (Autostart)
    $p = Start-Process $setup.FullName "$silent /TASKS=`"torrent,magnet,desktop,autostart`"" -PassThru -Wait
    $on = Autostart
    Remove-ItemProperty $run NordTorrent  # а теперь выключили
    $p = Start-Process $setup.FullName $silent -PassThru -Wait
    Check 'выключенный в программе автозапуск обновление не возвращает' ($on -and -not (Autostart)) (Autostart)

    Say '6. Обмен данными и кнопки в чистой Windows'
    $env:NORD_TEST_EXE = 'C:\nord\test-bin\NordTorrentTest.exe'
    $env:PYTHONIOENCODING = 'utf-8'
    $env:PYTHONDONTWRITEBYTECODE = '1'
    $env:NORD_TEST_MEDIA = 'C:\nord\media'
    $env:NORD_VIDEO_MAKER = 'C:\nord\test-bin\make_video.exe'
    Say "  Защитник Windows здесь: $((Get-Service WinDefend -ErrorAction SilentlyContinue).Status)"
    $suites = if (Test-Path "$res\suites.txt") { (Get-Content "$res\suites.txt") -split ',' } else { @() }
    foreach ($t in $(if ($suites) { $suites } else { @('test_transfer', 'test_tray', 'test_failures', 'test_delete', 'test_create', 'test_extras', 'test_queue', 'test_stream', 'test_player', 'test_seek', 'test_antivirus', 'test_vpn', 'test_disk', 'test_adapter') })) {
        if (-not (Test-Path "C:\nord\e2e\$t.py")) { continue }
        $env:NORD_TEST_WORK = "C:\work\$t"
        New-Item -ItemType Directory $env:NORD_TEST_WORK -Force | Out-Null
        cmd /c "C:\Python\python.exe -X utf8 -u C:\nord\e2e\$t.py > $res\$t.txt 2>&1"
        $code = $LASTEXITCODE
        $last = Get-Content "$res\$t.txt" -Encoding UTF8 -Tail 1
        Check $t ($code -eq 0) $last
    }

    Say '7. Удаление программы'
    Start-Process $exe
    $null = WaitWindow 'NordTorrent*'
    Start-Sleep 1
    $p = Start-Process "$app\unins000.exe" '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART' -PassThru -Wait
    Start-Sleep 3
    $left = @(Get-ChildItem $app -Recurse -File -ErrorAction SilentlyContinue)
    Check 'программа удалена вместе с библиотеками, даже если была запущена' ($p.ExitCode -eq 0 -and $left.Count -eq 0 -and -not (Get-Process NordTorrent -ErrorAction SilentlyContinue)) $(($left | ForEach-Object Name) -join ', ')
    $keys = @('HKCU:\Software\NordTorrent', 'HKCU:\Software\Classes\NordTorrent.torrent', 'HKCU:\Software\Classes\NordTorrent.magnet', 'HKCU:\Software\Classes\magnet') | Where-Object { Test-Path $_ }
    $after = [W]::Assoc(20, '.torrent')
    Check 'связи с .torrent и magnet убраны' (-not $keys -and $after -notlike 'NordTorrent*' -and -not (Test-Path $menu)) (@($keys) -join ', ')
    Check 'список торрентов и настройки сохранены до решения пользователя' (Test-Path "$env:APPDATA\NordTorrent\settings.json")
} catch {
    $script:failed++
    Say "ОШИБКА: $($_ | Out-String)"
}
Say $(if ($script:failed) { "ИТОГ: не прошло проверок: $script:failed" } else { 'ИТОГ: все проверки пройдены' })
Set-Content "$res\done.txt" $script:failed
Start-Sleep 3
Stop-Computer -Force
