#include "core/Redact.h"

#include <QRegularExpression>
#include <QUrl>

namespace nord {

QString redactTracker(const QString &url)
{
    const QUrl u(url.trimmed());
    if (!u.isValid() || u.host().isEmpty())
        return QStringLiteral("(адрес скрыт)");
    QString out = u.scheme() + QStringLiteral("://") + u.host();
    if (u.port() > 0)
        out += QLatin1Char(':') + QString::number(u.port());
    const QString path = u.path();
    const bool plain = (path.isEmpty() || path == QLatin1String("/") || path == QLatin1String("/announce"))
                       && !u.hasQuery() && u.userInfo().isEmpty();
    return plain ? out + path : out + QStringLiteral("/…");
}

QString redactUrls(const QString &text)
{
    static const QRegularExpression url(QStringLiteral("\\b(?:https?|udp|wss?)://[^\\s\"'<>]+"),
                                        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression keyValue(
        QStringLiteral("\\b(passkey|authkey|torrent_pass|auth|key|token|secret|pid|uk)\\s*[=:]\\s*[^\\s&;,]+"),
        QRegularExpression::CaseInsensitiveOption);

    QString out;
    qsizetype last = 0;
    auto it = url.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        out += QStringView(text).mid(last, m.capturedStart() - last);
        out += redactTracker(m.captured());
        last = m.capturedEnd();
    }
    out += QStringView(text).mid(last);
    out.replace(keyValue, QStringLiteral("\\1=…"));
    return out;
}

QString redactServerText(const QString &text)
{
    static const QRegularExpression longToken(QStringLiteral("\\b[A-Za-z0-9_\\-]{20,}\\b"));
    QString out = redactUrls(text).left(300);
    out.replace(longToken, QStringLiteral("…"));
    return out;
}

} // namespace nord
