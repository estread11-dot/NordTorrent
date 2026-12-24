#include "ui/HelpDialogs.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QPushButton>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include "core/Version.h"
#include "ui/Icons.h"
#include "ui/Theme.h"

namespace nord::ui {

static QTextBrowser *markdownView(const QString &resource)
{
    auto *v = new QTextBrowser;
    v->setOpenLinks(false); // программа сама ничего в браузере не открывает
    v->setFrameShape(QFrame::NoFrame);
    QFile f(resource);
    if (f.open(QIODevice::ReadOnly))
        v->setMarkdown(QString::fromUtf8(f.readAll()));
    v->document()->setDocumentMargin(14);
    return v;
}

HelpDialog::HelpDialog(Topic topic, QWidget *parent)
    : BaseDialog(topic == Guide ? QStringLiteral("Как пользоваться NordTorrent") : QStringLiteral("Типичные вопросы и ответы"), parent)
{
    setObjectName(QStringLiteral("helpDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto *l = new QVBoxLayout(this);
    l->addWidget(markdownView(topic == Guide ? QStringLiteral(":/help.md") : QStringLiteral(":/faq.md")));
    auto *box = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    l->addWidget(box);
    resizeToFit(px(680), px(600));
}

AboutDialog::AboutDialog(QWidget *parent) : BaseDialog(QStringLiteral("О программе"), parent)
{
    setObjectName(QStringLiteral("aboutDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto *l = new QVBoxLayout(this);
    auto *top = new QHBoxLayout;
    auto *logo = new QLabel;
    QPixmap pm = appPixmap(qRound(px(56) * devicePixelRatioF()));
    pm.setDevicePixelRatio(devicePixelRatioF());
    logo->setPixmap(pm);
    top->addWidget(logo, 0, Qt::AlignTop);
    auto *text = new QVBoxLayout;
    text->addWidget(headline(QStringLiteral("NordTorrent %1").arg(QStringLiteral(NORD_VERSION))));
    text->addWidget(mutedLabel(QStringLiteral("Торрент-клиент для Windows. Без рекламы, телеметрии и фоновых служб.")));
    top->addLayout(text, 1);
    l->addLayout(top);
    l->addWidget(markdownView(QStringLiteral(":/licenses.md")), 1);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Close);
    const QString dir = QCoreApplication::applicationDirPath() + QStringLiteral("/licenses");
    if (QFileInfo(dir).isDir()) {
        QPushButton *b = box->addButton(QStringLiteral("Открыть тексты лицензий"), QDialogButtonBox::ActionRole);
        connect(b, &QPushButton::clicked, this, [dir] { QDesktopServices::openUrl(QUrl::fromLocalFile(dir)); });
    }
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    l->addWidget(box);
    resizeToFit(px(620), px(480));
}

} // namespace nord::ui
