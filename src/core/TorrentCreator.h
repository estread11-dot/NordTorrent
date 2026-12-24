#pragma once
#include <QObject>
#include <QString>
#include <QVector>

#include <atomic>
#include <memory>

#include "core/Types.h"

namespace nord {

// Один файл из выбранной пользователем папки.
struct SourceFile {
    QString rel;       // путь относительно выбранной папки; для одиночного файла — его имя
    qint64 size = 0;
    bool hidden = false;
    bool included = true;
    QString note;      // почему файл не войдёт
};

struct SourceScan {
    QString error;
    QString parentDir; // папка, в которой лежит источник: она и станет путём задачи
    QString name;      // имя раздачи
    bool isFolder = false;
    QVector<SourceFile> files;
    int includedCount = 0;
    qint64 includedSize = 0;
    int hiddenCount = 0;
    bool cancelled = false;

    QString fullPath(const SourceFile &f) const
    {
        return isFolder ? parentDir + QLatin1Char('/') + name + QLatin1Char('/') + f.rel
                        : parentDir + QLatin1Char('/') + f.rel;
    }
};

// outputPath — куда будет сохранён .torrent; этот файл в раздачу не попадёт никогда.
SourceScan scanSource(const QString &path, bool includeHidden, const QString &outputPath,
                      const std::atomic<bool> &cancel);

// Пересчитывает, что войдёт, без повторного обхода диска.
void applyInclusion(SourceScan &scan, bool includeHidden, const QString &outputPath);

int autoPieceLength(qint64 totalSize);

struct CreateOptions {
    QVector<TrackerEntry> trackers;
    QString comment;
    int pieceLength = 0; // 0 — подобрать
    bool isPrivate = false;
    QString outputPath;
};

// Хеширование в отдельном потоке. Объект удаляет владелец после finished().
class CreateJob : public QObject {
    Q_OBJECT
public:
    CreateJob(SourceScan scan, CreateOptions options, QObject *parent = nullptr);
    ~CreateJob() override;

    void start();
    void cancel();

signals:
    void progress(int donePieces, int totalPieces, qint64 doneBytes, qint64 totalBytes);
    // data — содержимое .torrent; при отмене cancelled = true.
    void finished(bool ok, bool cancelled, const QString &error, const QByteArray &data);

private:
    void run();
    SourceScan m_scan;
    CreateOptions m_options;
    std::atomic<bool> m_cancel{false};
    class QThread *m_thread = nullptr;
};

} // namespace nord
