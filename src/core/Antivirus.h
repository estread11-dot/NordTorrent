#pragma once
// Проверка загруженного антивирусом, который уже работает в Windows. Своих баз программа не
// носит, файлы никуда не отправляет, защиту и её исключения не меняет.

#include <QString>
#include <QStringList>

#include <atomic>

namespace nord::antivirus {

struct Result {
    enum Verdict {
        Clean,   // проверено, угроз нет
        Threat,  // найдена угроза
        OnGuard, // проверить по команде нельзя: другой антивирус следит за файлами сам и их не заблокировал
        Failed,  // проверить не удалось
    };
    Verdict verdict = Failed;
    QString engine;      // «Microsoft Defender»
    QStringList threats; // «Trojan:Win32/Имя — C:\папка\файл»
    QString error;
};

// Проверяет файлы и папки. Может занять минуты, поэтому вызывается из рабочего потока.
// Найденное не удаляется и не лечится: решает пользователь.
Result scan(const QStringList &paths, const std::atomic_bool &cancel);

// Разбирает ответ MpCmdRun.exe -Scan -DisableRemediation.
Result readDefender(const QByteArray &output, int exitCode);

// Открыть «Безопасность Windows».
void openSecurityCenter();

// Для проверок: программа и её первые аргументы вместо MpCmdRun.exe либо «guard» и название,
// если нужно изобразить сторонний антивирус.
extern QStringList testScanner;

} // namespace nord::antivirus
