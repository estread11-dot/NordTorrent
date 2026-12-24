#include "platform/Shell.h"

#include <QDesktopServices>
#include <QDir>
#include <QUrl>

#include <windows.h>
#include <powrprof.h>
#include <shlobj.h>
#include <shlwapi.h>

namespace nord::shell {

namespace {

constexpr auto kFileId = L"NordTorrent.torrent";
constexpr auto kMagnetId = L"NordTorrent.magnet";
const std::wstring kClasses = L"Software\\Classes\\";
const std::wstring kOwn = L"Software\\NordTorrent";
const std::wstring kCapabilities = kOwn + L"\\Capabilities";
const std::wstring kBackup = kOwn + L"\\Previous"; // кто открывал .torrent и magnet до нас
constexpr auto kRun = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

bool put(const std::wstring &key, const wchar_t *name, const std::wstring &value)
{
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(), DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

std::wstring get(const std::wstring &key, const wchar_t *name, bool *exists = nullptr)
{
    wchar_t buf[2048];
    DWORD size = sizeof buf;
    const bool ok = RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, nullptr, buf, &size) == ERROR_SUCCESS;
    if (exists)
        *exists = ok;
    return ok ? std::wstring(buf) : std::wstring();
}

std::wstring nativeExe(const QString &exe) { return QDir::toNativeSeparators(exe).toStdWString(); }
std::wstring commandFor(const QString &exe) { return L"\"" + nativeExe(exe) + L"\" \"%1\""; }

// Запоминает прежнее значение один раз, чтобы вернуть его при удалении программы.
void remember(const wchar_t *what, const std::wstring &key)
{
    bool known = false, had = false;
    get(kBackup, what, &known);
    if (known)
        return;
    const std::wstring old = get(key, nullptr, &had);
    put(kBackup, what, had ? old : L"");
}

std::wstring ownCommand(const wchar_t *id) { return get(kClasses + id + L"\\shell\\open\\command", nullptr); }

// Есть ли ещё программа, на которую указывает команда вида "путь" "%1".
bool alive(const std::wstring &command)
{
    const size_t end = command.size() > 1 && command[0] == L'"' ? command.find(L'"', 1) : std::wstring::npos;
    return end != std::wstring::npos && GetFileAttributesW(command.substr(1, end - 1).c_str()) != INVALID_FILE_ATTRIBUTES;
}

void notifyExplorer() { SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr); }

void describeMagnet(const std::wstring &key, const QString &exe, bool *ok)
{
    *ok &= put(key, nullptr, L"URL:Magnet-ссылка");
    *ok &= put(key, L"URL Protocol", L"");
    *ok &= put(key + L"\\DefaultIcon", nullptr, nativeExe(exe) + L",0");
    *ok &= put(key + L"\\shell\\open\\command", nullptr, commandFor(exe));
}

} // namespace

bool registerAssociations(const QString &exe)
{
    const std::wstring path = nativeExe(exe);
    const std::wstring file = kClasses + kFileId;

    bool ok = put(file, nullptr, L"Торрент-файл");
    ok &= put(file, L"FriendlyTypeName", L"Торрент-файл");
    ok &= put(file + L"\\DefaultIcon", nullptr, path + L",-2"); // второй значок в .exe — «лист» для файлов
    ok &= put(file + L"\\shell\\open", L"FriendlyAppName", L"NordTorrent");
    ok &= put(file + L"\\shell\\open\\command", nullptr, commandFor(exe));
    describeMagnet(kClasses + kMagnetId, exe, &ok);

    ok &= put(kClasses + L".torrent\\OpenWithProgids", kFileId, L"");

    ok &= put(kCapabilities, L"ApplicationName", L"NordTorrent");
    ok &= put(kCapabilities, L"ApplicationDescription", L"Загрузка и раздача файлов по протоколу BitTorrent");
    ok &= put(kCapabilities, L"ApplicationIcon", path + L",0");
    ok &= put(kCapabilities + L"\\FileAssociations", L".torrent", kFileId);
    ok &= put(kCapabilities + L"\\URLAssociations", L"magnet", kMagnetId);
    ok &= put(L"Software\\RegisteredApplications", L"NordTorrent", kCapabilities);
    notifyExplorer();
    return ok;
}

bool makeDefault(const QString &exe, bool torrentFiles, bool magnetLinks)
{
    bool ok = registerAssociations(exe);
    if (torrentFiles) {
        const std::wstring ext = kClasses + L".torrent";
        remember(L".torrent", ext);
        ok &= put(ext, nullptr, kFileId);
        ok &= put(ext, L"Content Type", L"application/x-bittorrent");
    }
    if (magnetLinks) {
        const std::wstring key = kClasses + L"magnet";
        remember(L"magnet", key + L"\\shell\\open\\command");
        remember(L"magnet.icon", key + L"\\DefaultIcon");
        describeMagnet(key, exe, &ok);
    }
    notifyExplorer();
    return ok;
}

