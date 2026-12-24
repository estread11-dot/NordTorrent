#include "testing/Automation.h"

#include <windows.h>

#include <QAbstractButton>
#include <QAbstractNativeEventFilter>
#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDropEvent>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QSystemTrayIcon>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QTreeView>
#include <QUrl>
#include <QWindow>

#include "app/App.h"
#include "core/Antivirus.h"
#include "core/Engine.h"
#include "core/Format.h"
#include "core/NetAdapters.h"
#include "ui/MainWindow.h"
#include "ui/InfoTab.h"
#include "ui/PiecesMap.h"
#include "ui/PlayerControls.h"
#include "ui/PlayerWindow.h"
#include "ui/TaskModel.h"
#include "ui/TaskTable.h"
#include "ui/Widgets.h"

namespace nord::testing {

static const QString kOption = QStringLiteral("automation");

void addOptions(QCommandLineParser &parser)
{
    parser.addOption(QCommandLineOption(kOption, QStringLiteral("Имя канала управления для проверок."), QStringLiteral("имя")));
    // Размер системного шрифта зависит от настроек компьютера; проверкам вида нужен постоянный.
    const QByteArray size = qgetenv("NORD_TEST_FONT");
    if (!size.isEmpty())
        QApplication::setFont(QFont(QStringLiteral("Segoe UI"), size.toInt()));
}

// Проверки идут на компьютере, за которым в это же время работают или смотрят кино. Поэтому окна
// тестовой сборки ложатся под все остальные, не становятся активными и ничего не озвучивают.
class Quiet : public QObject, public QAbstractNativeEventFilter {
public:
    explicit Quiet(QObject *parent) : QObject(parent)
    {
        qApp->installEventFilter(this);
        qApp->installNativeEventFilter(this);
        QAccessible::installUpdateHandler([](QAccessibleEvent *) {}); // Qt озвучивает через него окна с вопросами
        AttachConsole(ATTACH_PARENT_PROCESS); // иначе каждая запущенная отсюда консольная программа открыла бы чёрное окно
    }
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() == QEvent::Show && o->isWidgetType()) // приходит до того, как окно появится на экране
            if (auto *w = static_cast<QWidget *>(o); w->isWindow() && w->windowHandle()) {
                w->setAttribute(Qt::WA_ShowWithoutActivating);
                w->windowHandle()->setFlag(Qt::WindowDoesNotAcceptFocus);
            }
        return false;
    }
    bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override
    {
        const MSG *m = static_cast<MSG *>(message);
        if (m->message == WM_WINDOWPOSCHANGING && !(GetWindowLongPtrW(m->hwnd, GWL_STYLE) & WS_CHILD)) {
            auto *p = reinterpret_cast<WINDOWPOS *>(m->lParam);
            p->hwndInsertAfter = HWND_BOTTOM;
            p->flags = (p->flags & ~UINT(SWP_NOZORDER)) | SWP_NOACTIVATE;
        }
        return false;
    }
};

