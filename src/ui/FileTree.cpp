#include "ui/FileTree.h"

#include <QCollator>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QStyledItemDelegate>
#include <QUrl>

#include "core/Format.h"
#include "core/Media.h"
#include "ui/Delegates.h"
#include "ui/Icons.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

namespace nord::ui {

// Значок, которым Windows обозначает файлы такого типа. Самого файла может ещё не быть:
// достаточно расширения. Пустое имя — папка.
static QIcon typeIcon(const QString &name)
{
    static QHash<QString, QIcon> cache;
    const bool folder = name.isEmpty();
    const QString key = folder ? QStringLiteral("/") : QFileInfo(name).suffix().toLower();
    const auto known = cache.constFind(key);
    if (known != cache.constEnd())
        return *known;
    QIcon icon;
    const std::wstring sample = folder ? std::wstring(L"folder") : (QStringLiteral("file.") + key).toStdWString();
    for (const UINT size : {UINT(SHGFI_SMALLICON), UINT(SHGFI_LARGEICON)}) {
        SHFILEINFOW info{};
        if (!SHGetFileInfoW(sample.c_str(), folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &info, sizeof info, SHGFI_ICON | SHGFI_USEFILEATTRIBUTES | size))
            continue;
        icon.addPixmap(QPixmap::fromImage(QImage::fromHICON(info.hIcon)));
        DestroyIcon(info.hIcon);
    }
    if (icon.isNull())
        icon = ui::icon(folder ? Glyph::Folder : Glyph::File, colors::idle);
    cache.insert(key, icon);
    return icon;
}

struct FileTreeModel::Node {
    Node *parent = nullptr;
    QString name;
    QString path;
    int row = 0;
    int fileIndex = -1; // -1 — папка
    qint64 size = 0;
    qint64 done = 0;
    int files = 0;
    int selected = 0;
    qint64 selectedSize = 0;
    int priority = PrioNormal; // -1 — у файлов внутри разные приоритеты
    int firstPiece = -1; // части, в которых лежат данные; у папки — от первого файла до последнего
    int lastPiece = -2;
    int pieceCount() const { return firstPiece < 0 ? 0 : lastPiece - firstPiece + 1; }
    std::vector<std::unique_ptr<Node>> children;
    bool folder() const { return fileIndex < 0; }
};

FileTreeModel::FileTreeModel(bool showProgress, QObject *parent)
    : QAbstractItemModel(parent), m_showProgress(showProgress), m_root(std::make_unique<Node>())
{
}

FileTreeModel::~FileTreeModel() = default;

FileTreeModel::Node *FileTreeModel::node(const QModelIndex &i) const
{
    return i.isValid() ? static_cast<Node *>(i.internalPointer()) : m_root.get();
}

void FileTreeModel::setMeta(const TorrentMetaPtr &meta, const QVector<int> &priorities)
{
    beginResetModel();
    m_meta = meta;
    m_root = std::make_unique<Node>();
    m_done.clear();
    m_pieces.clear();
    m_priorities = priorities;
    if (meta) {
        if (m_priorities.size() != meta->fileCountRaw)
            m_priorities = QVector<int>(meta->fileCountRaw, PrioNormal);
        QHash<QString, Node *> folders;
        folders.insert(QString(), m_root.get());
        for (const FileEntry &f : meta->files) {
            const QStringList parts = f.path.split(QLatin1Char('/'));
            Node *at = m_root.get();
            QString path;
            for (int i = 0; i < parts.size(); ++i) {
                path = path.isEmpty() ? parts[i] : path + QLatin1Char('/') + parts[i];
                const bool last = i + 1 == parts.size();
                if (!last) {
                    if (Node *known = folders.value(path)) {
                        at = known;
                        continue;
                    }
                }
                auto n = std::make_unique<Node>();
                n->parent = at;
                n->name = parts[i];
                n->path = path;
                n->row = int(at->children.size());
                if (last) {
                    n->fileIndex = f.index;
                    n->size = f.size;
                    if (f.size > 0 && meta->pieceLength > 0) {
                        n->firstPiece = int(f.offset / meta->pieceLength);
                        n->lastPiece = int((f.offset + f.size - 1) / meta->pieceLength);
                        for (Node *up = at; up; up = up->parent) { // папка охватывает части всех своих файлов
                            up->firstPiece = up->firstPiece < 0 ? n->firstPiece : qMin(up->firstPiece, n->firstPiece);
                            up->lastPiece = qMax(up->lastPiece, n->lastPiece);
                        }
                    }
                }
                Node *raw = n.get();
                at->children.push_back(std::move(n));
                if (!last)
                    folders.insert(path, raw);
                at = raw;
            }
        }
        recount(m_root.get());
    }
    endResetModel();
}

void FileTreeModel::recount(Node *n)
{
    if (!n->folder()) {
        n->priority = m_priorities.value(n->fileIndex, PrioNormal);
        n->files = 1;
        n->selected = n->priority > 0 ? 1 : 0;
        n->selectedSize = n->selected ? n->size : 0;
        n->done = m_done.value(n->fileIndex, 0);
        return;
    }
    n->size = n->done = n->selectedSize = 0;
    n->files = n->selected = 0;
    bool first = true;
    for (const auto &c : n->children) {
        recount(c.get());
        n->size += c->size;
        n->done += c->done;
        n->files += c->files;
        n->selected += c->selected;
        n->selectedSize += c->selectedSize;
        n->priority = first ? c->priority : (n->priority == c->priority ? n->priority : -1);
        first = false;
    }
}

void FileTreeModel::refreshAll(int a, int b, const QModelIndex &parent)
{
    const int rows = rowCount(parent);
    if (rows == 0)
        return;
    emit dataChanged(index(0, a, parent), index(rows - 1, b, parent));
    for (int i = 0; i < rows; ++i) {
        const QModelIndex child = index(i, 0, parent);
        if (node(child)->folder())
            refreshAll(a, b, child);
    }
}

void FileTreeModel::setDone(const QVector<qint64> &done)
{
    if (done == m_done || !m_meta)
        return;
    m_done = done;
    recount(m_root.get());
    if (m_showProgress)
        refreshAll(Done, Percent);
}

void FileTreeModel::setPieces(const QByteArray &pieces)
{
    if (pieces == m_pieces || !m_meta || !m_showProgress)
        return;
    m_pieces = pieces;
    refreshAll(Pieces, Pieces);
}

void FileTreeModel::setPrioritiesSilently(const QVector<int> &p)
{
    if (!m_meta || p == m_priorities || p.size() != m_meta->fileCountRaw)
        return;
    m_priorities = p;
    recount(m_root.get());
    refreshAll(0, columnCount() - 1);
}

void FileTreeModel::applyPriority(Node *n, int priority)
{
    if (!n->folder()) {
        m_priorities[n->fileIndex] = priority;
        return;
    }
    for (const auto &c : n->children)
        applyPriority(c.get(), priority);
}

void FileTreeModel::setPriority(const QModelIndexList &rows, int priority)
{
    if (rows.isEmpty())
        return;
    for (const QModelIndex &i : rows)
        applyPriority(node(i), priority);
    recount(m_root.get());
    refreshAll(0, columnCount() - 1);
    emit edited();
}

void FileTreeModel::setAll(int priority)
{
    if (!m_meta)
        return;
    applyPriority(m_root.get(), priority);
    recount(m_root.get());
    refreshAll(0, columnCount() - 1);
    emit edited();
}

qint64 FileTreeModel::selectedSize() const { return m_root->selectedSize; }
int FileTreeModel::selectedCount() const { return m_root->selected; }

QModelIndex FileTreeModel::index(int row, int column, const QModelIndex &parent) const
{
    Node *p = node(parent);
    if (row < 0 || size_t(row) >= p->children.size() || column < 0 || column >= columnCount())
        return {};
    return createIndex(row, column, p->children[size_t(row)].get());
}

QModelIndex FileTreeModel::parent(const QModelIndex &child) const
{
    if (!child.isValid())
        return {};
    Node *p = node(child)->parent;
    return !p || p == m_root.get() ? QModelIndex() : createIndex(p->row, 0, p);
}

int FileTreeModel::rowCount(const QModelIndex &parent) const
{
    return parent.column() > 0 ? 0 : int(node(parent)->children.size());
}

int FileTreeModel::columnCount(const QModelIndex &) const { return m_showProgress ? ColumnsFull : ColumnsFull - (Priority - Done); }

QVariant FileTreeModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return {};
    const Node *n = node(index);
    const int col = logical(index.column());
    switch (role) {
    case Qt::DisplayRole:
        switch (col) {
        case Name: return n->name;
        case Size: return fmt::bytes(n->size);
        case Done: return fmt::bytes(n->done);
        case Percent: return n->size > 0 ? fmt::percent(double(n->done) / double(n->size)) : QStringLiteral("100 %");
        case PieceCount: return QLocale(QLocale::Russian).toString(n->pieceCount());
        case Priority: return n->priority < 0 ? QStringLiteral("разный") : fmt::priority(n->priority);
        default: return {};
        }
    case Qt::CheckStateRole:
        if (col != Name)
            return {};
        return n->selected == 0 ? Qt::Unchecked : (n->selected == n->files ? Qt::Checked : Qt::PartiallyChecked);
    case Qt::DecorationRole:
        if (col != Name)
            return {};
        return typeIcon(n->folder() ? QString() : n->name);
    case Qt::TextAlignmentRole:
        return int((col == Size || col == Done || col == Percent || col == PieceCount ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    case Qt::ForegroundRole:
        if (n->selected == 0)
            return colors::textMuted;
        return {};
    case Qt::ToolTipRole:
        if (col == Name)
            return plainTip(n->folder() ? QStringLiteral("%1\n%2").arg(n->path, fmt::plural(n->files, "файл", "файла", "файлов")) : n->path);
        return {};
    case FirstPieceRole: return n->firstPiece;
    case PieceCountRole: return n->pieceCount();
    case IsFolderRole: return n->folder();
    case RelPathRole: return n->path;
    case FileIndexRole: return n->fileIndex;
    case SortRole:
        switch (col) {
        case Size: return n->size;
        case Done: return n->done;
        case Percent: return n->size > 0 ? double(n->done) / double(n->size) : 1.0;
        case PieceCount: return n->pieceCount();
        case Pieces: return n->firstPiece;
        case Priority: return n->priority;
        default: return n->name;
        }
    default: return {};
    }
}

bool FileTreeModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (role != Qt::CheckStateRole || !index.isValid())
        return false;
    setPriority({index}, value.toInt() == Qt::Unchecked ? PrioSkip : PrioNormal);
    return true;
}

Qt::ItemFlags FileTreeModel::flags(const QModelIndex &index) const
{
    Qt::ItemFlags f = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (index.column() == 0)
        f |= Qt::ItemIsUserCheckable;
    return f;
}

QVariant FileTreeModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal)
        return {};
    static const char *titles[] = {"Имя", "Размер", "Готово", "%", "Кол-во частей", "Части", "Приоритет"};
    const int col = logical(section);
    if (role == Qt::DisplayRole)
        return col == Name && m_showProgress ? QStringLiteral("Путь") : QString::fromUtf8(titles[col]);
    if (role == Qt::TextAlignmentRole)
        return int((col == Size || col == Done || col == Percent || col == PieceCount ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    return {};
}

// ---------------------------------------------------------------- Вид

namespace {

// Папки всегда выше файлов, имена — в естественном порядке (2 раньше 10).
class TreeSorter : public QSortFilterProxyModel {
public:
    explicit TreeSorter(QObject *parent) : QSortFilterProxyModel(parent)
    {
        m_collator.setNumericMode(true);
        m_collator.setCaseSensitivity(Qt::CaseInsensitive);
    }

protected:
    bool lessThan(const QModelIndex &a, const QModelIndex &b) const override
    {
        const bool fa = a.data(FileTreeModel::IsFolderRole).toBool(), fb = b.data(FileTreeModel::IsFolderRole).toBool();
        if (fa != fb)
            return (sortOrder() == Qt::AscendingOrder) == fa;
        const QVariant va = a.data(FileTreeModel::SortRole), vb = b.data(FileTreeModel::SortRole);
        if (va.typeId() == QMetaType::QString)
            return m_collator.compare(va.toString(), vb.toString()) < 0;
        return va.toDouble() < vb.toDouble();
    }

private:
    QCollator m_collator;
};

class FileDelegate : public QStyledItemDelegate {
public:
    FileDelegate(const FileTreeModel *model, bool showProgress, QObject *parent) : QStyledItemDelegate(parent), m_model(model), m_showProgress(showProgress) {}

    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const override
    {
        QStyledItemDelegate::paint(p, o, i);
        if (m_showProgress && i.column() == FileTreeModel::Pieces)
            paintPieces(p, o.rect.adjusted(0, 1, 0, -1), m_model->pieces(), i.data(FileTreeModel::FirstPieceRole).toInt(), i.data(FileTreeModel::PieceCountRole).toInt());
    }
    QSize sizeHint(const QStyleOptionViewItem &o, const QModelIndex &i) const override
    {
        QSize s = QStyledItemDelegate::sizeHint(o, i);
        s.setHeight(o.fontMetrics.height() + px(5));
        return s;
    }

private:
    const FileTreeModel *m_model;
    bool m_showProgress;
};

} // namespace

FileTreeView::FileTreeView(bool showProgress, QWidget *parent)
    : QTreeView(parent), m_files(new FileTreeModel(showProgress, this)), m_sorter(new TreeSorter(this)), m_showProgress(showProgress)
{
    setObjectName(QStringLiteral("fileTree"));
    setAccessibleName(QStringLiteral("Файлы торрента"));
    m_sorter->setSourceModel(m_files);
    setModel(m_sorter);
    setItemDelegate(new FileDelegate(m_files, showProgress, this));
    setUniformRowHeights(true);
    setSelectionMode(ExtendedSelection);
    setSortingEnabled(true);
    sortByColumn(0, Qt::AscendingOrder);
    setEditTriggers(NoEditTriggers);
    setIndentation(px(16));
    setFrameShape(showProgress ? QFrame::NoFrame : QFrame::StyledPanel);
    header()->setHighlightSections(false);
    header()->setStretchLastSection(false);
    header()->setSectionsMovable(true);
    if (showProgress)
        connect(this, &QTreeView::doubleClicked, this, [this](const QModelIndex &i) {
            if (i.data(FileTreeModel::IsFolderRole).toBool())
                return;
            const QString path = i.data(FileTreeModel::RelPathRole).toString();
            if (media::isPlayable(path))
                emit watchRequested(i.data(FileTreeModel::FileIndexRole).toInt());
            else if (i.siblingAtColumn(FileTreeModel::Percent).data(FileTreeModel::SortRole).toDouble() >= 1.0 && !m_folder.isEmpty())
                emit openRequested(m_folder + QLatin1Char('/') + path);
        });
    if (showProgress) { // ширину, как и у остальных таблиц, меняет пользователь
        const int widths[] = {270, 70, 70, 56, 92, 320, 96};
        for (int i = 0; i < FileTreeModel::ColumnsFull; ++i)
            header()->resizeSection(i, px(widths[i]));
    } else {
        header()->setSectionResizeMode(0, QHeaderView::Stretch);
        header()->resizeSection(1, px(80));
        header()->resizeSection(2, px(96));
    }
}

void FileTreeView::setMeta(const TorrentMetaPtr &meta, const QVector<int> &priorities)
{
    m_files->setMeta(meta, priorities);
    if (!meta)
        return;
    if (m_showProgress) {
        m_files->fileCount() <= 300 ? expandAll() : expandToDepth(0);
        return;
    }
    // В окне добавления сразу видно содержимое: имя общей папки и так указано рядом.
    const QModelIndex top = m_sorter->index(0, 0);
    setRootIndex(meta->multiFile && m_sorter->rowCount() == 1 && top.data(FileTreeModel::IsFolderRole).toBool() ? top : QModelIndex());
}

QModelIndexList FileTreeView::sourceRows() const
{
    QModelIndexList out;
    for (const QModelIndex &i : selectionModel()->selectedRows())
        out << m_sorter->mapToSource(i);
    return out;
}

void FileTreeView::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Space) {
        const QModelIndexList rows = sourceRows();
        if (!rows.isEmpty()) {
            const bool on = rows.first().data(Qt::CheckStateRole).toInt() == Qt::Checked;
            m_files->setPriority(rows, on ? PrioSkip : PrioNormal);
        }
        return;
    }
    QTreeView::keyPressEvent(e);
}

