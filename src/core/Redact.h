#pragma once
#include <QString>

namespace nord {

// Адреса закрытых трекеров содержат личный ключ. В журнал попадает только
// протокол, имя сервера и порт.
QString redactTracker(const QString &url);

// Заменяет в тексте адреса их безопасной формой и убирает пары «ключ=значение».
QString redactUrls(const QString &text);

// То же для текста, присланного трекером: дополнительно убирает длинные
// последовательности, похожие на ключ, и ограничивает длину.
QString redactServerText(const QString &text);

} // namespace nord
