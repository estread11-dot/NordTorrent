#include "core/TorrentMeta.h"

#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include "core/LtBridge.h"
#include "core/Media.h"
#include "core/PathGuard.h"

#pragma warning(push, 0)
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#pragma warning(pop)

namespace nord {

QString safeFileName(const QString &name)
{
    QString why;
    if (paths::isSafeRelative(name, &why))
        return name;
    QString out = name;
    static const QRegularExpression bad(QStringLiteral("[\\x00-\\x1f<>:\"/\\\\|?*]"));
    out.replace(bad, QStringLiteral("_"));
    while (out.endsWith(QLatin1Char('.')) || out.endsWith(QLatin1Char(' ')))
        out.chop(1);
    if (out.isEmpty() || !paths::isSafeRelative(out))
        out.prepend(QLatin1Char('_'));
    return out;
}

namespace bridge {

template <class H>
static QString hex(const H &h)
{
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(h.data()), int(h.size())).toHex());
}

QString hexOf(const lt::sha1_hash &h) { return h.is_all_zeros() ? QString() : hex(h); }
QString hexOf(const lt::sha256_hash &h) { return h.is_all_zeros() ? QString() : hex(h); }

TaskId idOf(const lt::info_hash_t &h)
{
    if (h.has_v1())
        return hexOf(h.v1);
    return hexOf(h.v2).left(40);
}

lt::load_torrent_limits limits()
{
    lt::load_torrent_limits l;
    l.max_buffer_size = 64 * 1024 * 1024;
    l.max_decode_tokens = 5'000'000;
    return l;
}

void applySafeNames(lt::add_torrent_params &atp)
{
    if (!atp.ti)
        return;
    const auto &fs = atp.ti->layout();
    for (const lt::file_index_t i : fs.file_range()) {
        if (fs.pad_file_at(i) || atp.renamed_files.count(i))
            continue;
        const QString path = QString(qs(fs.file_path(i))).replace(QLatin1Char('\\'), QLatin1Char('/'));
        QStringList parts = path.split(QLatin1Char('/'));
        bool changed = false;
        for (QString &p : parts) {
            const QString safe = safeFileName(p);
            changed |= safe != p;
            p = safe;
        }
        if (changed)
            atp.renamed_files[i] = ss(parts.join(QLatin1Char('\\')));
    }
}

void arrangeFiles(lt::add_torrent_params &atp, const QString &title, bool subfolder)
{
    if (!atp.ti)
        return;
    const auto &fs = atp.ti->layout();
    lt::renamed_files now;
    now.import_filenames(fs, atp.renamed_files);
    const QString root = title.trimmed().isEmpty() ? QString() : safeFileName(title.trimmed());
    for (const lt::file_index_t i : fs.file_range()) {
        if (fs.pad_file_at(i))
            continue;
        const QString path = QString(qs(now.file_path(fs, i))).replace(QLatin1Char('\\'), QLatin1Char('/'));
        QStringList parts = path.split(QLatin1Char('/'));
        if (parts.size() > 1 && !subfolder)
            parts.removeFirst();
        else if (!root.isEmpty())
            parts[0] = root;
        const QString fresh = parts.join(QLatin1Char('\\'));
        if (fresh != QString(path).replace(QLatin1Char('/'), QLatin1Char('\\')))
            atp.renamed_files[i] = ss(fresh);
    }
}

TorrentMetaPtr metaOf(const lt::add_torrent_params &atp)
{
    if (!atp.ti || !atp.ti->is_valid())
        return nullptr;
    const lt::torrent_info &ti = *atp.ti;
    const auto &fs = ti.layout();

    auto m = std::make_shared<TorrentMeta>();
    m->id = idOf(ti.info_hashes());
    m->hashV1 = hexOf(ti.info_hashes().v1);
    m->hashV2 = hexOf(ti.info_hashes().v2);
    m->name = qs(ti.name());
    m->comment = qs(atp.comment);
    m->creator = qs(atp.created_by);
    if (atp.creation_date > 0)
        m->created = QDateTime::fromSecsSinceEpoch(atp.creation_date);
    m->pieceLength = ti.piece_length();
    m->pieceCount = ti.num_pieces();
    m->isPrivate = ti.priv();
    m->fileCountRaw = ti.num_files();
    m->files.reserve(ti.num_files());

    lt::renamed_files renamed;
    renamed.import_filenames(fs, atp.renamed_files);
    for (const lt::file_index_t i : fs.file_range()) {
        if (fs.pad_file_at(i))
            continue;
        FileEntry e;
        e.path = qs(renamed.file_path(fs, i)).replace(QLatin1Char('\\'), QLatin1Char('/'));
        e.size = fs.file_size(i);
        e.index = static_cast<int>(i);
        e.offset = fs.file_offset(i);
        m->totalSize += e.size;
        m->multiFile |= e.path.contains(QLatin1Char('/'));
        m->hasMedia |= e.size > 0 && media::isPlayable(e.path);
        m->files.push_back(std::move(e));
    }
    for (size_t i = 0; i < atp.trackers.size(); ++i) {
        TrackerEntry t;
        t.url = qs(atp.trackers[i]);
        t.tier = i < atp.tracker_tiers.size() ? atp.tracker_tiers[i] : 0;
        m->trackers.push_back(t);
    }
    for (const std::string &u : atp.url_seeds)
        m->webSeeds << qs(u);
    return m;
}

