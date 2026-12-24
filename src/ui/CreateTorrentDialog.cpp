#include "ui/CreateTorrentDialog.h"

#include <QAbstractTableModel>
#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include "core/Engine.h"
#include "core/Format.h"
#include "core/PathGuard.h"
#include "ui/AddTorrentDialog.h"
#include "ui/FileTree.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"

namespace nord::ui {

// Список файлов источника. Примечание словами поясняет, почему файл не войдёт.
class SourceListModel : public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;
    void set(const QVector<SourceFile> &files)
    {
        beginResetModel();
        m_files = files;
        endResetModel();
    }
    int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : int(m_files.size()); }
    int columnCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : 3; }
    QVariant data(const QModelIndex &i, int role) const override
    {
        if (!i.isValid())
            return {};
        const SourceFile &f = m_files.at(i.row());
        if (role == Qt::DisplayRole) {
            if (i.column() == 0) return QDir::toNativeSeparators(f.rel);
            if (i.column() == 1) return fmt::bytes(f.size);
            return f.note.isEmpty() ? QStringLiteral("войдёт") : f.note;
        }
        if (role == Qt::ForegroundRole && !f.included)
            return colors::idle;
        if (role == Qt::ToolTipRole && i.column() == 0)
            return QDir::toNativeSeparators(f.rel);
        if (role == Qt::TextAlignmentRole && i.column() == 1)
            return int(Qt::AlignRight | Qt::AlignVCenter);
        return {};
    }
    QVariant headerData(int s, Qt::Orientation o, int role) const override
    {
        static const char *titles[] = {"Файл", "Размер", "В раздаче"};
        if (o == Qt::Horizontal && role == Qt::DisplayRole)
            return QString::fromUtf8(titles[s]);
        if (role == Qt::TextAlignmentRole)
            return int((s == 1 ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
        return {};
    }

private:
    QVector<SourceFile> m_files;
};

static void colorize(QLabel *l, const QColor &c)
{
    QPalette p = l->palette();
    p.setColor(QPalette::WindowText, c);
    l->setPalette(p);
}

CreateTorrentDialog::CreateTorrentDialog(Engine *engine, const QString &saveDir, QWidget *parent)
    : BaseDialog(QStringLiteral("Создать новый торрент"), parent), m_engine(engine), m_saveDir(saveDir)
{
    setObjectName(QStringLiteral("createDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto *l = new QVBoxLayout(this);
    m_pages = new QStackedWidget;
    m_pages->addWidget(buildForm());
    m_pages->addWidget(buildDone());
    l->addWidget(m_pages);
    resizeToFit(px(620), px(600));

    m_scanDelay = new QTimer(this);
    m_scanDelay->setSingleShot(true);
    m_scanDelay->setInterval(350);
    connect(m_scanDelay, &QTimer::timeout, this, &CreateTorrentDialog::rescan);

    connect(engine, &Engine::addFinished, this, [this](quint64 token, const QString &id, const QString &error, bool duplicate) {
        if (token != m_addToken)
            return;
        m_addToken = 0;
        if (duplicate) {
            m_resultId = id;
            m_doneText->setText(QStringLiteral("Файл .torrent сохранён. Такая раздача уже есть в списке задач."));
            return;
        }
        if (!error.isEmpty()) {
            m_doneText->setText(QStringLiteral("Файл .torrent сохранён, но раздачу не удалось подключить: %1").arg(error));
            colorize(m_doneText, colors::error);
            return;
        }
        m_resultId = id;
        emit added(id);
    });
    connect(engine, &Engine::magnetsReady, this, [this](quint64 token, const QStringList &uris, const QStringList &) {
        if (token != m_magnetToken || uris.isEmpty())
            return;
        copyText(uris.first());
        m_copyMagnet->setText(QStringLiteral("Ссылка скопирована"));
    });
    updateState();
}

CreateTorrentDialog::~CreateTorrentDialog()
{
    if (m_scanCancel)
        *m_scanCancel = true;
}

QWidget *CreateTorrentDialog::buildForm()
{
    auto *page = new QWidget;
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(px(8));

    m_inputs = new QWidget;
    auto *in = new QVBoxLayout(m_inputs);
    in->setContentsMargins(0, 0, 0, 0);
    in->setSpacing(px(8));
    l->addWidget(m_inputs, 1);
    const auto group = [in](const QString &title, QLayout *layout, int stretch) {
        auto *g = new QGroupBox(title);
        layout->setContentsMargins(px(8), px(6), px(8), px(8));
        g->setLayout(layout);
        in->addWidget(g, stretch);
    };

    // Источник
    auto *source = new QVBoxLayout;
    auto *row = new QHBoxLayout;
    m_source = new QLineEdit;
    m_source->setObjectName(QStringLiteral("createSource"));
    m_source->setPlaceholderText(QStringLiteral("Выберите файл или папку"));
    m_source->setClearButtonEnabled(true);
    row->addWidget(m_source, 1);
    auto *pickFile = new QPushButton(QStringLiteral("Файл…"));
    auto *pickFolder = new QPushButton(QStringLiteral("Папка…"));
    row->addWidget(pickFile);
    row->addWidget(pickFolder);
    source->addLayout(row);
    m_listModel = new SourceListModel(this);
    m_list = new QTreeView;
    m_list->setObjectName(QStringLiteral("createList"));
    m_list->setAccessibleName(QStringLiteral("Файлы, которые войдут в раздачу"));
    m_list->setModel(m_listModel);
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->header()->setStretchLastSection(false);
    m_list->header()->setHighlightSections(false);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_list->header()->resizeSection(1, px(80));
    m_list->header()->resizeSection(2, px(190));
    m_list->setMinimumHeight(px(80));
    source->addWidget(m_list, 1);
    auto *row2 = new QHBoxLayout;
    m_summary = new QLabel;
    m_summary->setObjectName(QStringLiteral("createSummary"));
    row2->addWidget(m_summary, 1);
    m_hidden = new QCheckBox(QStringLiteral("Включать скрытые файлы"));
    m_hidden->setObjectName(QStringLiteral("createHidden"));
    m_hidden->setToolTip(QStringLiteral("Скрытые и системные файлы по умолчанию в раздачу не входят"));
    row2->addWidget(m_hidden);
    source->addLayout(row2);
    group(QStringLiteral("Выбрать источник"), source, 1);

    // Свойства
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(px(10));
    grid->setVerticalSpacing(px(6));
    grid->setColumnStretch(1, 1);
    grid->addWidget(new QLabel(QStringLiteral("Трекеры:")), 0, 0, Qt::AlignTop);
    auto *trackerBox = new QVBoxLayout;
    trackerBox->setSpacing(px(2));
    m_trackers = new QPlainTextEdit;
    m_trackers->setObjectName(QStringLiteral("createTrackers"));
    m_trackers->setPlaceholderText(QStringLiteral("По одному адресу на строку, например udp://tracker.example:6969/announce"));
    m_trackers->setTabChangesFocus(true);
    m_trackers->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_trackers->setFixedHeight(fontMetrics().height() * 4 + px(10));
    trackerBox->addWidget(m_trackers);
    m_trackerHint = mutedLabel({});
    m_trackerHint->setObjectName(QStringLiteral("createTrackerHint"));
    trackerBox->addWidget(m_trackerHint);
    grid->addLayout(trackerBox, 0, 1);
    grid->addWidget(new QLabel(QStringLiteral("Комментарий:")), 1, 0);
    m_comment = new QLineEdit;
    m_comment->setObjectName(QStringLiteral("createComment"));
    m_comment->setMaxLength(1000);
    grid->addWidget(m_comment, 1, 1);
    grid->addWidget(new QLabel(QStringLiteral("Размер части:")), 2, 0);
    m_piece = new QComboBox;
    m_piece->setObjectName(QStringLiteral("createPiece"));
    m_piece->addItem(QStringLiteral("(автоматически)"), 0);
    for (int kb = 16; kb <= 16 * 1024; kb *= 2)
        m_piece->addItem(fmt::bytes(qint64(kb) * 1024), kb * 1024);
    m_piece->setMinimumWidth(px(190));
    grid->addWidget(m_piece, 2, 1, Qt::AlignLeft);
    group(QStringLiteral("Свойства торрента"), grid, 0);

    // Другое
    auto *other = new QGridLayout;
    other->setHorizontalSpacing(px(16));
    other->setColumnStretch(1, 1);
    m_autostart = new QCheckBox(QStringLiteral("Начать раздачу после создания"));
    m_autostart->setObjectName(QStringLiteral("createStart"));
    m_autostart->setChecked(true);
    other->addWidget(m_autostart, 0, 0);
    m_private = new QCheckBox(QStringLiteral("Приватный торрент"));
    m_private->setObjectName(QStringLiteral("createPrivate"));
    m_private->setToolTip(QStringLiteral("Участники находят друг друга только через указанный трекер. DHT, обмен пирами и поиск в локальной сети отключены."));
    other->addWidget(m_private, 0, 1);
    auto *outRow = new QHBoxLayout;
    outRow->addWidget(new QLabel(QStringLiteral("Сохранить .torrent:")));
    m_output = new QLineEdit;
    m_output->setObjectName(QStringLiteral("createOutput"));
    outRow->addWidget(m_output, 1);
    auto *pickOut = new QToolButton;
    pickOut->setText(QStringLiteral("…"));
    pickOut->setToolTip(QStringLiteral("Выбрать место"));
    pickOut->setFixedSize(px(28), m_output->sizeHint().height());
    outRow->addWidget(pickOut);
    other->addLayout(outRow, 1, 0, 1, 2);
    group(QStringLiteral("Другое"), other, 0);

    m_progress = new QProgressBar;
    m_progress->setObjectName(QStringLiteral("createProgress"));
    m_progress->setTextVisible(false);
    m_progress->hide();
    l->addWidget(m_progress);
    m_progressText = mutedLabel({});
    m_progressText->setObjectName(QStringLiteral("createProgressText"));
    m_progressText->hide();
    l->addWidget(m_progressText);
    m_error = new QLabel;
    m_error->setObjectName(QStringLiteral("createError"));
    m_error->setTextFormat(Qt::PlainText);
    m_error->setWordWrap(true);
    colorize(m_error, colors::error);
    m_error->hide();
    l->addWidget(m_error);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    m_create = new QPushButton(QStringLiteral("Создать"));
    m_create->setObjectName(QStringLiteral("createOk"));
    m_create->setDefault(true);
    m_cancel = new QPushButton(QStringLiteral("Закрыть"));
    m_cancel->setObjectName(QStringLiteral("createCancel"));
    buttons->addWidget(m_create);
    buttons->addWidget(m_cancel);
    l->addLayout(buttons);

    connect(pickFile, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Выберите файл для раздачи"), QFileInfo(m_source->text()).absolutePath());
        if (!f.isEmpty())
            setSource(f);
    });
    connect(pickFolder, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, QStringLiteral("Выберите папку для раздачи"), m_source->text());
        if (!d.isEmpty())
            setSource(d);
    });
    connect(pickOut, &QToolButton::clicked, this, [this] {
        const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Куда сохранить .torrent"), m_output->text(),
                                                       QStringLiteral("Торрент-файлы (*.torrent)"), nullptr, QFileDialog::DontConfirmOverwrite);
        if (!f.isEmpty()) {
            m_outputEdited = true;
            m_output->setText(QDir::toNativeSeparators(f));
        }
    });
    connect(m_source, &QLineEdit::textChanged, this, [this] {
        suggestOutput();
        m_scanDelay->start();
        m_scanning = true;
        updateState();
    });
    connect(m_output, &QLineEdit::textEdited, this, [this] { m_outputEdited = true; });
    connect(m_output, &QLineEdit::textChanged, this, [this] {
        // Создаваемый .torrent мог оказаться внутри раздаваемой папки.
        applyInclusion(m_scan, m_hidden->isChecked(), outputPath());
        showScan();
    });
    connect(m_hidden, &QCheckBox::toggled, this, [this](bool on) {
        applyInclusion(m_scan, on, outputPath());
        showScan();
    });
    connect(m_private, &QCheckBox::toggled, this, &CreateTorrentDialog::updateState);
    connect(m_trackers, &QPlainTextEdit::textChanged, this, &CreateTorrentDialog::updateState);
    connect(m_create, &QPushButton::clicked, this, &CreateTorrentDialog::create);
    connect(m_cancel, &QPushButton::clicked, this, [this] { m_job ? m_job->cancel() : reject(); });
    return page;
}

