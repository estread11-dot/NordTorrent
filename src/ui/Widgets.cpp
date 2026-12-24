#include "ui/Widgets.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include "core/DiskProbe.h"
#include "core/Format.h"
#include "ui/Icons.h"
#include "ui/Theme.h"

namespace nord::ui {

RateSpin::RateSpin(QWidget *parent) : QSpinBox(parent)
{
    setRange(0, 2'000'000);
    setSingleStep(50);
    setSuffix(QStringLiteral(" КБ/с"));
    setSpecialValueText(QStringLiteral("0 — неограничено"));
    setGroupSeparatorShown(true);
    setAccelerated(true);
    setMinimumWidth(px(140));
}

FolderEdit::FolderEdit(QWidget *parent) : QWidget(parent), m_combo(new QComboBox), m_delay(new QTimer(this))
{
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(px(8));
    m_combo->setObjectName(QStringLiteral("folderCombo"));
    m_combo->setEditable(true);
    m_combo->setInsertPolicy(QComboBox::NoInsert);
    m_combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_combo->setMinimumContentsLength(24);
    m_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    row->addWidget(m_combo, 1);
    auto *browse = new QToolButton;
    browse->setObjectName(QStringLiteral("folderBrowse"));
    browse->setText(QStringLiteral("…"));
    browse->setToolTip(QStringLiteral("Выбрать папку"));
    browse->setFixedSize(px(28), m_combo->sizeHint().height());
    row->addWidget(browse);

    m_delay->setSingleShot(true);
    m_delay->setInterval(250);
    connect(m_delay, &QTimer::timeout, this, &FolderEdit::probe);
    connect(m_combo, &QComboBox::editTextChanged, this, [this] {
        m_delay->start(250);
        emit changed();
    });
    connect(browse, &QToolButton::clicked, this, [this] {
        QString start = path();
        while (!start.isEmpty() && !QFileInfo::exists(start) && QFileInfo(start).absolutePath() != start)
            start = QFileInfo(start).absolutePath();
        const QString dir = QFileDialog::getExistingDirectory(window(), QStringLiteral("Выберите папку"), start);
        if (!dir.isEmpty())
            setPath(dir);
    });
}

QString FolderEdit::path() const { return QDir::toNativeSeparators(m_combo->currentText().trimmed()); }
bool FolderEdit::isValid() const { return QDir::isAbsolutePath(path()); }
bool FolderEdit::isProbed() const { return !m_probed.isEmpty() && m_probed == path(); }

void FolderEdit::setPath(const QString &p)
{
    m_combo->setEditText(QDir::toNativeSeparators(p));
    m_delay->start(0);
}

void FolderEdit::setRecent(const QStringList &dirs)
{
    const QString keep = m_combo->currentText();
    m_combo->clear();
    for (const QString &d : dirs)
        m_combo->addItem(QDir::toNativeSeparators(d));
    m_combo->setEditText(keep);
}

void FolderEdit::probe()
{
    const QString p = path();
    if (!isValid()) {
        m_probed.clear();
        m_disk = {};
        emit diskChanged();
        return;
    }
    QPointer<FolderEdit> self(this);
    QThreadPool::globalInstance()->start([self, p] {
        const DiskInfo info = probeDisk(p);
        QMetaObject::invokeMethod(qApp, [self, p, info] {
            if (!self || self->path() != p)
                return;
            self->m_probed = p;
            self->m_disk = info;
            emit self->diskChanged();
        }, Qt::QueuedConnection);
    });
}

QString plainTip(const QString &text)
{
    return Qt::mightBeRichText(text) ? QStringLiteral("<span>%1</span>").arg(text.toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>"))) : text;
}

QString *testClipboard = nullptr;
QStringList *testNotices = nullptr;
bool testTray = false;

void copyText(const QString &text)
{
    if (testClipboard)
        *testClipboard = text;
    else
        QApplication::clipboard()->setText(text);
}

QString clipboardText() { return testClipboard ? *testClipboard : QApplication::clipboard()->text(); }

QLabel *mutedLabel(const QString &text, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setTextFormat(Qt::PlainText);
    QPalette pal = l->palette();
    pal.setColor(QPalette::WindowText, colors::textMuted);
    l->setPalette(pal);
    l->setWordWrap(true);
    return l;
}

QLabel *headline(const QString &text, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setTextFormat(Qt::PlainText);
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() + 2);
    f.setWeight(QFont::DemiBold);
    l->setFont(f);
    l->setWordWrap(true);
    return l;
}

BaseDialog::BaseDialog(const QString &title, QWidget *parent) : QDialog(parent)
{
    setWindowTitle(title);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
}

void BaseDialog::resizeToFit(int w, int h)
{
    const QSize area = screen()->availableGeometry().size();
    resize(qMin(w, area.width() * 9 / 10), qMin(h, area.height() * 9 / 10 - 30));
}

static bool isAddress(const QString &line, const QSet<QString> &schemes)
{
    const QUrl url(line, QUrl::StrictMode);
    return url.isValid() && !url.host().isEmpty() && schemes.contains(url.scheme().toLower());
}

QVector<TrackerEntry> parseTrackers(const QString &text, QStringList *bad)
{
    static const QSet<QString> schemes = {QStringLiteral("http"), QStringLiteral("https"), QStringLiteral("udp")};
    QVector<TrackerEntry> out;
    QSet<QString> seen;
    int tier = 0;
    bool gap = false;
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line.isEmpty()) {
            gap = !out.isEmpty();
            continue;
        }
        if (!isAddress(line, schemes)) {
            if (bad)
                *bad << line;
            continue;
        }
        if (seen.contains(line))
            continue;
        seen.insert(line);
        if (gap)
            ++tier;
        gap = false;
        out.push_back({line, tier});
    }
    return out;
}

QString trackersToText(const QVector<TrackerEntry> &trackers)
{
    QString out;
    for (int i = 0; i < trackers.size(); ++i) {
        if (i > 0)
            out += trackers[i].tier != trackers[i - 1].tier ? QStringLiteral("\n\n") : QStringLiteral("\n");
        out += trackers[i].url;
    }
    return out;
}

QStringList parseWebSeeds(const QString &text, QStringList *bad)
{
    static const QSet<QString> schemes = {QStringLiteral("http"), QStringLiteral("https")};
    QStringList out;
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line.isEmpty())
            continue;
        if (isAddress(line, schemes))
            out << line;
        else if (bad)
            *bad << line;
    }
    out.removeDuplicates();
    return out;
}

} // namespace nord::ui
