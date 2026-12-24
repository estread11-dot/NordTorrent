#pragma once
#include <QByteArray>
#include <QString>

#include <functional>

namespace nord {

// Запись, которая переживает сбой питания: новые данные сначала полностью
// попадают на диск во временный файл и лишь затем заменяют старые.
// Предыдущая версия остаётся рядом с расширением .bak.
bool atomicWrite(const QString &path, const QByteArray &data, QString *error = nullptr);

// Читает файл; если он отсутствует или validator его отверг, берёт .bak.
// usedBackup сообщает, что основная копия была повреждена.
QByteArray readWithBackup(const QString &path, const std::function<bool(const QByteArray &)> &validator,
                          bool *usedBackup = nullptr);

void removeWithBackup(const QString &path);

} // namespace nord
