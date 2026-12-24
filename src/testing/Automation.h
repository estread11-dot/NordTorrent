#pragma once
// Управление интерфейсом для проверок. Собирается только в NordTorrentTest.exe
// и в поставку не входит: в обычной программе такого входа нет.

#include <QCommandLineParser>
#include <QJsonObject>
#include <QObject>

namespace nord {
class App;
}

namespace nord::testing {

void addOptions(QCommandLineParser &parser);

class Automation : public QObject {
    Q_OBJECT
public:
    Automation(const QCommandLineParser &parser, App *app);

private:
    QJsonObject handle(const QJsonObject &request);
    App *m_app;
    QString m_clipboard; // вместо общего буфера обмена
    QStringList m_notices; // вместо уведомлений у часов
    QString m_power; // какое действие с питанием запросила программа
    QJsonObject m_streams;      // ответы на openStream, по номеру просьбы
    QJsonObject m_streamStates; // последнее известие о каждом просмотре
    int m_streamCount = 0;
};

} // namespace nord::testing