void repairAssociations(const QString &exe)
{
    const std::wstring old = ownCommand(kFileId), run = get(kRun, L"NordTorrent");
    if (!run.empty() && !alive(run))
        setAutostart(true, exe);
    if (old.empty() || alive(old))
        return;
    const bool magnet = get(kClasses + L"magnet\\shell\\open\\command", nullptr) == ownCommand(kMagnetId);
    registerAssociations(exe);
    if (bool ok = true; magnet)
        describeMagnet(kClasses + L"magnet", exe, &ok);
}

void unregisterAssociations()
{
    // Возвращаем прежние обработчики, только если сейчас там всё ещё мы.
    const std::wstring ext = kClasses + L".torrent";
    bool saved = false;
    if (get(ext, nullptr) == kFileId) {
        const std::wstring old = get(kBackup, L".torrent", &saved);
        if (saved && !old.empty())
            put(ext, nullptr, old);
        else
            RegDeleteKeyValueW(HKEY_CURRENT_USER, ext.c_str(), nullptr);
    }
    const std::wstring magnet = kClasses + L"magnet";
    if (get(magnet + L"\\shell\\open\\command", nullptr) == ownCommand(kMagnetId)
        && !get(magnet + L"\\shell\\open\\command", nullptr).empty()) {
        const std::wstring old = get(kBackup, L"magnet", &saved);
        if (saved && !old.empty()) {
            put(magnet + L"\\shell\\open\\command", nullptr, old);
            put(magnet + L"\\DefaultIcon", nullptr, get(kBackup, L"magnet.icon"));
        } else {
            RegDeleteTreeW(HKEY_CURRENT_USER, magnet.c_str());
        }
    }

    RegDeleteTreeW(HKEY_CURRENT_USER, (kClasses + kFileId).c_str());
    RegDeleteTreeW(HKEY_CURRENT_USER, (kClasses + kMagnetId).c_str());
    RegDeleteKeyValueW(HKEY_CURRENT_USER, (ext + L"\\OpenWithProgids").c_str(), kFileId);
    RegDeleteTreeW(HKEY_CURRENT_USER, kOwn.c_str());
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\RegisteredApplications", L"NordTorrent");
    notifyExplorer();
}

bool isDefaultFor(const QString &what)
{
    // Спрашиваем у Windows итог: она учитывает и выбор пользователя в параметрах.
    const std::wstring w = what.toStdWString();
    wchar_t buf[2048];
    DWORD size = 2048;
    if (AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_PROGID, w.c_str(), nullptr, buf, &size) == S_OK)
        for (const wchar_t *id : {kFileId, kMagnetId})
            if (std::wstring(buf) == id)
                return alive(ownCommand(id));
    size = 2048;
    if (AssocQueryStringW(ASSOCF_NOTRUNCATE, ASSOCSTR_COMMAND, w.c_str(), L"open", buf, &size) != S_OK)
        return false;
    const std::wstring ours = ownCommand(kFileId);
    return alive(ours) && _wcsicmp(buf, ours.c_str()) == 0;
}

bool hasHandler(const QString &what)
{
    constexpr ASSOCF ignoreUnknown = 0x400; // не считать ответом окно «Как открыть этот файл?»
    wchar_t buf[2048];
    DWORD size = 2048;
    return AssocQueryStringW(ASSOCF_NOTRUNCATE | ignoreUnknown, ASSOCSTR_COMMAND, what.toStdWString().c_str(), L"open", buf, &size) == S_OK;
}

void openDefaultAppsSettings() { QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:defaultapps?registeredAppUser=NordTorrent"))); }

void setAutostart(bool on, const QString &exe)
{
    if (on)
        put(kRun, L"NordTorrent", L"\"" + nativeExe(exe) + L"\" --minimized");
    else
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kRun, L"NordTorrent");
}

bool autostartEnabled() { return !get(kRun, L"NordTorrent").empty(); }

void allowForeground(qint64 pid) { AllowSetForegroundWindow(DWORD(pid)); }

// Windows помнит только последнее требование потока, поэтому оба желания складываем сами.
static void require(EXECUTION_STATE what, bool on)
{
    static EXECUTION_STATE wanted = 0;
    const EXECUTION_STATE now = on ? wanted | what : wanted & ~what;
    if (now != wanted)
        SetThreadExecutionState(ES_CONTINUOUS | (wanted = now));
}

void keepAwake(bool on) { require(ES_SYSTEM_REQUIRED, on); }
void keepDisplayOn(bool on) { require(ES_DISPLAY_REQUIRED, on); }

bool perform(PowerAction action, QString *error)
{
    const auto fail = [error] {
        if (error)
            *error = QString::number(GetLastError());
        return false;
    };
    if (action == PowerAction::Sleep)
        return SetSuspendState(FALSE, FALSE, FALSE) ? true : fail();

    // Выключать компьютер может и обычный пользователь, но право надо включить явно.
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
        return fail();
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid);
    AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr);
    CloseHandle(token);
    // Без принудительного закрытия: чужие несохранённые документы не пропадут.
    return ExitWindowsEx(EWX_POWEROFF, SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_FLAG_PLANNED) ? true : fail();
}

} // namespace nord::shell