// Если программа упала, записывает рядом с профилем, на чём стоял каждый её поток.
static std::wstring crashReport;
static LONG WINAPI onCrash(EXCEPTION_POINTERS *)
{
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const std::wstring folder = std::wstring(exe).substr(0, std::wstring(exe).find_last_of(L'\\'));
    std::wstring command = L"\"" + folder + L"\\stacks.exe\" " + std::to_wstring(GetCurrentProcessId()) + L" \"" + folder + L"\"";
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    const HANDLE file = CreateFileW(crashReport.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW si{sizeof si};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = file;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        WaitForSingleObject(pi.hProcess, 60000);
    return EXCEPTION_CONTINUE_SEARCH;
}

Automation::Automation(const QCommandLineParser &parser, App *app) : m_app(app)
{
    // Проверки никогда не усыпляют и не выключают компьютер по-настоящему.
    app->window()->powerHandler = [this](shell::PowerAction a, QString *) {
        m_power = a == shell::PowerAction::Sleep ? QStringLiteral("sleep") : QStringLiteral("shutdown");
        return true;
    };
    if (!parser.isSet(kOption))
        return;
    new Quiet(this);
    crashReport = (parser.value(QStringLiteral("profile")) + QStringLiteral("/упала.txt")).toStdWString();
    SetUnhandledExceptionFilter(onCrash);
    ui::testClipboard = &m_clipboard;
    ui::testNotices = &m_notices;
    ui::testTray = qEnvironmentVariableIsSet("NORD_TEST_DESKTOP");
    net::testAdapters = qEnvironmentVariable("NORD_TEST_ADAPTERS"); // файл со списком «подключений»
    if (const QString scanner = qEnvironmentVariable("NORD_TEST_SCANNER"); !scanner.isEmpty())
        antivirus::testScanner = scanner.split(QLatin1Char('|')); // программа, отвечающая как защитник Windows
    connect(app->engine(), &Engine::streamOpened, this, [this](quint64 token, const StreamInfo &i, const QString &error) {
        m_streams[QString::number(token)] = QJsonObject{{"key", i.key}, {"url", i.url}, {"name", i.name}, {"size", i.size}, {"error", error}};
    });
    connect(app->engine(), &Engine::streamUpdated, this, [this](const StreamState &s) {
        QJsonArray ready;
        for (const auto &[a, b] : s.ready)
            ready << QJsonArray{a, b};
        m_streamStates[s.key] = QJsonObject{{"done", s.done}, {"size", s.size}, {"ready", ready}, {"waiting", s.waiting}, {"readPos", s.readPos},
                                            {"rate", s.speed}, {"trouble", s.trouble}};
    });
    connect(app->engine(), &Engine::streamClosed, this, [this](const QString &key, const QString &why) { m_streamStates[key] = QJsonObject{{"closed", why}}; });
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs); // окнами выбора папки тоже нужно управлять
    auto *server = new QLocalServer(this);
    server->setSocketOptions(QLocalServer::UserAccessOption);
    connect(server, &QLocalServer::newConnection, this, [this, server] {
        QLocalSocket *s = server->nextPendingConnection();
        connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
        connect(s, &QLocalSocket::readyRead, this, [this, s] {
            while (s->canReadLine()) {
                const QJsonObject reply = handle(QJsonDocument::fromJson(s->readLine()).object());
                s->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
                s->flush();
            }
        });
    });
    server->listen(parser.value(kOption)); // после подписки: о первых подключениях сообщает сама
}

// «окно/элемент» либо просто имя элемента; берётся видимый.
static QWidget *findWidget(const QString &path)
{
    const QStringList parts = path.split(QLatin1Char('/'));
    QList<QWidget *> scope;
    for (QWidget *w : QApplication::topLevelWidgets())
        scope << w;
    for (const QString &name : parts) {
        QList<QWidget *> found;
        for (QWidget *w : std::as_const(scope)) {
            if (w->objectName() == name)
                found << w;
            found << w->findChildren<QWidget *>(name);
        }
        scope = found;
    }
    for (QWidget *w : std::as_const(scope))
        if (w->isVisible())
            return w;
    return scope.value(0);
}

static QJsonObject taskJson(const TaskInfo &t)
{
    return {{"id", t.id}, {"name", t.name}, {"state", fmt::stateText(t)}, {"stateCode", int(t.state)}, {"mode", int(t.mode)},
            {"progress", t.progress}, {"complete", t.complete}, {"reason", t.reason}, {"error", t.errorText}, {"errorKind", int(t.error)},
            {"folder", t.savePath}, {"label", t.label}, {"down", t.downRate}, {"up", t.upRate}, {"downloaded", t.downloaded}, {"uploaded", t.uploaded},
            {"ratio", t.ratio}, {"seeds", t.seedsConnected}, {"peers", t.peersConnected}, {"queue", t.queuePos}, {"wanted", t.wantedSize},
            {"wantedDone", t.wantedDone}, {"size", t.totalSize}, {"private", t.isPrivate}, {"forced", t.forced}, {"downLimit", t.options.downLimit},
            {"upLimit", t.options.upLimit}, {"eta", t.etaSec}, {"online", t.online}, {"completedAt", t.completedAt}, {"seedingSec", t.seedingSec},
            {"watching", t.watching}, {"pieces", t.pieceCount}, {"piecesHave", t.piecesHave}, {"hashFails", t.hashFails}, {"wasted", t.wasted}, {"torrentCopy", t.torrentCopy}};
}

static QJsonArray treeJson(const QAbstractItemModel *m, const QModelIndex &parent = {})
{
    QJsonArray out;
    for (int r = 0; r < m->rowCount(parent); ++r) {
        QJsonArray cells;
        for (int c = 0; c < m->columnCount(parent); ++c)
            cells << m->index(r, c, parent).data().toString();
        const QModelIndex i = m->index(r, 0, parent);
        QJsonObject row{{"cells", cells}};
        if (i.data(Qt::CheckStateRole).isValid())
            row["check"] = i.data(Qt::CheckStateRole).toInt();
        if (m->rowCount(i) > 0)
            row["children"] = treeJson(m, i);
        out << row;
    }
    return out;
}

