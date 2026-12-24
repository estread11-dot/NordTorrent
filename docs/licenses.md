# NordTorrent

Программа собрана из собственного исходного кода и готовых библиотек с открытыми лицензиями. Чужого кода и графики µTorrent и BitTorrent в ней нет. µTorrent и BitTorrent — товарные знаки их владельцев, NordTorrent с ними не связан.

## Библиотеки

| Библиотека | Версия | Для чего | Лицензия |
|---|---|---|---|
| libtorrent-rasterbar | 2.1.3 | обмен по протоколу BitTorrent | BSD 3-Clause |
| Qt (Core, Gui, Widgets, Network, Multimedia) | 6.11.2 | окна, сеть, плеер | LGPL 3.0 |
| FFmpeg (libavcodec, libavformat, libavutil, libswresample, libswscale) | 9.0.2 | чтение видео и звука | LGPL 2.1 или новее |
| dav1d | 1.5.4 | видео в формате AV1 | BSD 2-Clause |
| Signalsmith Stretch и DSP | 1.1.0, 1.6.2 | тон голоса при ускоренном просмотре | MIT |
| OpenSSL | 3.6.5 | шифрование, хеши | Apache 2.0 |
| Boost | 1.92 | внутри libtorrent | Boost Software License 1.0 |
| zlib | 1.3.2 | внутри Qt | zlib |
| libpng | 1.6.59 | внутри Qt | libpng |
| FreeType | 2.14.3 | внутри Qt | FreeType License |
| HarfBuzz | 14.6.0 | внутри Qt | Old MIT |
| PCRE2 | 10.49 | внутри Qt | BSD |
| Brotli | 1.2.0 | внутри Qt | MIT |
| bzip2 | 1.0.8 | внутри FreeType | bzip2 |
| md4c | 0.6.0 | внутри Qt | MIT |
| double-conversion | 3.4.0 | внутри Qt | BSD 3-Clause |
| Microsoft Visual C++ Runtime | 14.44 | среда выполнения | условия распространения Visual Studio |

Полные тексты лежат в папке `licenses` рядом с программой.

## Qt и LGPL

Qt подключена отдельными файлами `Qt6*.dll`. Вы вправе заменить их своей сборкой Qt 6.11: программа будет с ней работать. Исходный код Qt использован без изменений, его можно получить на [download.qt.io](https://download.qt.io/official_releases/qt/6.11/6.11.2/). Запрета на изучение работы программы вместе с изменённой Qt нет.

## FFmpeg и LGPL

FFmpeg подключён отдельными файлами `avcodec-63.dll`, `avformat-63.dll`, `avutil-61.dll`, `swresample-7.dll` и `swscale-10.dll`. Он собран без частей под GPL и без несвободных частей. Вы вправе заменить эти файлы своей сборкой FFmpeg 9.0. Исходный код — на [ffmpeg.org](https://ffmpeg.org/releases/ffmpeg-9.0.2.tar.xz), параметры и поправки сборки — в [vcpkg, снимок 9eec002d](https://github.com/microsoft/vcpkg/tree/9eec002df1cd109f8f104cd966a763daf9751489/ports/ffmpeg).

Форматы H.264, H.265 и AAC в некоторых странах защищены патентами. Перед широким распространением программы узнайте условия заранее.

## Собственный код

Лицензия на собственный исходный код NordTorrent пока не выбрана: права принадлежат владельцу проекта.
