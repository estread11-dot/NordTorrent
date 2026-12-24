#pragma once
#include <QString>

#include "core/Types.h"

namespace nord::fmt {

QString bytes(qint64 value);             // 1,4 ГБ
QString rate(qint64 bytesPerSec);        // 1,4 МБ/с; пусто при нуле
QString rateOrZero(qint64 bytesPerSec);  // 0 КБ/с при нуле
QString limitValue(int bytesPerSec);     // 250 КБ/с, 5 МБ/с — без лишних нулей
QString limit(int bytesPerSec);          // «без ограничения» при нуле
QString duration(qint64 seconds);        // 2 ч 15 мин; ∞ для отрицательных
QString percent(double fraction);        // 45,3 % — никогда не показывает 100 % раньше времени
QString ratio(double value);             // 1,253
QString dateTime(qint64 unixSeconds);
QString stateText(const TaskInfo &task); // «Загружается»
QString scanText(const ScanInfo &scan);  // «угроз не найдено, проверено 13.12.2026 16:20 (Microsoft Defender)»
QString priority(int value);
// plural(3, "файл", "файла", "файлов") -> «3 файла»
QString plural(qint64 n, const char *one, const char *few, const char *many);
QString pluralWord(qint64 n, const char *one, const char *few, const char *many);

} // namespace nord::fmt