QWidget *CreateTorrentDialog::buildDone()
{
    auto *page = new QWidget;
    auto *l = new QVBoxLayout(page);
    l->setSpacing(10);
    auto *title = headline(QStringLiteral("Раздача создана"));
    l->addWidget(title);
    m_doneText = new QLabel;
    m_doneText->setObjectName(QStringLiteral("doneText"));
    m_doneText->setWordWrap(true);
    l->addWidget(m_doneText);
    m_donePath = new QLabel;
    m_donePath->setObjectName(QStringLiteral("donePath"));
    m_donePath->setTextFormat(Qt::PlainText);
    m_donePath->setWordWrap(true);
    m_donePath->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->addWidget(m_donePath);

    auto *row = new QHBoxLayout;
    auto *open = new QPushButton(QStringLiteral("Открыть папку с .torrent"));
    open->setObjectName(QStringLiteral("doneOpen"));
    connect(open, &QPushButton::clicked, this, [this] { revealInExplorer(m_resultPath); });
    row->addWidget(open);
    m_copyMagnet = new QPushButton(QStringLiteral("Скопировать magnet-ссылку"));
    m_copyMagnet->setObjectName(QStringLiteral("doneMagnet"));
    connect(m_copyMagnet, &QPushButton::clicked, this, [this] {
        m_magnetToken = nextToken();
        m_engine->post([id = m_resultId, t = m_magnetToken](Engine &e) { e.requestMagnets({id}, t); });
    });
    row->addWidget(m_copyMagnet);
    row->addStretch(1);
    l->addLayout(row);

    m_doneHint = mutedLabel(QStringLiteral("Чтобы другой человек смог скачать раздачу, хотя бы один источник с полным набором файлов должен быть в сети — "
                                           "пока это ваш компьютер, не закрывайте программу и не перемещайте файлы."));
    l->addWidget(m_doneHint);
    l->addStretch(1);
    auto *close = new QPushButton(QStringLiteral("Закрыть"));
    close->setObjectName(QStringLiteral("doneClose"));
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    l->addWidget(close, 0, Qt::AlignRight);
    return page;
}

