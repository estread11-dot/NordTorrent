#pragma once
#include "core/Settings.h"
#include "ui/Widgets.h"

#include <functional>

class QCheckBox;
class QGroupBox;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace nord {
class Engine;
}

namespace nord::ui {

class ClassicTree;

// Строка раздела «Папки»: галочка, под ней путь и кнопка «…». Пока галочка снята,
// путь недоступен.
class FolderOption : public QWidget {
    Q_OBJECT
public:
    FolderOption(const QString &name, const QString &text, QWidget *beside = nullptr, QWidget *parent = nullptr);
    void set(bool on, const QString &path);
    bool isOn() const;
    QString path() const;
    QCheckBox *box() const { return m_on; }
    QLineEdit *edit() const { return m_path; }

private:
    QCheckBox *m_on;
    QLineEdit *m_path;
    QToolButton *m_browse;
    QWidget *m_beside;
};

// Окно «Настройки» (Ctrl+P): разделы слева, синяя полоса с названием раздела справа.
class SettingsDialog : public BaseDialog {
    Q_OBJECT
public:
    // Порядок совпадает с порядком создания страниц.
    enum Page { General, Interface, Folders, Connection, Speed, BitTorrent, Traffic, Queue, Scheduler, Playback, Labels, Advanced, Extras, Cache, Programs };

    SettingsDialog(Engine *engine, const Settings &settings, const SessionStats &stats, QWidget *parent);
    void openPage(Page p);

signals:
    void applied(const nord::Settings &settings);

private:
    // Поле окна связывается с полем настроек один раз — и для чтения, и для записи.
    struct Binding {
        std::function<void(const Settings &)> load;
        std::function<void(Settings &)> store;
    };
    void bind(std::function<void(const Settings &)> load, std::function<void(Settings &)> store) { m_bindings.push_back({std::move(load), std::move(store)}); }
    QCheckBox *check(const char *name, const QString &text, bool Settings::*field, const QString &hint = {}, bool inverted = false);
    QSpinBox *number(const char *name, int Settings::*field, int from, int to, int unit = 1); // unit — сколько в одной единице поля
    QSpinBox *kilobytes(const char *name, int Settings::*field) { return number(name, field, 0, 2'000'000, 1024); }
    QComboBox *choice(const char *name, int Settings::*field, const QStringList &items);
    QLineEdit *line(const char *name, QString Settings::*field);
    FolderOption *folder(const char *name, const QString &text, bool Settings::*on, QString Settings::*path, QWidget *beside = nullptr);
    void changed(); // включает «Применить»

    void addPage(const QString &title, const QString &help, std::initializer_list<QWidget *> blocks, QTreeWidgetItem *parent = nullptr);
    void pageGeneral();
    void pageInterface();
    void pageFolders();
    void pageConnection();
    void pageSpeed();
    void pageBitTorrent();
    void pageTraffic();
    void pageQueue();
    void pageScheduler();
    void pagePlayback();
    void pageLabels();
    void pageAdvanced();
    void pageExtras();
    void pageCache();
    void pagePrograms();
    void showTraffic(const SessionStats &s);
    void associate(bool torrent, bool magnet);
    void refreshAssociations();
    bool refuse(Page page, QWidget *field, const QString &why);
    bool apply();

    Engine *m_engine;
    Settings m_initial;
    SessionStats m_stats;
    QVector<Binding> m_bindings;
    ClassicTree *m_tree;
    QVector<QTreeWidgetItem *> m_items;
    QStackedWidget *m_pages;
    QPushButton *m_apply = nullptr;
    bool m_loading = true;

    QLabel *m_assocState = nullptr;
    QCheckBox *m_autostart = nullptr;
    QComboBox *m_bindTo = nullptr;
    QComboBox *m_proxyType = nullptr;
    QLineEdit *m_proxyHost = nullptr;
    FolderOption *m_copyDir = nullptr;
    FolderOption *m_copyDoneDir = nullptr;
    QComboBox *m_capDays = nullptr;
    QVector<QLabel *> m_traffic;
    QComboBox *m_player = nullptr;
    QTreeWidget *m_rules = nullptr;
    QTreeWidget *m_ruleFolders = nullptr;
    QLineEdit *m_runDone = nullptr;
    QLineEdit *m_runState = nullptr;
    QStringList m_advanced; // изменённые значения раздела «Дополнительно»
};

// Рамка с заголовком вокруг готовой раскладки.
QGroupBox *settingsGroup(const QString &title, class QLayout *layout);

// Подпись слева, поле справа по общей вертикали — как в окнах настроек Windows.
class SettingsRows;

} // namespace nord::ui
