// Помощник сборки: сохраняет значки программы и файлов .torrent в .ico.
#include <QGuiApplication>

#include "ui/Icons.h"

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    if (argc < 2)
        return 1;
    const QString dir = QString::fromLocal8Bit(argv[1]);
    using namespace nord::ui;
    return writeIco(dir + QStringLiteral("/nordtorrent.ico"), appPixmap) && writeIco(dir + QStringLiteral("/torrentfile.ico"), documentPixmap) ? 0 : 1;
}