void CreateTorrentDialog::setSource(const QString &path) { m_source->setText(QDir::toNativeSeparators(path)); }

QString CreateTorrentDialog::outputPath() const
{
    const QString p = m_output->text().trimmed();
    return p.isEmpty() ? QString() : QDir::cleanPath(QDir::fromNativeSeparators(p));
}

void CreateTorrentDialog::suggestOutput()
{
    if (m_outputEdited)
        return;
    const QString name = QFileInfo(QDir::cleanPath(QDir::fromNativeSeparators(m_source->text().trimmed()))).fileName();
    m_output->setText(name.isEmpty() ? QString() : QDir::toNativeSeparators(m_saveDir + QLatin1Char('/') + name + QStringLiteral(".torrent")));
}

void CreateTorrentDialog::rescan()
{
    if (m_scanCancel)
        *m_scanCancel = true;
    m_scanCancel = std::make_shared<std::atomic<bool>>(false);
    const quint64 no = ++m_scanNo;
    m_scanning = true;
    updateState();
    QPointer<CreateTorrentDialog> self(this);
    QThreadPool::globalInstance()->start([self, no, path = m_source->text(), hidden = m_hidden->isChecked(), out = outputPath(), cancel = m_scanCancel] {
        SourceScan scan = scanSource(path, hidden, out, *cancel);
        QMetaObject::invokeMethod(qApp, [self, no, scan = std::move(scan)]() mutable {
            if (!self || self->m_scanNo != no || scan.cancelled)
                return;
            self->m_scanning = false;
            self->m_scan = std::move(scan);
            applyInclusion(self->m_scan, self->m_hidden->isChecked(), self->outputPath());
            self->showScan();
        }, Qt::QueuedConnection);
    });
}

