#include "core/PathGuard.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QThread>

#include <windows.h>
#include <winioctl.h>

namespace nord::paths {

namespace {

class Handle {
public:
    explicit Handle(HANDLE h) : m_h(h) {}
    ~Handle() { if (m_h != INVALID_HANDLE_VALUE) CloseHandle(m_h); }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    explicit operator bool() const { return m_h != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return m_h; }
private:
    HANDLE m_h;
};

// Настоящее расположение существующего файла или папки; пусто при ошибке.
QString finalPath(const QString &path)
{
    Handle h(CreateFileW(native(path).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (!h)
        return {};
    std::wstring buf(512, L'\0');
    DWORD n = GetFinalPathNameByHandleW(h.get(), buf.data(), DWORD(buf.size()), FILE_NAME_NORMALIZED);
    if (n >= buf.size()) {
        buf.resize(n + 1);
        n = GetFinalPathNameByHandleW(h.get(), buf.data(), DWORD(buf.size()), FILE_NAME_NORMALIZED);
    }
    if (n == 0 || n >= buf.size())
        return {};
    return QString::fromWCharArray(buf.data(), int(n));
}

enum class LinkKind { NotLink, Link, Unreadable };

// Ссылки и точки соединения подменяют расположение. Прочие точки повторного
// анализа (облачные файлы, дедупликация) имени не подменяют и безопасны.
LinkKind linkKind(const QString &path)
{
    Handle h(CreateFileW(native(path).c_str(), FILE_READ_ATTRIBUTES,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!h)
        return LinkKind::Unreadable;
    FILE_ATTRIBUTE_TAG_INFO info{};
    if (!GetFileInformationByHandleEx(h.get(), FileAttributeTagInfo, &info, sizeof info))
        return LinkKind::Unreadable;
    if (!(info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return LinkKind::NotLink;
    return IsReparseTagNameSurrogate(info.ReparseTag) ? LinkKind::Link : LinkKind::NotLink;
}

// Запоминает уже проверенные папки: у торрента тысячи файлов, а папок мало.
class Checker {
public:
    explicit Checker(const QString &root) : m_root(QDir::cleanPath(QDir::fromNativeSeparators(root))) {}

    Verdict check(const QString &rel, QString *culprit)
    {
        QString why;
        if (!isSafeRelative(rel, &why)) {
            if (culprit) *culprit = rel;
            return Verdict::BadPath;
        }
        const QStringList parts = QDir::fromNativeSeparators(rel).split(QLatin1Char('/'), Qt::SkipEmptyParts);
        QString path = m_root;
        for (int i = 0; i < parts.size(); ++i) {
            path += QLatin1Char('/') + parts.at(i);
            const bool last = i + 1 == parts.size();
            if (!last && m_good.contains(path))
                continue;
            const DWORD attr = GetFileAttributesW(native(path).c_str());
            if (attr == INVALID_FILE_ATTRIBUTES) {
                const DWORD err = GetLastError();
                if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
                    return Verdict::Ok; // дальше ещё ничего нет
                // Нет доступа: запись туда и так не пройдёт, но подстрахуемся.
                if (culprit) *culprit = path;
                return Verdict::LeadsOutside;
            }
            if ((attr & FILE_ATTRIBUTE_REPARSE_POINT) && !linkStaysInside(path)) {
                if (culprit) *culprit = path;
                return Verdict::LeadsOutside;
            }
            if (!last)
                m_good.insert(path);
        }
        return Verdict::Ok;
    }

private:
    bool linkStaysInside(const QString &path)
    {
        switch (linkKind(path)) {
        case LinkKind::NotLink: return true;
        case LinkKind::Unreadable: return false;
        case LinkKind::Link: break;
        }
        if (m_rootFinal.isEmpty())
            m_rootFinal = finalPath(m_root);
        const QString target = finalPath(path);
        if (m_rootFinal.isEmpty() || target.isEmpty())
            return false;
        QString prefix = m_rootFinal;
        if (!prefix.endsWith(QLatin1Char('\\')))
            prefix += QLatin1Char('\\');
        return target.startsWith(prefix, Qt::CaseInsensitive);
    }

    QString m_root;
    QString m_rootFinal;
    QSet<QString> m_good;
};

bool isDeviceName(QString name)
{
    const int dot = int(name.indexOf(QLatin1Char('.')));
    if (dot >= 0)
        name.truncate(dot);
    name = name.trimmed().toUpper();
    static const QSet<QString> fixed = {QStringLiteral("CON"), QStringLiteral("PRN"), QStringLiteral("AUX"),
                                        QStringLiteral("NUL"), QStringLiteral("CONIN$"), QStringLiteral("CONOUT$")};
    if (fixed.contains(name))
        return true;
    return name.size() == 4 && (name.startsWith(QLatin1String("COM")) || name.startsWith(QLatin1String("LPT")))
           && (name.at(3).isDigit() || QStringLiteral("\u00B9\u00B2\u00B3").contains(name.at(3)));
}

} // namespace

std::wstring native(const QString &path)
{
    QString p = QDir::toNativeSeparators(path);
    if (p.startsWith(QLatin1String("\\\\?\\")) || p.startsWith(QLatin1String("\\\\.\\")))
        return p.toStdWString();
    p = QDir::toNativeSeparators(QDir::cleanPath(QDir::fromNativeSeparators(p)));
    if (p.startsWith(QLatin1String("\\\\")))
        return (QStringLiteral("\\\\?\\UNC\\") + p.mid(2)).toStdWString();
    if (p.size() == 2 && p.at(1) == QLatin1Char(':'))
        p += QLatin1Char('\\');
    return (QStringLiteral("\\\\?\\") + p).toStdWString();
}

QString key(const QString &path)
{
    return QDir::cleanPath(QDir::fromNativeSeparators(path)).toCaseFolded();
}

QString resolvedDirKey(const QString &dir)
{
    QString f = finalPath(dir);
    if (f.isEmpty())
        return key(dir);
    if (f.startsWith(QLatin1String("\\\\?\\UNC\\")))
        f = QStringLiteral("\\\\") + f.mid(8);
    else if (f.startsWith(QLatin1String("\\\\?\\")))
        f = f.mid(4);
    return key(f);
}

bool isSafeRelative(const QString &rel, QString *why)
{
    auto fail = [&](const char *t) {
        if (why) *why = QString::fromUtf8(t);
        return false;
    };
    const QString p = QDir::fromNativeSeparators(rel);
    if (p.isEmpty())
        return fail("пустой путь");
    if (p.startsWith(QLatin1Char('/')) || (p.size() > 1 && p.at(1) == QLatin1Char(':')))
        return fail("абсолютный путь");
    const QStringList parts = p.split(QLatin1Char('/'));
    for (const QString &part : parts) {
        if (part.isEmpty())
            return fail("пустое имя папки");
        if (part == QLatin1String(".") || part == QLatin1String(".."))
            return fail("переход в другую папку");
        if (part.endsWith(QLatin1Char('.')) || part.endsWith(QLatin1Char(' ')))
            return fail("имя оканчивается точкой или пробелом");
        for (const QChar c : part) {
            if (c.unicode() < 32 || QStringLiteral("<>:\"|?*").contains(c))
                return fail("недопустимый знак в имени");
        }
        if (isDeviceName(part))
            return fail("зарезервированное имя устройства");
    }
    return true;
}

Verdict check(const QString &root, const QString &rel, QString *culprit)
{
    return Checker(root).check(rel, culprit);
}

Verdict checkAll(const QString &root, const QStringList &rels, QString *culprit)
{
    Checker checker(root);
    for (const QString &rel : rels) {
        const Verdict v = checker.check(rel, culprit);
        if (v != Verdict::Ok)
            return v;
    }
    return Verdict::Ok;
}

bool isReparsePoint(const QString &path)
{
    const DWORD attr = GetFileAttributesW(native(path).c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT)
           && linkKind(path) != LinkKind::NotLink;
}

bool removeFile(const QString &root, const QString &rel, bool toTrash, int waitMs, QString *error)
{
    const QString full = QDir::cleanPath(QDir::fromNativeSeparators(root)) + QLatin1Char('/') + rel;
    QElapsedTimer timer;
    timer.start();
    for (;;) {
        // Проверяем непосредственно перед каждой попыткой.
        if (check(root, rel) != Verdict::Ok) {
            if (error) *error = QStringLiteral("путь ведёт за пределы папки задачи");
            return false;
        }
        const std::wstring wide = native(full);
        const DWORD attr = GetFileAttributesW(wide.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES)
            return true; // уже нет
        if (attr & FILE_ATTRIBUTE_DIRECTORY) {
            if (error) *error = QStringLiteral("на месте файла находится папка");
            return false;
        }

        // Пробный захват на удаление: узнаём, не занят ли файл, не трогая его.
        DWORD err = ERROR_SUCCESS;
        {
            Handle probe(CreateFileW(wide.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            if (!probe)
                err = GetLastError();
        }
        if (err == ERROR_SUCCESS) {
            if (toTrash) {
                if (QFile::moveToTrash(full))
                    return true;
                if (error) *error = QStringLiteral("не удалось переместить в корзину");
                return false;
            }
            if (attr & FILE_ATTRIBUTE_READONLY)
                SetFileAttributesW(wide.c_str(), attr & ~FILE_ATTRIBUTE_READONLY);
            if (DeleteFileW(wide.c_str()))
                return true;
            err = GetLastError();
        }
        if ((err != ERROR_SHARING_VIOLATION && err != ERROR_LOCK_VIOLATION) || timer.elapsed() > waitMs) {
            if (error) *error = systemMessage(err);
            return false;
        }
        QThread::msleep(100);
    }
}

bool removeEmptyDir(const QString &root, const QString &rel)
{
    if (check(root, rel) != Verdict::Ok)
        return false;
    const QString full = QDir::cleanPath(QDir::fromNativeSeparators(root)) + QLatin1Char('/') + rel;
    if (isReparsePoint(full))
        return false;
    return RemoveDirectoryW(native(full).c_str()) != 0; // непустую папку система не удалит
}

QString systemMessage(unsigned long code)
{
    wchar_t *buf = nullptr;
    const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                   nullptr, code, 0, reinterpret_cast<wchar_t *>(&buf), 0, nullptr);
    QString text = n ? QString::fromWCharArray(buf, int(n)).trimmed() : QString();
    LocalFree(buf);
    if (text.isEmpty())
        text = QStringLiteral("ошибка Windows %1").arg(code);
    return text;
}

} // namespace nord::paths
