#include "core/Antivirus.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStringDecoder>

#include "core/PathGuard.h"

#include <windows.h>
#include <wscapi.h>
#include <iwscapi.h>
#include <objbase.h>
#include <shellapi.h>

namespace nord::antivirus {

QStringList testScanner;

namespace {

constexpr int kLimitMs = 3 * 60 * 60 * 1000; // очень большие торренты проверяются долго

// Консольная программа защитника. Её папка меняется с каждым обновлением и записана в реестре.
QString defenderTool()
{
    wchar_t dir[MAX_PATH];
    DWORD size = sizeof dir;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows Defender", L"InstallLocation", RRF_RT_REG_SZ, nullptr, dir, &size) == ERROR_SUCCESS) {
        const QString exe = QDir(QString::fromWCharArray(dir)).filePath(QStringLiteral("MpCmdRun.exe"));
        if (QFileInfo(exe).isFile())
            return exe;
    }
    const QString exe = qEnvironmentVariable("ProgramFiles") + QStringLiteral("/Windows Defender/MpCmdRun.exe");
    return QFileInfo(exe).isFile() ? exe : QString();
}

// Включённый антивирус по сведениям центра безопасности Windows. Пусто — не нашли.
QString activeProduct(bool *microsoft)
{
    QString name;
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    IWSCProductList *list = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(WSCProductList), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWSCProductList), reinterpret_cast<void **>(&list)))) {
        LONG count = 0;
        if (SUCCEEDED(list->Initialize(WSC_SECURITY_PROVIDER_ANTIVIRUS)) && SUCCEEDED(list->get_Count(&count)))
            for (LONG i = 0; i < count; ++i) {
                IWscProduct *p = nullptr;
                if (FAILED(list->get_Item(ULONG(i), &p)))
                    continue;
                WSC_SECURITY_PRODUCT_STATE state = WSC_SECURITY_PRODUCT_STATE_OFF;
                BSTR text = nullptr;
                if (SUCCEEDED(p->get_ProductState(&state)) && state == WSC_SECURITY_PRODUCT_STATE_ON && SUCCEEDED(p->get_ProductName(&text))) {
                    const QString found = QString::fromWCharArray(text);
                    const bool own = found.contains(QLatin1String("Defender"), Qt::CaseInsensitive);
                    if (name.isEmpty() || !own) { // сторонний антивирус важнее: защитник при нём спит
                        name = found;
                        *microsoft = own;
                    }
                }
                SysFreeString(text);
                p->Release();
            }
        list->Release();
    }
    if (com)
        CoUninitialize();
    return name;
}

QString decode(const QByteArray &data)
{
    QStringDecoder utf8(QStringConverter::Utf8);
    const QString text = utf8(data);
    if (!utf8.hasError())
        return text;
    // Кодировка консоли. CP_OEMCP не подходит: у нашей программы в манифесте своя, UTF-8.
    DWORD page = CP_UTF8;
    GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT, LOCALE_IDEFAULTCODEPAGE | LOCALE_RETURN_NUMBER, reinterpret_cast<wchar_t *>(&page), sizeof page / sizeof(wchar_t));
    QString out(MultiByteToWideChar(page, 0, data.constData(), int(data.size()), nullptr, 0), Qt::Uninitialized);
    MultiByteToWideChar(page, 0, data.constData(), int(data.size()), reinterpret_cast<wchar_t *>(out.data()), int(out.size()));
    return out;
}

// Антивирус проверяет файл, когда его открывают, и заражённый открыть не даёт.
Result onGuard(const QStringList &paths, const QString &product, const std::atomic_bool &cancel)
{
    Result r;
    r.engine = product;
    r.verdict = Result::OnGuard;
    const auto look = [&](const QString &file) {
        const HANDLE h = CreateFileW(paths::native(file).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            return;
        }
        const DWORD e = GetLastError();
        if (e == ERROR_VIRUS_INFECTED || e == ERROR_VIRUS_DELETED) {
            r.verdict = Result::Threat;
            r.threats << QDir::toNativeSeparators(file);
        }
    };
    for (const QString &path : paths) {
        if (!QFileInfo(path).isDir()) {
            look(path);
            continue;
        }
        for (const QFileInfo &f : QDir(path).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::NoSymLinks)) {
            if (cancel)
                return r;
            if (f.isDir()) {
                const Result inner = onGuard({f.filePath()}, product, cancel);
                if (inner.verdict == Result::Threat) {
                    r.verdict = Result::Threat;
                    r.threats += inner.threats;
                }
            } else {
                look(f.filePath());
            }
        }
    }
    return r;
}

} // namespace

