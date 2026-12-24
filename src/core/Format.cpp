#include "core/Format.h"

#include <QRegularExpression>
#include <QDateTime>
#include <QLocale>

#include <cmath>

namespace nord::fmt {

static QLocale ru() { return QLocale(QLocale::Russian, QLocale::Russia); }

static QString scaled(double value, const char *const *units, int unitCount)
{
    int unit = 0;
    while (value >= 1024.0 && unit < unitCount - 1) {
        value /= 1024.0;
        ++unit;
    }
    // Не допускаем «1024 КБ» из-за округления.
    if (std::round(value) >= 1024.0 && unit < unitCount - 1) {
        value /= 1024.0;
        ++unit;
    }
    int digits = 0;
    if (unit > 0)
        digits = value < 10 ? 2 : (value < 100 ? 1 : 0);
    return ru().toString(value, 'f', digits) + QChar(0x00A0) + QString::fromUtf8(units[unit]);
}

QString bytes(qint64 value)
{
    static const char *units[] = {"Б", "КБ", "МБ", "ГБ", "ТБ", "ПБ"};
    if (value < 0)
        return QStringLiteral("—");
    return scaled(double(value), units, 6);
}

QString rateOrZero(qint64 bytesPerSec)
{
    static const char *units[] = {"КБ/с", "МБ/с", "ГБ/с"};
    const double kb = std::max<qint64>(0, bytesPerSec) / 1024.0;
    if (kb < 0.05)
        return QStringLiteral("0 КБ/с");
    if (kb < 1000.0)
        return ru().toString(kb, 'f', kb < 100 ? 1 : 0) + QStringLiteral(" КБ/с");
    return scaled(kb, units, 3);
}

QString rate(qint64 bytesPerSec)
{
    return bytesPerSec < 52 ? QString() : rateOrZero(bytesPerSec);
}

QString limitValue(int bytesPerSec)
{
    static const QRegularExpression zeros(QStringLiteral("(,\\d*?)0+(?=\\s)"));
    return rateOrZero(bytesPerSec).replace(zeros, QStringLiteral("\\1")).remove(QRegularExpression(QStringLiteral(",(?=\\s)")));
}

QString limit(int bytesPerSec)
{
    return bytesPerSec > 0 ? limitValue(bytesPerSec) : QStringLiteral("без ограничения");
}

QString duration(qint64 s)
{
    if (s < 0 || s > 8640000LL * 10)
        return QStringLiteral("∞");
    const qint64 d = s / 86400, h = s / 3600 % 24, m = s / 60 % 60, sec = s % 60;
    const QChar nb(0x00A0);
    auto part = [&](qint64 v, const char *u) { return QString::number(v) + nb + QString::fromUtf8(u); };
    if (d > 0)
        return part(d, "д") + (h ? QStringLiteral(" ") + part(h, "ч") : QString());
    if (h > 0)
        return part(h, "ч") + (m ? QStringLiteral(" ") + part(m, "мин") : QString());
    if (m > 0)
        return part(m, "мин") + (sec ? QStringLiteral(" ") + part(sec, "с") : QString());
    return part(sec, "с");
}

QString percent(double f)
{
    if (f >= 1.0)
        return QStringLiteral("100 %");
    if (f <= 0.0)
        return QStringLiteral("0 %");
    const double p = std::floor(f * 1000.0) / 10.0; // округляем вниз
    return ru().toString(p, 'f', 1) + QStringLiteral(" %");
}

QString ratio(double v)
{
    if (v < 0 || std::isnan(v))
        return QStringLiteral("—");
    if (std::isinf(v))
        return QStringLiteral("∞");
    return ru().toString(v, 'f', v < 100 ? 3 : 1);
}

QString dateTime(qint64 s)
{
    if (s <= 0)
        return QStringLiteral("—");
    return QDateTime::fromSecsSinceEpoch(s).toString(QStringLiteral("dd.MM.yyyy HH:mm"));
}

QString stateText(const TaskInfo &t)
{
    if (!t.hold.isEmpty() && (t.state == TaskState::QueuedDownload || t.state == TaskState::QueuedSeed))
        return t.hold;
    QString s;
    switch (t.state) {
    case TaskState::CheckQueued: s = QStringLiteral("Ждёт проверки"); break;
    case TaskState::Checking: s = QStringLiteral("Проверка"); break;
    case TaskState::Downloading: s = QStringLiteral("Загрузка"); break;
    case TaskState::Stalled: s = QStringLiteral("Ждёт источников"); break;
    case TaskState::QueuedDownload: s = QStringLiteral("В очереди"); break;
    case TaskState::Seeding: s = QStringLiteral("Раздаётся"); break;
    case TaskState::QueuedSeed: s = QStringLiteral("В очереди на раздачу"); break;
    case TaskState::Paused: s = QStringLiteral("Приостановлен"); break;
    case TaskState::Stopped: s = t.complete ? QStringLiteral("Завершён") : QStringLiteral("Остановлен"); break;
    case TaskState::Moving: s = QStringLiteral("Перенос данных"); break;
    case TaskState::NoSpace: s = QStringLiteral("Нет места на диске"); break;
    case TaskState::Missing: s = QStringLiteral("Папка недоступна"); break;
    case TaskState::Error: s = t.error == ErrorKind::Threat ? QStringLiteral("Найдена угроза") : QStringLiteral("Ошибка"); break;
    }
    // Как в привычных клиентах: [П] — принудительно, вне очереди.
    if (t.forced && (t.state == TaskState::Downloading || t.state == TaskState::Stalled || t.state == TaskState::Seeding))
        s.prepend(QStringLiteral("[П] "));
    return s;
}

QString scanText(const ScanInfo &s)
{
    const QString when = QStringLiteral(", проверено %1 (%2)").arg(dateTime(s.at), s.engine);
    switch (s.state) {
    case ScanInfo::Running: return QStringLiteral("файлы проверяются…");
    case ScanInfo::Clean: return QStringLiteral("угроз не найдено") + when;
    case ScanInfo::Threat: return QStringLiteral("найдена угроза: ") + s.text + when;
    case ScanInfo::OnGuard: return QStringLiteral("файлы проверяет сам %1, ни один не заблокирован").arg(s.engine);
    case ScanInfo::Failed: return QStringLiteral("проверить не удалось: %1").arg(s.text);
    default: return QStringLiteral("файлы ещё не проверялись");
    }
}

QString priority(int v)
{
    if (v <= 0) return QStringLiteral("пропустить");
    if (v < PrioNormal) return QStringLiteral("низкий");
    if (v == PrioNormal) return QStringLiteral("нормальный");
    return QStringLiteral("высокий");
}

QString pluralWord(qint64 n, const char *one, const char *few, const char *many)
{
    const qint64 a = std::abs(n) % 100, b = a % 10;
    const char *w = many;
    if (a < 11 || a > 14) {
        if (b == 1) w = one;
        else if (b >= 2 && b <= 4) w = few;
    }
    return QString::fromUtf8(w);
}

QString plural(qint64 n, const char *one, const char *few, const char *many)
{
    return ru().toString(n) + QChar(0x00A0) + pluralWord(n, one, few, many);
}

} // namespace nord::fmt