void CreateTorrentDialog::showScan()
{
    m_listModel->set(m_scan.files);
    updateState();
}

void CreateTorrentDialog::updateState()
{
    QStringList bad;
    const QVector<TrackerEntry> trackers = parseTrackers(m_trackers->toPlainText(), &bad);
    const bool noTracker = trackers.isEmpty();
    QString hint;
    bool hintBad = true;
    if (!bad.isEmpty())
        hint = QStringLiteral("Не похоже на адрес трекера: %1").arg(bad.first().left(80));
    else if (m_private->isChecked() && noTracker)
        hint = QStringLiteral("Приватной раздаче нужен хотя бы один трекер: без него участники не найдут друг друга.");
    else {
        hintBad = false;
        hint = m_private->isChecked() ? QStringLiteral("Для этой раздачи DHT, обмен пирами и поиск в локальной сети будут отключены.")
               : noTracker           ? QStringLiteral("Трекер указывать не обязательно: участники найдут раздачу через DHT.")
                                     : QStringLiteral("Опрашиваются все трекеры, дополнительно работает DHT. Пустая строка отделяет группы.");
    }
    m_trackerHint->setText(hint);
    colorize(m_trackerHint, hintBad ? colors::error : colors::textMuted);

    QString summary;
    bool summaryBad = false;
    if (m_source->text().trimmed().isEmpty())
        summary = QStringLiteral("Выберите файл или папку для раздачи");
    else if (m_scanning)
        summary = QStringLiteral("Читаем список файлов…");
    else if (!m_scan.error.isEmpty()) {
        summary = m_scan.error;
        summaryBad = true;
    } else {
        summary = QStringLiteral("Войдёт: %1, %2").arg(fmt::plural(m_scan.includedCount, "файл", "файла", "файлов"), fmt::bytes(m_scan.includedSize));
        const qsizetype out = m_scan.files.size() - m_scan.includedCount;
        if (out > 0)
            summary += QStringLiteral(". Не войдёт: %1").arg(out);
        if (m_scan.hiddenCount > 0)
            summary += QStringLiteral(" · скрытых: %1").arg(m_scan.hiddenCount);
        if (m_scan.includedSize == 0) {
            summary = QStringLiteral("Здесь нет данных для раздачи");
            summaryBad = true;
        }
    }
    m_summary->setText(summary);
    colorize(m_summary, summaryBad ? colors::error : colors::text);
    const bool ready = !m_source->text().trimmed().isEmpty() && !m_scanning && m_scan.error.isEmpty() && m_scan.includedSize > 0;
    m_create->setEnabled(!m_job && ready && !hintBad && !outputPath().isEmpty());
    if (ready)
        m_piece->setItemText(0, QStringLiteral("(автоматически: %1)").arg(fmt::bytes(autoPieceLength(m_scan.includedSize))));
    m_error->hide();
}