void FileTreeView::contextMenuEvent(QContextMenuEvent *e)
{
    const QModelIndexList rows = sourceRows();
    if (rows.isEmpty())
        return;
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("fileMenu"));
    if (!m_folder.isEmpty() && rows.size() == 1) {
        const QString path = m_folder + QLatin1Char('/') + rows.first().data(FileTreeModel::RelPathRole).toString();
        const bool folder = rows.first().data(FileTreeModel::IsFolderRole).toBool();
        const bool exists = QFileInfo::exists(path);
        if (!folder && media::isPlayable(path)) {
            QAction *watch = menu.addAction(QStringLiteral("Смотреть"), this, [this, file = rows.first().data(FileTreeModel::FileIndexRole).toInt()] { emit watchRequested(file); });
            if (media::isAudio(path))
                watch->setText(QStringLiteral("Слушать"));
            menu.setDefaultAction(watch);
        }
        if (!folder) {
            // Недокачанный файл открывать рано.
            const QModelIndex percent = rows.first().siblingAtColumn(FileTreeModel::Percent);
            QAction *open = menu.addAction(QStringLiteral("Открыть"), this, [this, path] { emit openRequested(path); });
            open->setEnabled(exists && percent.data(FileTreeModel::SortRole).toDouble() >= 1.0);
        }
        QAction *reveal = menu.addAction(QStringLiteral("Открыть папку"), this, [path] { revealInExplorer(path); });
        reveal->setEnabled(exists);
        menu.addSeparator();
    }
    const int now = m_files->data(rows.first().siblingAtColumn(m_files->columnCount() - 1), FileTreeModel::SortRole).toInt();
    for (const auto &[prio, title] : {std::pair{int(PrioHigh), QStringLiteral("Высокий приоритет")}, std::pair{int(PrioNormal), QStringLiteral("Нормальный приоритет")},
                                      std::pair{int(PrioLow), QStringLiteral("Низкий приоритет")}, std::pair{int(PrioSkip), QStringLiteral("Не загружать")}}) {
        if (prio == PrioSkip)
            menu.addSeparator();
        QAction *a = menu.addAction(title, this, [this, rows, prio = prio] { m_files->setPriority(rows, prio); });
        a->setCheckable(true);
        a->setChecked(now == prio);
    }
    menu.exec(e->globalPos());
}

