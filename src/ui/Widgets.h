#pragma once
// Небольшие общие элементы диалогов.

#include <QComboBox>
#include <QDialog>
#include <QSpinBox>
#include <QWidget>

#include "core/Types.h"

class QLabel;

namespace nord::ui {

// Поле предела скорости: КБ/с, ноль означает «без ограничения».
class RateSpin : public QSpinBox {
    Q_OBJECT
public:
    explicit RateSpin(QWidget *parent = nullptr);
    int bytesPerSec() const { return value() * 1024; }
    void setBytesPerSec(int v) { setValue((v + 1023) / 1024); }
};

// Выбор папки: поле со списком недавних и кнопка «…». Свободное место узнаёт в стороне
// от интерфейса: сетевой диск может отвечать долго.
class FolderEdit : public QWidget {
    Q_OBJECT
public:
    explicit FolderEdit(QWidget *parent = nullptr);
    QString path() const; // с разделителями Windows
    void setPath(const QString &p);
    void setRecent(const QStringList &dirs);
    bool isValid() const;       // полный путь
    bool isProbed() const;      // сведения о диске относятся к введённому пути
    const DiskInfo &disk() const { return m_disk; }

signals:
    void changed();
    void diskChanged();

private:
    void probe();
    QComboBox *m_combo;
    class QTimer *m_delay;
    DiskInfo m_disk;
    QString m_probed;
};

// Подсказка с чужим текстом (именем торрента): разметка в нём показывается как есть.
QString plainTip(const QString &text);

// Буфер обмена. Проверки подменяют его своим, чтобы не затирать скопированное пользователем.
void copyText(const QString &text);
QString clipboardText();
extern QString *testClipboard;
extern QStringList *testNotices; // вместо уведомлений Windows
extern bool testTray;             // значок возле часов считается доступным: проверки идут там, где панели задач нет

QLabel *mutedLabel(const QString &text, QWidget *parent = nullptr);
QLabel *headline(const QString &text, QWidget *parent = nullptr);

// Одинаковые отступы и кнопки «Готово / Отмена» для всех окон.
class BaseDialog : public QDialog {
    Q_OBJECT
public:
    explicit BaseDialog(const QString &title, QWidget *parent = nullptr);

protected:
    void resizeToFit(int w, int h); // но не больше экрана
};

// Список трекеров в тексте: по одному на строку, пустая строка начинает новую группу.
QVector<TrackerEntry> parseTrackers(const QString &text, QStringList *bad = nullptr);
QString trackersToText(const QVector<TrackerEntry> &trackers);
// Список адресов http(s), по одному на строку.
QStringList parseWebSeeds(const QString &text, QStringList *bad = nullptr);

} // namespace nord::ui