void CreateTorrentDialog::setBusy(bool busy)
{
    m_inputs->setEnabled(!busy);
    m_create->setEnabled(!busy);
    m_progress->setVisible(busy);
    m_progressText->setVisible(busy);
    m_cancel->setText(busy ? QStringLiteral("Прервать") : QStringLiteral("Закрыть"));
}

void CreateTorrentDialog::showError(const QString &text)
{
    m_error->setText(text);
    m_error->show();
}

void CreateTorrentDialog::create()
{
    QString out = outputPath();
    if (!QDir::isAbsolutePath(out)) {
        showError(QStringLiteral("Укажите полный путь для файла .torrent."));
        return;
    }
    if (!out.endsWith(QLatin1String(".torrent"), Qt::CaseInsensitive)) {
        out += QStringLiteral(".torrent");
        m_output->setText(QDir::toNativeSeparators(out));
    }
    if (QFileInfo(out).isDir()) {
        showError(QStringLiteral("По этому пути уже есть папка. Выберите другое имя."));
        return;
    }
    for (const SourceFile &f : std::as_const(m_scan.files)) {
        if (f.included && paths::key(m_scan.fullPath(f)) == paths::key(out)) {
            showError(QStringLiteral("Файл .torrent нельзя сохранить поверх раздаваемого файла."));
            return;
        }
    }
    if (QFileInfo::exists(out)
        && QMessageBox::question(this, windowTitle(), QStringLiteral("Файл «%1» уже существует. Заменить его?").arg(QFileInfo(out).fileName())) != QMessageBox::Yes)
        return;

    CreateOptions o;
    o.trackers = parseTrackers(m_trackers->toPlainText());
    o.comment = m_comment->text();
    o.pieceLength = m_piece->currentData().toInt();
    o.isPrivate = m_private->isChecked();
    o.outputPath = out;
    m_resultPrivate = o.isPrivate;
    m_resultPath = out;
    m_job = std::make_unique<CreateJob>(m_scan, o);
    m_jobStarted = QDateTime::currentMSecsSinceEpoch();
    connect(m_job.get(), &CreateJob::progress, this, [this](int done, int total, qint64 doneBytes, qint64 totalBytes) {
        m_progress->setRange(0, total);
        m_progress->setValue(done);
        const double sec = double(QDateTime::currentMSecsSinceEpoch() - m_jobStarted) / 1000.0;
        QString text = QStringLiteral("Считаем хеши: %1 из %2").arg(fmt::bytes(doneBytes), fmt::bytes(totalBytes));
        if (sec > 2 && doneBytes > 0)
            text += QStringLiteral(" · осталось примерно %1").arg(fmt::duration(qint64(sec * double(totalBytes - doneBytes) / double(doneBytes)) + 1));
        m_progressText->setText(text);
    });
    connect(m_job.get(), &CreateJob::finished, this, &CreateTorrentDialog::onHashed);
    setBusy(true);
    m_error->hide();
    m_job->start();
}

