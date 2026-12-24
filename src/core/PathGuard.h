#pragma once
// Защита файлов пользователя: запись и удаление не должны выходить за пределы
// выбранной папки, даже если внутри неё лежат ссылки или точки соединения.

#include <QString>
#include <QStringList>

namespace nord::paths {

// Путь в виде \\?\C:\..., пригодный для функций Windows при любой длине.
std::wstring native(const QString &path);

// Ключ для сравнения путей: абсолютный, без «..», без учёта регистра.
QString key(const QString &path);

// То же, но папка раскрывается до настоящего расположения (subst, ссылки, короткие имена).
QString resolvedDirKey(const QString &dir);

// Относительный путь из торрента безопасен сам по себе: не абсолютный, без «..»,
// без имён устройств и альтернативных потоков.
bool isSafeRelative(const QString &rel, QString *why = nullptr);

enum class Verdict {
    Ok,
    BadPath,    // путь сам по себе опасен
    LeadsOutside, // ссылка или точка соединения уводит из папки
};

// Проверяет все существующие звенья пути rel внутри root.
Verdict check(const QString &root, const QString &rel, QString *culprit = nullptr);

// Проверка сразу всех файлов задачи; общие папки проверяются один раз.
Verdict checkAll(const QString &root, const QStringList &rels, QString *culprit = nullptr);

bool isReparsePoint(const QString &path);

// Удаляет один файл после повторной проверки пути. Занятый файл ждёт до waitMs.
bool removeFile(const QString &root, const QString &rel, bool toTrash, int waitMs, QString *error);

// Удаляет папку, только если она пуста и не является ссылкой.
bool removeEmptyDir(const QString &root, const QString &rel);

// Текст системной ошибки на языке Windows.
QString systemMessage(unsigned long code);

} // namespace nord::paths
