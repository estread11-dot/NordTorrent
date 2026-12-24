#include "core/Advanced.h"

#include <algorithm>

namespace nord {

const QVector<AdvancedOption> &advancedOptions()
{
    using O = AdvancedOption;
    static const QVector<O> list = {
        {"bt.allow_same_ip", "allow_multiple_connections_per_ip", O::Bool, 0, 0, 1, "Разрешать несколько соединений с одного адреса. Нужно, когда за одним роутером сидит несколько участников."},
        {"bt.ban_web_seeds", "ban_web_seeds", O::Bool, 1, 0, 1, "Отключать веб-сиды, приславшие повреждённые данные."},
        {"bt.close_redundant", "close_redundant_connections", O::Bool, 1, 0, 1, "Разрывать соединения, в которых обеим сторонам больше нечего передать."},
        {"bt.connect_speed", "connection_speed", O::Int, 30, 1, 500, "Сколько новых соединений начинать за секунду."},
        {"bt.connect_timeout", "peer_connect_timeout", O::Int, 15, 2, 120, "Сколько секунд ждать ответа при подключении к участнику."},
        {"bt.handshake_timeout", "handshake_timeout", O::Int, 10, 2, 120, "Сколько секунд ждать приветствия после подключения."},
        {"bt.inactivity_timeout", "inactivity_timeout", O::Int, 600, 30, 7200, "Через сколько секунд отключать участника, с которым нет обмена."},
        {"bt.max_request_queue", "max_out_request_queue", O::Int, 1500, 10, 5000, "Сколько блоков заказывать у одного участника вперёд."},
        {"bt.optimistic_interval", "optimistic_unchoke_interval", O::Int, 30, 5, 600, "Как часто, в секундах, пробовать отдавать новому участнику."},
        {"bt.partial_first", "prioritize_partial_pieces", O::Bool, 0, 0, 1, "Сначала докачивать уже начатые части."},
        {"bt.peer_timeout", "peer_timeout", O::Int, 120, 10, 1200, "Через сколько секунд молчания считать участника потерянным."},
        {"bt.peerlist_size", "max_peerlist_size", O::Int, 3000, 50, 20000, "Сколько адресов участников помнить для одного торрента."},
        {"bt.pex_size", "max_pex_peers", O::Int, 50, 0, 200, "Сколько адресов принимать за один обмен пирами."},
        {"bt.piece_timeout", "piece_timeout", O::Int, 20, 5, 600, "Через сколько секунд просить задержавшуюся часть у другого участника."},
        {"bt.request_timeout", "request_timeout", O::Int, 60, 5, 600, "Сколько секунд ждать заказанный блок."},
        {"bt.seed_choking", "seed_choking_algorithm", O::Int, 0, 0, 2, "Кому отдавать в первую очередь при раздаче: 0 — всем по очереди, 1 — самым быстрым, 2 — тем, у кого меньше или больше всего частей."},
        {"bt.seeding_outgoing", "seeding_outgoing_connections", O::Bool, 1, 0, 1, "Самим подключаться к участникам во время раздачи."},
        {"bt.strict_end_game", "strict_end_game_mode", O::Bool, 1, 0, 1, "Не заказывать последние блоки повторно, пока остальные не запрошены."},
        {"bt.unchoke_interval", "unchoke_interval", O::Int, 15, 5, 600, "Как часто, в секундах, пересматривать, кому отдавать."},
        {"bt.unchoke_slots", "unchoke_slots_limit", O::Int, 50, 2, 2000, "Скольким участникам программа отдаёт одновременно по всем торрентам."},
        {"bt.web_seed_connections", "max_web_seed_connections", O::Int, 3, 1, 20, "Сколько соединений открывать с одним веб-сидом."},
        {"bt.web_seed_timeout", "urlseed_timeout", O::Int, 20, 5, 300, "Сколько секунд ждать ответа веб-сида."},
        {"dht.announce_interval", "dht_announce_interval", O::Int, 900, 60, 7200, "Как часто, в секундах, сообщать о себе в сеть DHT."},
        {"dht.rate", "dht_upload_rate_limit", O::Int, 8000, 1000, 200000, "Предел исходящего трафика DHT, байт в секунду."},
        {"dht.read_only", "dht_read_only", O::Bool, 0, 0, 1, "Только спрашивать сеть DHT, не отвечая на чужие запросы."},
        {"net.listen_queue", "listen_queue_size", O::Int, 5, 1, 200, "Сколько входящих соединений могут ждать приёма."},
        {"net.no_low_ports", "no_connect_privileged_ports", O::Bool, 0, 0, 1, "Не подключаться к участникам на портах ниже 1024."},
        {"net.outgoing_port", "outgoing_port", O::Int, 0, 0, 65535, "С какого порта подключаться к участникам; 0 — выбирает Windows."},
        {"net.outgoing_port_count", "num_outgoing_ports", O::Int, 0, 0, 1000, "Сколько портов подряд использовать, если задан net.outgoing_port."},
        {"net.receive_buffer", "recv_socket_buffer_size", O::Int, 0, 0, 8388608, "Размер приёмного буфера соединения, байт; 0 — выбирает Windows."},
        {"net.send_buffer", "send_socket_buffer_size", O::Int, 0, 0, 8388608, "Размер буфера отправки соединения, байт; 0 — выбирает Windows."},
        {"net.tcp_first", "mixed_mode_algorithm", O::Int, 1, 0, 1, "Как делить канал между TCP и uTP: 0 — сначала TCP, 1 — поровну по числу участников."},
        {"net.utp_delay", "utp_target_delay", O::Int, 100, 10, 1000, "Насколько uTP может задерживать остальной трафик, мс. Меньше — мягче."},
        {"tracker.local_interval", "local_service_announce_interval", O::Int, 300, 30, 7200, "Как часто, в секундах, искать участников в локальной сети."},
        {"tracker.min_interval", "min_announce_interval", O::Int, 300, 30, 7200, "Чаще этого, в секундах, трекер не опрашивать."},
        {"tracker.peers", "num_want", O::Int, 200, 0, 1000, "Сколько адресов просить у трекера за один раз."},
        {"tracker.timeout", "tracker_completion_timeout", O::Int, 30, 5, 300, "Сколько секунд ждать ответа трекера."},
        {"tracker.to_all", "announce_to_all_trackers", O::Bool, 1, 0, 1, "Опрашивать сразу все трекеры списка, а не первый ответивший."},
    };
    return list;
}

int advancedValue(const QStringList &changed, const AdvancedOption &o)
{
    const QString prefix = QLatin1String(o.name) + QLatin1Char('=');
    for (const QString &line : changed) {
        if (!line.startsWith(prefix))
            continue;
        bool ok = false;
        const int v = line.mid(prefix.size()).toInt(&ok);
        return ok ? std::clamp(v, o.min, o.max) : o.def;
    }
    return o.def;
}

void setAdvancedValue(QStringList &changed, const AdvancedOption &o, int value)
{
    const QString prefix = QLatin1String(o.name) + QLatin1Char('=');
    changed.removeIf([&](const QString &line) { return line.startsWith(prefix); });
    if (value != o.def)
        changed << prefix + QString::number(std::clamp(value, o.min, o.max));
}

} // namespace nord