void openUserFile(QWidget *parent, const QString &path, const QString &player)
{
    static const QSet<QString> risky = {
        QStringLiteral("exe"), QStringLiteral("com"), QStringLiteral("scr"), QStringLiteral("pif"), QStringLiteral("bat"),
        QStringLiteral("cmd"), QStringLiteral("ps1"), QStringLiteral("vbs"), QStringLiteral("vbe"), QStringLiteral("js"),
        QStringLiteral("jse"), QStringLiteral("wsf"), QStringLiteral("wsh"), QStringLiteral("hta"), QStringLiteral("msi"),
        QStringLiteral("msp"), QStringLiteral("lnk"), QStringLiteral("reg"), QStringLiteral("jar"), QStringLiteral("cpl"),
        QStringLiteral("dll"), QStringLiteral("msix"), QStringLiteral("appx"), QStringLiteral("url"), QStringLiteral("iso"),
        QStringLiteral("img"), QStringLiteral("vhd"), QStringLiteral("vhdx"), QStringLiteral("chm"), QStringLiteral("scf")};
    const QFileInfo info(path);
    if (risky.contains(info.suffix().toLower())) {
        const auto answer = QMessageBox::warning(parent, QStringLiteral("Запуск программы"),
                                                 QStringLiteral("Файл «%1» может запустить программу на вашем компьютере. Открывайте его, только если доверяете источнику.\n\nОткрыть?")
                                                     .arg(info.fileName()),
                                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;
    }
    if (media::isPlayable(path) && QFileInfo(player).isAbsolute() && QFileInfo(player).isFile()
        && QProcess::startDetached(player, {QDir::toNativeSeparators(path)}))
        return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void revealInExplorer(const QString &path)
{
    QString target = QDir::toNativeSeparators(QDir::cleanPath(path));
    if (!QFileInfo::exists(target))
        target = QDir::toNativeSeparators(QFileInfo(path).absolutePath());
    if (PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(target.toStdWString().c_str())) {
        SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
        ILFree(pidl);
    }
}

} // namespace nord::ui