Result readDefender(const QByteArray &output, int exitCode)
{
    static const QRegularExpression threat(QStringLiteral(R"(^\s*Threat\s*:\s*(.+?)\s*$)"), QRegularExpression::MultilineOption);
    static const QRegularExpression file(QStringLiteral(R"(^\s*(?:file|containerfile|process|webfile)\s*:\s*(.+?)\s*$)"), QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression found(QStringLiteral(R"(found (\d+) threat)"));
    static const QRegularExpression failure(QStringLiteral(R"(hr = (0x[0-9a-fA-F]+))"));
    const QString text = decode(output);
    Result r;
    r.engine = QStringLiteral("Microsoft Defender");

    // Каждая угроза описана своим куском текста: имя, затем файлы, где она найдена.
    auto it = threat.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        const qsizetype end = it.hasNext() ? it.peekNext().capturedStart() : text.size();
        QStringList files;
        auto in = file.globalMatch(text, m.capturedEnd());
        while (in.hasNext() && in.peekNext().capturedStart() < end)
            files << in.next().captured(1);
        files.removeDuplicates();
        if (files.isEmpty())
            files << QString();
        for (const QString &f : std::as_const(files))
            r.threats << (f.isEmpty() ? m.captured(1) : m.captured(1) + QStringLiteral(" — ") + f);
    }
    const auto count = found.match(text);
    if (!r.threats.isEmpty() || (count.hasMatch() && count.captured(1).toInt() > 0)) {
        r.verdict = Result::Threat;
        return r;
    }
    if (exitCode == 0) {
        r.verdict = Result::Clean;
        return r;
    }
    const auto why = failure.match(text);
    r.error = why.hasMatch() ? QStringLiteral("защитник Windows ответил кодом %1").arg(why.captured(1)) : QStringLiteral("защитник Windows не ответил");
    return r;
}

Result scan(const QStringList &paths, const std::atomic_bool &cancel)
{
    Result total;
    bool microsoft = true;
    QString product = testScanner.isEmpty() ? activeProduct(&microsoft) : QString();
    if (testScanner.size() == 2 && testScanner.first() == QLatin1String("guard")) {
        product = testScanner.last();
        microsoft = false;
    }
    if (!microsoft)
        return onGuard(paths, product, cancel);

    QStringList command = testScanner;
    if (command.isEmpty())
        command << defenderTool();
    if (command.first().isEmpty()) {
        total.error = QStringLiteral("в Windows не найден работающий антивирус");
        return total;
    }
    total.verdict = Result::Clean;
    total.engine = QStringLiteral("Microsoft Defender");
    for (const QString &path : paths) {
        QProcess p;
        p.setProcessChannelMode(QProcess::MergedChannels);
        // Собственная консоль, чтобы кодировка ответа не зависела от того, откуда запустили нас.
        p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
        // -DisableRemediation: только сообщить о находке, ничего не удалять и не лечить.
        p.start(command.first(), command.mid(1) + QStringList{QStringLiteral("-Scan"), QStringLiteral("-ScanType"), QStringLiteral("3"), QStringLiteral("-File"),
                                                              QDir::toNativeSeparators(path), QStringLiteral("-DisableRemediation")});
        QElapsedTimer timer;
        timer.start();
        while (p.state() != QProcess::NotRunning && !p.waitForFinished(200)) {
            if (p.error() == QProcess::FailedToStart)
                break;
            if (cancel || timer.elapsed() > kLimitMs) {
                p.kill();
                p.waitForFinished(2000);
                total.verdict = Result::Failed;
                total.error = cancel ? QStringLiteral("проверка прервана") : QStringLiteral("проверка заняла слишком много времени");
                return total;
            }
        }
        if (p.error() == QProcess::FailedToStart) {
            total.verdict = Result::Failed;
            total.error = QStringLiteral("защитник Windows не запустился");
            return total;
        }
        const Result r = readDefender(p.readAll(), p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1);
        if (r.verdict == Result::Threat) {
            total.verdict = Result::Threat;
            total.threats += r.threats;
        } else if (r.verdict == Result::Failed && total.verdict != Result::Threat) {
            total.verdict = Result::Failed;
            total.error = r.error;
        }
    }
    return total;
}

void openSecurityCenter() { ShellExecuteW(nullptr, L"open", L"windowsdefender://threat", nullptr, nullptr, SW_SHOWNORMAL); }

} // namespace nord::antivirus
