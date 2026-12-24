#pragma once
// Внутренние преобразования между Qt и libtorrent. Подключать только из src/core/*.cpp.

#pragma warning(push, 0)
#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/error_code.hpp>
#include <libtorrent/info_hash.hpp>
#include <libtorrent/torrent_info.hpp>
#pragma warning(pop)

#include <QString>

#include "core/Types.h"

namespace nord::bridge {

inline QString qs(const std::string &s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }
inline QString qs(lt::string_view s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }
inline std::string ss(const QString &s)
{
    const QByteArray u = s.toUtf8();
    return std::string(u.constData(), size_t(u.size()));
}

QString hexOf(const lt::sha1_hash &h);
QString hexOf(const lt::sha256_hash &h);
TaskId idOf(const lt::info_hash_t &h);

TorrentMetaPtr metaOf(const lt::add_torrent_params &atp);

// Переименовывает файлы с зарезервированными именами Windows (aux.c → _aux.c).
void applySafeNames(lt::add_torrent_params &atp);

// Меняет место файлов внутри папки сохранения: другое имя корневой папки (или
// одиночного файла) либо вовсе без корневой папки.
void arrangeFiles(lt::add_torrent_params &atp, const QString &title, bool subfolder);

// Пределы, защищающие от вредоносных .torrent.
lt::load_torrent_limits limits();

// Понятный русский текст ошибки.
QString errorText(const lt::error_code &ec);

} // namespace nord::bridge
