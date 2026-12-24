#pragma once
#include <QIcon>

namespace nord::ui {

// Собственный набор пиктограмм. Рисуются кодом, поэтому чёткие при любом масштабе.
enum class Glyph {
    AddFile, AddMagnet, Create, Remove, Start, ForceStart, Pause, Stop, Up, Down, Top, Bottom,
    Settings, Search, All, Downloading, Seeding, Completed, Active, Inactive, Error, Label,
    Folder, File, Link, Tracker, Peers, Pieces, Graph, Log, Info, Exit, Recheck, Move, Close, Wait, Trash, Plus, Torrents, Collapse,
    Play, Previous, Next, Volume, Muted, FullScreen, Windowed, Film, Note, Shield,
};

QIcon icon(Glyph glyph);                       // тёмная, с синим или зелёным акцентом
QIcon icon(Glyph glyph, const QColor &color);  // одноцветная
QIcon tabIcon(Glyph glyph);                    // на выбранной вкладке зелёная, на остальных серая
QPixmap pixmap(Glyph glyph, const QColor &color, int size, qreal dpr);
void paintGlyph(QPainter *p, const QRectF &rect, Glyph glyph, const QColor &main, const QColor &accent);

QIcon appIcon();
QPixmap appPixmap(int size);      // размер в физических пикселях
QPixmap documentPixmap(int size); // значок файлов .torrent
// Для сборки: сохраняет рисунок во всех нужных Windows размерах в один .ico.
bool writeIco(const QString &path, QPixmap (*draw)(int size));

} // namespace nord::ui
