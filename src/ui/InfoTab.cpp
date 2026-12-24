#include "ui/InfoTab.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QGridLayout>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QToolTip>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

#include "core/Format.h"
#include "ui/Delegates.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"

namespace nord::ui {

// ---------------------------------------------------------------- Полосы частей

PieceBar::PieceBar(Kind kind, QWidget *parent) : QWidget(parent), m_kind(kind)
{
    setObjectName(kind == Have ? QStringLiteral("haveBar") : QStringLiteral("availBar"));
    setAccessibleName(kind == Have ? QStringLiteral("Полученные части") : QStringLiteral("Доступность частей"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMouseTracking(true);
}

QSize PieceBar::sizeHint() const { return {px(300), fontMetrics().height()}; }

void PieceBar::setPieces(const QByteArray &pieces)
{
    if (m_pieces == pieces)
        return;
    m_pieces = pieces;
    update();
}

void PieceBar::setAvailability(const QVector<int> &avail)
{
    if (m_avail == avail)
        return;
    m_avail = avail;
    update();
}

void PieceBar::setProgress(double f)
{
    if (qFuzzyCompare(m_progress + 1, f + 1))
        return;
    m_progress = f;
    update();
}

void PieceBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    QRect r = rect();
    p.fillRect(r, QColor(0xA8, 0xAA, 0xB4));
    r.adjust(1, 1, -1, -1);
    if (m_kind == Have) {
        const int line = qMax(3, px(3));
        p.fillRect(QRect(r.left(), r.top(), r.width(), line), QColor(0xE4, 0xE4, 0xF2));
        p.fillRect(QRectF(r.left(), r.top(), r.width() * qBound(0.0, m_progress, 1.0), line), colors::progressLine);
        r.setTop(r.top() + line);
        paintPieces(&p, r, m_pieces, 0, int(m_pieces.size()));
        return;
    }
    p.fillRect(r, colors::pieceEmpty);
    const int n = int(m_avail.size());
    if (n == 0 || r.width() <= 0)
        return;
    // Чем больше копий у участников, тем насыщеннее цвет; даже одна копия должна быть заметна.
    const int w = qMax(1, int(r.width() * devicePixelRatioF()));
    const int peak = std::max(1, *std::max_element(m_avail.cbegin(), m_avail.cend()));
    QImage img(w, 1, QImage::Format_ARGB32_Premultiplied);
    for (int x = 0; x < w; ++x) {
        const int a = int(qint64(x) * n / w);
        const int b = std::max(a + 1, int(qint64(x + 1) * n / w));
        double sum = 0;
        for (int i = a; i < b; ++i)
            sum += m_avail.at(i) > 0 ? 0.35 + 0.65 * m_avail.at(i) / peak : 0.0;
        QColor c = colors::upBar;
        c.setAlphaF(float(sum / (b - a)));
        img.setPixelColor(x, 0, c);
    }
    p.drawImage(r, img);
}

void PieceBar::mouseMoveEvent(QMouseEvent *e)
{
    const int n = m_kind == Have ? int(m_pieces.size()) : int(m_avail.size());
    if (n == 0 || width() < 3)
        return;
    const int i = qBound(0, int(qint64(e->pos().x()) * n / width()), n - 1);
    QString text;
    if (m_kind == Have) {
        static const char *names[] = {"ещё не получена", "получена и проверена", "загружается", "не выбрана"};
        text = QStringLiteral("Часть %1 из %2: %3").arg(i + 1).arg(n).arg(QString::fromUtf8(names[int(m_pieces.at(i))]));
    } else {
        text = m_avail.at(i) > 0 ? QStringLiteral("Часть %1 есть у участников: %2").arg(i + 1).arg(m_avail.at(i))
                                 : QStringLiteral("Части %1 нет ни у кого из подключённых").arg(i + 1);
    }
    QToolTip::showText(e->globalPosition().toPoint(), text, this);
}

// ---------------------------------------------------------------- Сетка полей

namespace {

// Значение можно выделить и скопировать. Адрес из описания открывается только по команде.
class ValueLabel : public QLabel {
public:
    using QLabel::QLabel;

protected:
    void contextMenuEvent(QContextMenuEvent *e) override
    {
        if (text().isEmpty())
            return;
        QMenu menu(this);
        menu.addAction(hasSelectedText() ? QStringLiteral("Копировать выделенное") : QStringLiteral("Копировать"), this,
                       [this] { copyText(hasSelectedText() ? selectedText() : text()); });
        static const QRegularExpression link(QStringLiteral("https?://[^\\s\"<>]+"), QRegularExpression::CaseInsensitiveOption);
        const auto m = link.match(text());
        if (m.hasMatch()) {
            const QUrl url(m.captured(), QUrl::StrictMode);
            menu.addAction(QStringLiteral("Открыть ссылку в браузере…"), this, [this, url] {
                if (QMessageBox::question(window(), QStringLiteral("Открыть ссылку"),
                                          QStringLiteral("Адрес взят из описания торрента. Открыть его в браузере?\n\n%1").arg(url.toString()))
                    == QMessageBox::Yes)
                    QDesktopServices::openUrl(url);
            })->setEnabled(url.isValid());
        }
        menu.exec(e->globalPos());
    }
};

} // namespace

FieldGrid::FieldGrid(const QString &title, int columns, QWidget *parent) : QWidget(parent), m_title(new QLabel(title, this)), m_columns(columns)
{
    QFont f = font();
    f.setBold(true);
    m_title->setFont(f);
}

QSize FieldGrid::sizeHint() const { return {px(300), m_height}; }

QLabel *FieldGrid::add(const QString &name, bool wholeRow)
{
    auto *n = new QLabel(name + QLatin1Char(':'), this);
    auto *v = new ValueLabel(this);
    v->setTextFormat(Qt::PlainText); // описание приходит извне: разметка не исполняется
    v->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->setCursor(Qt::ArrowCursor);
    m_fields.push_back({n, v, wholeRow});
    return v;
}

void FieldGrid::arrange()
{
    const int gap = px(8), left = px(8);
    const int rowH = fontMetrics().height() + px(3);
    int widest = 0;
    for (const Field &f : std::as_const(m_fields))
        widest = qMax(widest, f.name->sizeHint().width());
    const int valueMin = fontMetrics().horizontalAdvance(QStringLiteral("подключены 88 из 88 (всего 8888)"));
    const int avail = qMax(1, width() - left * 2);
    int cols = m_columns;
    while (cols > 1 && avail < cols * (widest + gap + valueMin + gap))
        --cols;

    // Сначала раскладываем поля по клеткам, затем узнаём ширину подписей в каждой колонке.
    struct Place { int row, col; };
    QVector<Place> places;
    int row = 0, col = 0;
    for (const Field &f : std::as_const(m_fields)) {
        if (f.wholeRow && col > 0) {
            ++row;
            col = 0;
        }
        places.push_back({row, col});
        if (f.wholeRow || ++col == cols) {
            ++row;
            col = 0;
        }
    }
    const int rows = col > 0 ? row + 1 : row;
    QVector<int> nameW(cols, 0);
    for (int i = 0; i < m_fields.size(); ++i)
        nameW[places[i].col] = qMax(nameW[places[i].col], m_fields[i].name->sizeHint().width());

    m_title->setGeometry(left, px(4), avail, rowH);
    const int top = px(4) + rowH + px(2);
    const int colW = avail / cols;
    bool tailPlaced = false;
    for (int i = 0; i < m_fields.size(); ++i) {
        const Field &f = m_fields[i];
        const int x = left + places[i].col * colW, y = top + places[i].row * rowH;
        const int nw = nameW[places[i].col] + gap;
        int vw = (f.wholeRow ? avail : colW) - nw - gap;
        f.name->setGeometry(x, y, nw, rowH);
        if (f.wholeRow && !tailPlaced && m_tail && !m_tail->isHidden()) {
            tailPlaced = true;
            const QSize s = m_tail->sizeHint();
            // Кнопка стоит сразу за текстом, а не у дальнего края окна.
            const int textW = qMin(f.value->sizeHint().width() + gap, vw - s.width() - gap);
            m_tail->setGeometry(x + nw + textW, y + (rowH - s.height()) / 2, s.width(), s.height());
            vw = textW;
        }
        f.value->setGeometry(x + nw, y, qMax(10, vw), rowH);
        const bool cut = f.value->sizeHint().width() > vw;
        f.value->setToolTip(cut ? plainTip(f.value->text()) : QString());
    }
    const int h = top + rows * rowH + px(4);
    if (h != m_height) {
        m_height = h;
        setMinimumHeight(h);
        updateGeometry();
    }
}

void FieldGrid::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    arrange();
}

// ---------------------------------------------------------------- Вкладка

InfoTab::InfoTab(QWidget *parent)
    : QWidget(parent), m_have(new PieceBar(PieceBar::Have)), m_avail(new PieceBar(PieceBar::Availability)), m_haveText(new QLabel), m_availText(new QLabel),
      m_bars(new QWidget), m_scroll(new QScrollArea), m_transfer(new FieldGrid(QStringLiteral("Параметры передачи:"), 3)),
      m_general(new FieldGrid(QStringLiteral("Общие"), 2)), m_relocate(new QPushButton(QStringLiteral("Указать папку…"), m_transfer))
{
    setObjectName(QStringLiteral("infoTab"));
    QPalette pal = palette();
    pal.setColor(QPalette::Window, colors::panel);
    setPalette(pal);
    setAutoFillBackground(true);

    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    auto *grid = new QGridLayout(m_bars);
    grid->setContentsMargins(px(8), px(4), px(8), px(4));
    grid->setHorizontalSpacing(px(6));
    grid->setVerticalSpacing(px(2));
    grid->addWidget(new QLabel(QStringLiteral("Загружено:")), 0, 0);
    grid->addWidget(m_have, 0, 1);
    grid->addWidget(m_haveText, 0, 2);
    grid->addWidget(new QLabel(QStringLiteral("Доступно:")), 1, 0);
    grid->addWidget(m_avail, 1, 1);
    grid->addWidget(m_availText, 1, 2);
    grid->setColumnStretch(1, 1);
    for (QLabel *t : {m_haveText, m_availText}) {
        t->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        t->setMinimumWidth(fontMetrics().horizontalAdvance(QStringLiteral("100,0 %")) + 2);
    }
    m_haveText->setObjectName(QStringLiteral("haveText"));
    m_availText->setObjectName(QStringLiteral("availText"));
    m_availText->setToolTip(QStringLiteral("Сколько полных копий есть у подключённых участников, не считая вас"));
    l->addWidget(m_bars);
    auto *line = new QFrame;
    line->setFixedHeight(1);
    line->setStyleSheet(QStringLiteral("background:#A8AAB4"));
    l->addWidget(line);

    auto *body = new QWidget;
    auto *b = new QVBoxLayout(body);
    b->setContentsMargins(0, 0, 0, 0);
    b->setSpacing(0);
    b->addWidget(m_transfer);
    b->addWidget(m_general);
    b->addStretch(1);
    body->setPalette(pal);
    body->setAutoFillBackground(true);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setWidget(body);
    l->addWidget(m_scroll, 1);

    field(m_transfer, "elapsed", QStringLiteral("Прошло"));
    field(m_transfer, "eta", QStringLiteral("Осталось"));
    field(m_transfer, "wasted", QStringLiteral("Потеряно"));
    field(m_transfer, "downloaded", QStringLiteral("Загружено"));
    field(m_transfer, "uploaded", QStringLiteral("Отдано"));
    field(m_transfer, "seeds", QStringLiteral("Сидов"));
    field(m_transfer, "downRate", QStringLiteral("Приём"));
    field(m_transfer, "upRate", QStringLiteral("Отдача"));
    field(m_transfer, "peers", QStringLiteral("Пиры"));
    field(m_transfer, "downLimit", QStringLiteral("Лимит приёма"));
    field(m_transfer, "upLimit", QStringLiteral("Лимит отдачи"));
    field(m_transfer, "ratio", QStringLiteral("Соотношение"));
    field(m_transfer, "state", QStringLiteral("Состояние"), true);
    m_transfer->setTail(m_relocate);

    field(m_general, "path", QStringLiteral("Расположение"), true);
    field(m_general, "size", QStringLiteral("Общий объём"));
    field(m_general, "pieces", QStringLiteral("Частей"));
    field(m_general, "created", QStringLiteral("Создан"));
    field(m_general, "creator", QStringLiteral("Создано"));
    field(m_general, "added", QStringLiteral("Добавлен"));
    field(m_general, "completed", QStringLiteral("Завершён"));
    field(m_general, "type", QStringLiteral("Доступ"));
    field(m_general, "seedTime", QStringLiteral("Время раздачи"));
    field(m_general, "scan", QStringLiteral("Антивирус"), true);
    field(m_general, "hash", QStringLiteral("Хеш"), true);
    field(m_general, "comment", QStringLiteral("Описание"), true);

    m_relocate->setObjectName(QStringLiteral("relocateButton"));
    m_relocate->hide();
    connect(m_relocate, &QPushButton::clicked, this, &InfoTab::relocateRequested);
    showTask(nullptr);
}

QLabel *InfoTab::field(FieldGrid *grid, const char *key, const QString &name, bool wholeRow)
{
    QLabel *v = grid->add(name, wholeRow);
    v->setObjectName(QStringLiteral("info_%1").arg(QLatin1String(key)));
    m_values.insert(QLatin1String(key), v);
    return v;
}

int InfoTab::fullHeight() const { return m_bars->sizeHint().height() + 1 + m_transfer->sizeHint().height() + m_general->sizeHint().height(); }

void InfoTab::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    m_transfer->arrange();
    m_general->arrange();
}