static QModelIndex findRow(const QAbstractItemModel *m, const QStringList &path)
{
    QModelIndex at;
    for (const QString &name : path) {
        QModelIndex next;
        for (int r = 0; r < m->rowCount(at); ++r)
            if (m->index(r, 0, at).data().toString() == name)
                next = m->index(r, 0, at);
        if (!next.isValid())
            return {};
        at = next;
    }
    return at;
}

QJsonObject Automation::handle(const QJsonObject &q)
{
    const QString cmd = q["cmd"].toString();
    ui::MainWindow *win = m_app->window();
    auto *table = win->findChild<ui::TaskTable *>();
    const auto fail = [](const QString &why) { return QJsonObject{{"ok", false}, {"error", why}}; };
    QJsonObject ok{{"ok", true}};

    if (cmd == "state") {
        QJsonArray tasks;
        for (const TaskInfo &t : win->model()->all())
            tasks << taskJson(t);
        ok["tasks"] = tasks;
        QJsonArray windows;
        for (QWidget *w : QApplication::topLevelWidgets())
            if (w->isVisible() && w->isWindow())
                windows << QJsonObject{{"name", w->objectName()}, {"class", w->metaObject()->className()}, {"title", w->windowTitle()}};
        ok["windows"] = windows;
        ok["power"] = m_power;
        ok["notices"] = QJsonArray::fromStringList(m_notices);
        ok["title"] = win->windowTitle();
        for (const char *n : {"dhtText", "portText", "vpnText", "diskText", "messageText", "downText", "upText", "infoText"})
            if (auto *l = win->findChild<QLabel *>(QLatin1String(n)))
                ok[QLatin1String(n)] = l->text();
        return ok;
    }
    if (cmd == "action") {
        auto *a = win->findChild<QAction *>(q["name"].toString());
        if (!a)
            return fail("нет действия");
        if (!a->isEnabled())
            return fail("действие недоступно");
        QTimer::singleShot(0, a, &QAction::trigger); // окна могут открыть вложенный цикл событий
        return ok;
    }
    if (cmd == "actions") {
        QJsonArray list;
        for (QAction *a : win->actions())
            list << QJsonObject{{"name", a->objectName()}, {"text", a->text()}, {"tip", a->toolTip()}, {"enabled", a->isEnabled()},
                                {"keys", a->shortcut().toString()}, {"icon", !a->icon().isNull()}};
        ok["actions"] = list;
        return ok;
    }
    if (cmd == "select") {
        QStringList ids;
        for (const QJsonValue &v : q["ids"].toArray())
            ids << v.toString();
        if (ids.isEmpty()) table->clearSelection(); else table->selectIds(ids);
        return ok;
    }
    if (cmd == "selected") {
        ok["ids"] = QJsonArray::fromStringList(table->selectedIds());
        ok["scroll"] = table->verticalScrollBar()->value();
        return ok;
    }
    if (cmd == "rows") { // что видно в таблице, по порядку
        QJsonArray rows;
        const QAbstractItemModel *m = table->model();
        for (int r = 0; r < m->rowCount(); ++r) {
            QJsonObject o;
            for (int c = 0; c < m->columnCount(); ++c)
                if (!table->header()->isSectionHidden(c))
                    o[ui::columnTitle(c)] = m->index(r, c).data().toString();
            rows << o;
        }
        ok["rows"] = rows;
        return ok;
    }
    if (cmd == "resize") {
        win->showNormal();
        win->resize(q["w"].toInt(), q["h"].toInt());
        return ok;
    }
    if (cmd == "openStream") { // ответ появится в streams под этим номером
        const quint64 token = 1'000'000 + ++m_streamCount;
        const QString id = q["id"].toString();
        const int file = q["file"].toInt();
        m_app->engine()->post([=](Engine &e) { e.openStream(id, file, token, true); });
        ok["token"] = QString::number(token);
        return ok;
    }
    if (cmd == "closeStream") {
        m_app->engine()->post([key = q["key"].toString()](Engine &e) { e.closeStream(key); });
        return ok;
    }
    if (cmd == "watch") {
        const QString id = q["id"].toString();
        QTimer::singleShot(0, win, [win, id, file = q["file"].toInt(-1)] { win->watch(id, file); });
        return ok;
    }
    if (cmd == "player") { // что показывает встроенный плеер
        ui::PlayerWindow *p = nullptr;
        for (QWidget *w : QApplication::topLevelWidgets())
            if (auto *candidate = qobject_cast<ui::PlayerWindow *>(w))
                p = candidate;
        if (!p)
            return fail("плеер не открыт");
        static const char *phases[] = {"idle", "opening", "ready", "ended", "failed"};
        const QImage frame = q["frame"].isString() || q["code"].toBool() ? p->frame() : QImage();
        if (q["frame"].isString() && !frame.save(q["frame"].toString()))
            return fail("кадра нет");
        if (!frame.isNull()) { // номер кадра, записанный в верхней полосе ролика
            int code = 0;
            for (int i = 0; i < 16; ++i)
                code = code * 2 + (qGray(frame.pixel((2 * i + 1) * frame.width() / 32, frame.height() / 6)) > 128);
            ok["code"] = code;
            ok["frameSize"] = QJsonArray{frame.width(), frame.height()};
        }
        ok["phase"] = QLatin1String(phases[int(p->phase())]);
        ok["position"] = p->position();
        ok["duration"] = p->duration();
        ok["buffering"] = p->buffering();
        ok["wantsPlay"] = p->wantsPlay();
        ok["file"] = p->currentFile();
        ok["subtitle"] = p->subtitleText();
        ok["title"] = p->windowTitle();
        ok["full"] = p->isFullScreen();
        ok["rect"] = QJsonArray{p->x(), p->y(), p->width(), p->height()};
        return ok;
    }
    if (cmd == "streams") {
        ok["opened"] = m_streams;
        ok["states"] = m_streamStates;
        return ok;
    }
    if (cmd == "clipboard") {
        ok["text"] = m_clipboard;
        return ok;
    }
    if (cmd == "drop") {
        QMimeData mime;
        QList<QUrl> urls;
        for (const QJsonValue &v : q["paths"].toArray())
            urls << QUrl::fromLocalFile(v.toString());
        if (!urls.isEmpty()) mime.setUrls(urls);
        if (q.contains("text")) mime.setText(q["text"].toString());
        const QPointF pos = win->rect().center();
        QDragEnterEvent enter(pos.toPoint(), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(win, &enter);
        if (!enter.isAccepted())
            return fail("перетаскивание не принято");
        QDropEvent drop(pos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(win, &drop);
        return ok;
    }
    if (cmd == "box") { // текст и кнопки окна с вопросом
        auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!box)
            return fail("вопроса нет");
        QJsonArray buttons;
        for (QAbstractButton *b : box->buttons())
            buttons << b->text().remove('&');
        ok["text"] = box->text();
        ok["buttons"] = buttons;
        if (!q.contains("press"))
            return ok;
        for (QAbstractButton *b : box->buttons())
            if (q["press"].toString() == b->text().remove('&')) {
                QTimer::singleShot(0, b, &QAbstractButton::click);
                return ok;
            }
        return fail("в вопросе нет такой кнопки, есть: " + QJsonDocument(buttons).toJson(QJsonDocument::Compact));
    }
    if (cmd == "menubar") { // открыть меню окна по номеру
        QAction *a = win->menuBar()->actions().value(q["index"].toInt());
        if (!a || !a->menu())
            return fail("нет такого меню");
        QTimer::singleShot(0, win, [win, a] { win->menuBar()->setActiveAction(a); });
        return ok;
    }
    if (cmd == "grabmenu") {
        QWidget *m = QApplication::activePopupWidget();
        return m && m->grab().save(q["path"].toString()) ? ok : fail("меню не открыто");
    }
    if (cmd == "tray") { // значок возле часов: щелчок по нему или выбор в его меню
        auto *icon = win->findChild<QSystemTrayIcon *>();
        ok["visible"] = icon->isVisible();
        if (q["click"].toBool())
            QTimer::singleShot(0, icon, [icon] { emit icon->activated(QSystemTrayIcon::Trigger); });
        if (q["message"].toBool()) // щелчок по уведомлению
            QTimer::singleShot(0, icon, [icon] { emit icon->messageClicked(); });
        QJsonArray items;
        for (QAction *a : icon->contextMenu()->actions()) {
            if (a->isSeparator()) continue;
            const QString text = a->text().remove('&');
            items << text;
            if (q["choose"].toString() == text)
                QTimer::singleShot(0, a, &QAction::trigger);
        }
        ok["items"] = items;
        return ok;
    }
    if (cmd == "menu") { // открытое всплывающее меню
        auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!m)
            return fail("меню не открыто");
        QJsonArray items;
        for (QAction *a : m->actions()) {
            if (a->isSeparator()) continue;
            const QString text = a->text().remove('&').replace(QChar(0x00A0), ' ');
            items << QJsonObject{{"text", text}, {"enabled", a->isEnabled()}, {"checked", a->isChecked()}, {"submenu", a->menu() != nullptr}};
            if (q["choose"].toString() == text) {
                if (a->menu()) { // вложенное меню раскрываем, остальное выбираем
                    m->setActiveAction(a);
                    continue;
                }
                QTimer::singleShot(0, a, [a, m] { m->close(); a->trigger(); });
            }
        }
        if (q["close"].toBool()) QTimer::singleShot(0, m, &QWidget::close);
        ok["items"] = items;
        return ok;
    }

    QWidget *w = findWidget(q["widget"].toString());
    if (!w)
        return fail("нет элемента " + q["widget"].toString());
    if (cmd == "get") {
        ok["visible"] = w->isVisible();
        ok["enabled"] = w->isEnabled();
        ok["class"] = w->metaObject()->className();
        ok["rect"] = QJsonArray{w->x(), w->y(), w->width(), w->height()};
        if (auto *l = qobject_cast<QLabel *>(w)) ok["text"] = l->text();
        if (auto *l = qobject_cast<QLineEdit *>(w)) ok["text"] = l->text();
        if (auto *l = qobject_cast<QPlainTextEdit *>(w)) ok["text"] = l->toPlainText();
        if (auto *l = qobject_cast<QAbstractButton *>(w)) { ok["text"] = l->text(); ok["checked"] = l->isChecked(); }
        if (auto *l = qobject_cast<QComboBox *>(w)) ok["text"] = l->currentText();
        if (auto *l = qobject_cast<QSpinBox *>(w)) ok["value"] = l->value();
        if (auto *l = qobject_cast<QSplitter *>(w)) ok["sizes"] = QJsonArray::fromVariantList([&] { QVariantList v; for (int s : l->sizes()) v << s; return v; }());
        if (auto *l = qobject_cast<QTabWidget *>(w)) ok["value"] = l->currentIndex();
        if (auto *l = qobject_cast<QSlider *>(w)) ok["value"] = l->value();
        if (auto *l = qobject_cast<ui::SeekBar *>(w)) { ok["value"] = l->position(); ok["maximum"] = l->duration(); }
        if (w->objectName() == "playerStatus") ok["text"] = w->accessibleName();
        if (auto *l = qobject_cast<QListWidget *>(w)) { QJsonArray a; for (int i = 0; i < l->count(); ++i) a << l->item(i)->text(); ok["items"] = a; }
        if (auto *l = qobject_cast<QTreeView *>(w)) ok["rows"] = treeJson(l->model());
        if (auto *l = qobject_cast<ui::PiecesMap *>(w)) ok["pieces"] = QString::fromLatin1(l->pieces().toHex());
        return ok;
    }
    if (cmd == "set") {
        const QJsonValue v = q["value"];
        if (auto *l = qobject_cast<QLineEdit *>(w)) { l->setText(v.toString()); emit l->textEdited(v.toString()); }
        else if (auto *p = qobject_cast<QPlainTextEdit *>(w)) p->setPlainText(v.toString());
        else if (auto *c = qobject_cast<QComboBox *>(w)) { if (v.isString()) c->setEditText(v.toString()); else c->setCurrentIndex(v.toInt());
            if (q["chosen"].toBool()) QTimer::singleShot(0, c, [c] { emit c->activated(c->currentIndex()); }); }
        else if (auto *b = qobject_cast<QAbstractButton *>(w)) b->setChecked(v.toBool());
        else if (auto *s = qobject_cast<QSpinBox *>(w)) s->setValue(v.toInt());
        else if (auto *d = qobject_cast<QDoubleSpinBox *>(w)) d->setValue(v.toDouble());
        else if (auto *t = qobject_cast<QTabWidget *>(w)) t->setCurrentIndex(v.toInt());
        else if (auto *sl = qobject_cast<QSlider *>(w)) sl->setValue(v.toInt());
        else if (auto *li = qobject_cast<QListWidget *>(w)) li->setCurrentRow(v.toInt());
        else return fail("этому элементу нельзя задать значение");
        return ok;
    }
    if (cmd == "click") { // настоящий щелчок мышью по видимой кнопке
        if (!w->isVisible() || !w->isEnabled())
            return fail("элемент не виден или недоступен");
        // Как и у живого пользователя: пока поверх открыт вопрос, остальные окна не нажимаются.
        if (const QWidget *modal = QApplication::activeModalWidget(); modal && modal != w->window() && !modal->isAncestorOf(w->window()) && !w->window()->isAncestorOf(modal->window()))
            return fail("сначала нужно закрыть окно «" + modal->windowTitle() + "»");
        if (const QWidget *modal = QApplication::activeModalWidget(); modal && modal != w->window() && modal->parentWidget() && modal->parentWidget()->window() == w->window())
            return fail("сначала нужно ответить на вопрос поверх окна");
        const auto button = q["right"].toBool() ? Qt::RightButton : Qt::LeftButton;
        QTimer::singleShot(0, w, [w, button, share = q["at"].toDouble(-1)] {
            if (button == Qt::RightButton) {
                QPoint at = w->rect().center();
                QWidget *target = w;
                if (auto *v = qobject_cast<QAbstractItemView *>(w)) {
                    target = v->viewport();
                    if (v->currentIndex().isValid())
                        at = v->visualRect(v->currentIndex()).center();
                }
                QContextMenuEvent e(QContextMenuEvent::Mouse, at, target->mapToGlobal(at));
                QApplication::sendEvent(target, &e);
            } else if (share >= 0) { // доля ширины: место на полосе времени
                QTest::mouseClick(w, button, Qt::NoModifier, QPoint(qRound(w->width() * share), w->height() / 2));
            } else {
                QTest::mouseClick(w, button);
            }
        });
        return ok;
    }
    if (cmd == "row") { // выбрать строку верхнего уровня в дереве
        auto *v = qobject_cast<QTreeView *>(w);
        if (!v)
            return fail("это не дерево");
        QModelIndex at = v->model()->index(q["value"].toInt(), 0, v->rootIndex());
        if (q.contains("child"))
            at = v->model()->index(q["child"].toInt(), 0, at);
        v->setCurrentIndex(at);
        return ok;
    }
    if (cmd == "close") {
        QTimer::singleShot(0, w, &QWidget::close);
        return ok;
    }
    if (cmd == "key") {
        if (auto *v = qobject_cast<QAbstractItemView *>(w)) v->setFocus();
        const QKeySequence seq(q["key"].toString());
        // Сочетания клавиш Qt отдаёт только активному окну, а окна проверок активными не бывают.
        if (w->window() == win && !win->isActiveWindow() && !qobject_cast<QLineEdit *>(w))
            for (QAction *a : win->actions())
                if (a->isEnabled() && a->shortcuts().contains(seq)) {
                    QTimer::singleShot(0, a, &QAction::trigger);
                    return ok;
                }
        QTimer::singleShot(0, w, [w, seq] { QTest::keyClick(w, seq[0].key(), seq[0].keyboardModifiers()); });
        return ok;
    }
    if (cmd == "check") { // галочка файла в дереве
        auto *v = qobject_cast<QTreeView *>(w);
        QStringList path;
        for (const QJsonValue &p : q["path"].toArray()) path << p.toString();
        const QModelIndex i = v ? findRow(v->model(), path) : QModelIndex();
        if (!i.isValid())
            return fail("нет строки");
        v->model()->setData(i, q["value"].toBool() ? Qt::Checked : Qt::Unchecked, Qt::CheckStateRole);
        return ok;
    }
    if (cmd == "grab") {
        return w->grab().save(q["path"].toString()) ? ok : fail("снимок не сохранён");
    }
    if (cmd == "hwnd") {
        const auto hwnd = HWND(w->window()->winId());
        if (q["active"].toBool()) { // для снимков: окно выглядит так, будто им сейчас пользуются
            QT_IGNORE_DEPRECATIONS(QApplication::setActiveWindow(w->window());)
            SendMessageW(hwnd, WM_NCACTIVATE, TRUE, 0);
        }
        ok["hwnd"] = QString::number(quint64(hwnd));
        return ok;
    }
    return fail("неизвестная команда " + cmd);
}

} // namespace nord::testing