void CreateTorrentDialog::onHashed(bool ok, bool cancelled, const QString &error, const QByteArray &torrent)
{
    const QString folder = m_scan.parentDir.size() == 2 ? m_scan.parentDir + QLatin1Char('/') : m_scan.parentDir;
    const int excluded = int(m_scan.files.size()) - m_scan.includedCount;
    m_job.reset();
    setBusy(false);
    updateState();
    if (cancelled) {
        showError(QStringLiteral("Создание прервано. Файл .torrent не сохранён."));
        return;
    }
    if (!ok) {
        showError(error);
        return;
    }
    emit saved(QFileInfo(m_resultPath).absolutePath());

    AddRequest r;
    r.torrentData = torrent;
    r.savePath = folder; // файлы раздаются оттуда, где лежат
    r.start = m_autostart->isChecked();
    r.ownContent = true;
    m_addToken = nextToken();
    m_engine->post([r, t = m_addToken](Engine &e) { e.add(r, t); });

    QString text = r.start ? QStringLiteral("Раздача добавлена в список и начнёт работать сразу после проверки файлов.")
                           : QStringLiteral("Раздача добавлена в список, но не запущена. Запустите её, когда будете готовы.");
    if (excluded > 0)
        text += QStringLiteral(" Не вошло файлов: %1.").arg(excluded);
    m_doneText->setText(text);
    colorize(m_doneText, colors::text);
    m_donePath->setText(QDir::toNativeSeparators(m_resultPath));
    m_copyMagnet->setVisible(!m_resultPrivate);
    m_pages->setCurrentIndex(1);
    resize(width(), px(280));
}

void CreateTorrentDialog::reject()
{
    if (m_job) {
        m_job->cancel();
        return; // окно закроет пользователь, когда хеширование остановится
    }
    QDialog::reject();
}

} // namespace nord::ui