void InfoTab::set(const char *key, const QString &text)
{
    QLabel *l = m_values.value(QLatin1String(key));
    if (l->text() != text) // лишняя перерисовка сбросила бы выделенный мышью текст
        l->setText(text);
}

void InfoTab::paint(const char *key, const QColor &color)
{
    QLabel *l = m_values.value(QLatin1String(key));
    if (l->palette().color(QPalette::WindowText) == color)
        return;
    QPalette p = l->palette();
    p.setColor(QPalette::WindowText, color);
    l->setPalette(p);
}

void InfoTab::showPieces(const QByteArray &pieces, const QVector<int> &avail, double copies)
{
    m_have->setPieces(pieces);
    m_avail->setAvailability(avail);
    m_availText->setText(pieces.isEmpty() ? QString() : QLocale(QLocale::Russian).toString(copies, 'f', 3));
}

void InfoTab::showTask(const TaskInfo *t)
{
    if (!t) {
        for (QLabel *v : std::as_const(m_values))
            v->clear();
        m_haveText->clear();
        m_have->setProgress(0);
        showPieces({}, {}, 0);
        m_relocate->hide();
        m_transfer->arrange();
        m_general->arrange();
        return;
    }
    const QLocale ru(QLocale::Russian);
    const double done = t->wantedSize > 0 ? double(t->wantedDone) / double(t->wantedSize) : 0;
    m_have->setProgress(done);
    m_haveText->setText(fmt::percent(done));

    const QString inf = QStringLiteral("∞");
    const auto connected = [](int now, int known, int total) {
        return QStringLiteral("подключены %1 из %2 (всего %3)").arg(now).arg(qMax(now, known)).arg(qMax(0, total));
    };
    set("elapsed", fmt::duration(t->activeSec));
    set("eta", t->complete ? QStringLiteral("—") : fmt::duration(t->etaSec));
    set("wasted", QStringLiteral("%1 (ошибок хеша: %2)").arg(fmt::bytes(t->wasted)).arg(t->hashFails));
    set("downloaded", fmt::bytes(t->downloaded));
    set("uploaded", fmt::bytes(t->uploaded));
    set("seeds", connected(t->seedsConnected, t->seedsKnown, t->seedsScraped));
    set("downRate", QStringLiteral("%1 (средняя %2)").arg(fmt::rateOrZero(t->downRate), fmt::rateOrZero(t->avgDown)));
    set("upRate", QStringLiteral("%1 (средняя %2)").arg(fmt::rateOrZero(t->upRate), fmt::rateOrZero(t->avgUp)));
    set("peers", connected(t->peersConnected, t->peersKnown, t->peersScraped));
    set("downLimit", t->options.downLimit > 0 ? fmt::rateOrZero(t->options.downLimit) : inf);
    set("upLimit", t->options.upLimit > 0 ? fmt::rateOrZero(t->options.upLimit) : inf);
    set("ratio", fmt::ratio(t->ratio));
    QString state = fmt::stateText(*t);
    if (!t->reason.isEmpty())
        state += QStringLiteral(". ") + t->reason;
    set("state", state);
    paint("state", t->error != ErrorKind::None ? colors::error : colors::text);
    m_relocate->setVisible(t->error == ErrorKind::MissingFolder);

    // Для папки показываем её саму, для одиночного файла — полный путь к нему.
    const QString top = t->meta->files.isEmpty() ? QString() : t->meta->files.first().path.section(QLatin1Char('/'), 0, 0);
    set("path", QDir::toNativeSeparators(QDir(t->savePath).filePath(top)));
    QString size = QStringLiteral("%1 (%2 готово)").arg(fmt::bytes(t->wantedSize), fmt::bytes(t->wantedDone));
    if (t->wantedSize != t->totalSize)
        size += QStringLiteral(" (%1 всего)").arg(fmt::bytes(t->totalSize));
    set("size", size);
    set("pieces", QStringLiteral("%1 × %2 (загружено %3)").arg(ru.toString(t->pieceCount), fmt::bytes(t->pieceLength), ru.toString(t->piecesHave)));
    set("created", t->meta->created.isValid() ? t->meta->created.toString(QStringLiteral("dd.MM.yyyy H:mm:ss")) : QStringLiteral("—"));
    set("creator", t->meta->creator.isEmpty() ? QStringLiteral("—") : t->meta->creator.simplified());
    set("added", QDateTime::fromSecsSinceEpoch(t->addedAt).toString(QStringLiteral("dd.MM.yyyy H:mm:ss")));
    set("completed", t->completedAt > 0 ? QDateTime::fromSecsSinceEpoch(t->completedAt).toString(QStringLiteral("dd.MM.yyyy H:mm:ss"))
                                        : QStringLiteral("Не завершён"));
    set("type", t->isPrivate ? QStringLiteral("приватный, только через трекер") : QStringLiteral("публичный"));
    set("seedTime", t->seedingSec > 0 ? fmt::duration(t->seedingSec) : QStringLiteral("—"));
    set("scan", fmt::scanText(t->scan));
    paint("scan", t->scan.state == ScanInfo::Threat ? colors::error : colors::text);
    set("hash", (t->hashV1.isEmpty() ? t->hashV2 : t->hashV1).toUpper());
    set("comment", t->comment.simplified());
    m_transfer->arrange();
    m_general->arrange();
}

} // namespace nord::ui
