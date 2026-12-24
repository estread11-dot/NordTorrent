# Сборка из исходников

## Что нужно

- Windows 10 или 11 x64, около 15 ГБ свободного места
- Visual Studio 2022 или Build Tools 2022 с компонентом «Разработка классических приложений на C++»
- CMake 3.28 или новее, Git
- [Inno Setup 6](https://jrsoftware.org/isdl.php) — только для установщика

Версии зафиксированы: libtorrent 2.1.3, Qt 6.11.2, FFmpeg 9.0.2, OpenSSL 3.6.5, Boost 1.92. Их задают `vcpkg.json` (снимок vcpkg `9eec002d`) и папка `cmake/ports`.

## Команды

Выполняйте в «x64 Native Tools Command Prompt for VS 2022», в папке проекта.

Библиотеки (один раз, 30–60 минут):

```bat
git clone https://github.com/microsoft/vcpkg .deps\vcpkg
git -C .deps\vcpkg checkout 9eec002df1cd109f8f104cd966a763daf9751489
.deps\vcpkg\bootstrap-vcpkg.bat -disableMetrics
.deps\vcpkg\vcpkg.exe install --triplet x64-windows-nord --host-triplet x64-windows-nord --x-install-root=.deps\installed --disable-metrics
```

Программа:

```bat
cmake --preset release
cmake --build build
build\bin\NordTorrent.exe
```

ZIP и установщик в папке `dist`:

```bat
powershell -ExecutionPolicy Bypass -File packaging\pack.ps1
```

## Проверки

Нужен Python 3.11 или новее. Каждый сценарий запускает несколько копий программы с отдельными профилями и локальный трекер. Ваш профиль и ваши файлы не затрагиваются.

```bat
python tests\e2e\test_transfer.py
python tests\e2e\test_failures.py
python tests\e2e\test_delete.py
python tests\e2e\test_queue.py
python tests\e2e\test_create.py
python tests\e2e\test_extras.py
python tests\e2e\test_stream.py
python tests\e2e\test_player.py
python tests\e2e\test_seek.py
python tests\e2e\test_tray.py
python tests\e2e\test_antivirus.py
python tests\e2e\test_vpn.py
```

Если программа во время проверки зависнет, сценарий закроет её и запишет в свою рабочую папку `зависла ….txt` — на чём стоял каждый поток.

Ролики для проверки плеера делает `build\bin\make_video.exe`. H.264, H.265 и AV1 он записывает средствами Windows и видеокарты; чего компьютер не умеет, то проверка пропустит.

Проверка в чистой Windows (нужен компонент «Песочница Windows»):

```bat
powershell -ExecutionPolicy Bypass -File packaging\sandbox\run.ps1
```