QString errorText(const lt::error_code &ec)
{
    if (!ec)
        return {};
    if (ec.category() == boost::system::system_category())
        return paths::systemMessage(static_cast<unsigned long>(ec.value()));
    if (ec.category() == boost::system::generic_category()) {
        switch (ec.value()) {
        case ENOSPC: return QStringLiteral("на диске недостаточно места");
        case EACCES: case EPERM: return QStringLiteral("нет прав на запись или чтение");
        case ENOENT: return QStringLiteral("файл или папка не найдены");
        default: break;
        }
    }
    if (ec.category() == lt::libtorrent_category()) {
        using E = lt::errors::error_code_enum;
        switch (static_cast<E>(ec.value())) {
        case E::file_collision: return QStringLiteral("файл уже используется другой задачей");
        case E::failed_hash_check: return QStringLiteral("часть не прошла проверку");
        case E::torrent_is_no_dict:
        case E::torrent_missing_info:
        case E::torrent_info_no_dict:
        case E::torrent_missing_piece_length:
        case E::torrent_missing_name:
        case E::torrent_invalid_name:
        case E::torrent_invalid_length:
        case E::torrent_file_parse_failed:
        case E::torrent_missing_pieces:
        case E::torrent_invalid_hashes:
        case E::torrent_missing_file_tree:
        case E::torrent_invalid_pad_file:
        case E::torrent_inconsistent_files:
        case E::torrent_unknown_version:
        case E::invalid_bencoding:
            return QStringLiteral("файл .torrent повреждён или имеет неизвестный формат");
        case E::too_many_pieces_in_torrent:
        case E::metadata_too_large:
            return QStringLiteral("торрент слишком большой");
        case E::duplicate_torrent: return QStringLiteral("такая задача уже есть");
        case E::invalid_tracker_response: return QStringLiteral("трекер прислал непонятный ответ");
        case E::invalid_tracker_response_length: return QStringLiteral("трекер прислал неполный ответ");
        case E::tracker_failure: return QStringLiteral("трекер отклонил запрос");
        case E::announce_skipped: return QStringLiteral("до трекера нельзя добраться через это подключение");
        case E::unsupported_url_protocol: return QStringLiteral("неподдерживаемый адрес трекера");
        case E::url_parse_error: return QStringLiteral("ошибка в адресе трекера");
        case E::timed_out:
        case E::timed_out_no_handshake:
        case E::timed_out_inactivity:
            return QStringLiteral("нет ответа");
        case E::mismatching_file_size: return QStringLiteral("размер файла не совпадает с ожидаемым");
        case E::mismatching_file_timestamp: return QStringLiteral("файл изменён после последнего запуска");
        case E::missing_info_hash_in_uri:
        case E::invalid_info_hash:
            return QStringLiteral("в ссылке нет верного идентификатора раздачи");
        case E::blocked_by_idna:
        case E::ssrf_mitigation:
            return QStringLiteral("адрес трекера отклонён из соображений безопасности");
        case E::torrent_aborted: return QStringLiteral("задача остановлена");
        default: break;
        }
    }
    if (ec.category() == lt::bdecode_category())
        return QStringLiteral("файл .torrent повреждён или имеет неизвестный формат");
    if (ec.category() == lt::http_category())
        return QStringLiteral("сервер ответил кодом %1").arg(ec.value());
    if (ec == boost::asio::error::host_not_found || ec == boost::asio::error::host_not_found_try_again)
        return QStringLiteral("адрес сервера не найден");
    return QString::fromUtf8(ec.message().c_str());
}

} // namespace bridge

TorrentMetaPtr parseTorrent(const QByteArray &data, QString *error)
{
    lt::error_code ec;
    lt::add_torrent_params atp;
    try {
        atp = lt::load_torrent_buffer({data.constData(), data.size()}, ec, bridge::limits());
    } catch (const std::exception &e) {
        if (error) *error = QString::fromUtf8(e.what());
        return nullptr;
    }
    if (ec || !atp.ti) {
        if (error) *error = ec ? bridge::errorText(ec) : QStringLiteral("в файле нет описания торрента");
        return nullptr;
    }
    bridge::applySafeNames(atp);
    TorrentMetaPtr meta = bridge::metaOf(atp);
    if (!meta) {
        if (error) *error = QStringLiteral("в файле нет описания торрента");
        return nullptr;
    }
    QStringList rels;
    rels.reserve(meta->files.size());
    for (const FileEntry &f : meta->files) {
        QString why;
        if (!paths::isSafeRelative(f.path, &why)) {
            if (error) *error = QStringLiteral("торрент содержит опасный путь (%1)").arg(why);
            return nullptr;
        }
    }
    return meta;
}

MagnetInfo parseMagnet(const QString &text)
{
    MagnetInfo r;
    QString uri = text.trimmed();
    static const QRegularExpression v1(QStringLiteral("^[0-9a-fA-F]{40}$"));
    static const QRegularExpression base32(QStringLiteral("^[A-Z2-7a-z]{32}$"));
    if (v1.match(uri).hasMatch() || base32.match(uri).hasMatch())
        uri = QStringLiteral("magnet:?xt=urn:btih:") + uri; // голый хеш тоже годится
    if (!uri.startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive)) {
        r.error = QStringLiteral("Ссылка должна начинаться с «magnet:»");
        return r;
    }
    lt::error_code ec;
    const lt::add_torrent_params atp = lt::parse_magnet_uri(bridge::ss(uri), ec);
    if (ec) {
        r.error = bridge::errorText(ec);
        return r;
    }
    r.hashV1 = bridge::hexOf(atp.info_hashes.v1);
    r.hashV2 = bridge::hexOf(atp.info_hashes.v2);
    if (r.hashV1.isEmpty() && r.hashV2.isEmpty()) {
        r.error = QStringLiteral("в ссылке нет идентификатора раздачи");
        return r;
    }
    r.name = bridge::qs(atp.name);
    r.uri = uri;
    r.valid = true;
    return r;
}

} // namespace nord
