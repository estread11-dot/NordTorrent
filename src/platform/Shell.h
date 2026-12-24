#pragma once
// Связь с Windows: ассоциации файлов, автозапуск, сон и выключение компьютера.
// Всё хранится в ветке реестра текущего пользователя, права администратора не нужны.

#include <QString>

namespace nord::shell {

// Сообщает Windows, что программа умеет открывать .torrent и magnet: добавляет её
// в «Открыть с помощью» и в «Приложения по умолчанию». Чужих записей не меняет.
bool registerAssociations(const QString &exe);

// Делает программу обработчиком: файлы .torrent получают её значок и открываются
// двойным щелчком. Если пользователь раньше сам выбрал другую программу, этот выбор
// защищён Windows и остаётся в силе — тогда isDefaultFor() вернёт false, а изменить
// его можно в параметрах системы, см. openDefaultAppsSettings().
bool makeDefault(const QString &exe, bool torrentFiles, bool magnetLinks);

// Если папку программы переименовали или перенесли, исправляет путь в своих же записях.
void repairAssociations(const QString &exe);

// Убирает все записи программы и возвращает прежние обработчики.
void unregisterAssociations();

// Кто откроет «.torrent» или «magnet» прямо сейчас.
bool isDefaultFor(const QString &extensionOrProtocol);
// Есть ли вообще программа для «.torrent» или «magnet».
bool hasHandler(const QString &extensionOrProtocol);

// Открывает страницу NordTorrent в разделе «Приложения по умолчанию».
void openDefaultAppsSettings();

void setAutostart(bool on, const QString &exe);
bool autostartEnabled();

void allowForeground(qint64 processId);

// Пока true, Windows не усыпляет компьютер сама (экран при этом гаснет как обычно).
void keepAwake(bool on);
// То же для экрана: пока идёт фильм, он не гаснет и заставка не включается.
void keepDisplayOn(bool on);

enum class PowerAction { Sleep, Shutdown };
bool perform(PowerAction action, QString *error = nullptr);

} // namespace nord::shell
