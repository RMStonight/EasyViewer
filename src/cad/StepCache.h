#pragma once

#include <QDateTime>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

namespace rcv {
struct Document;
struct StepPreview;
struct StepPreviewSink;
class ImportPolicy;
enum class CacheFallback;

struct StepCacheEntry {
    QString id, fileName;
    qint64 bytes = 0;
    QDateTime modified;
    QString format, sourceUnit;
};

// One content-addressed file per model and import profile. UI operations only
// access the directory and small headers. The serial importer owns all OCCT I/O.
class StepCache {
public:
    static constexpr int MaxEntries = 256;
    static bool acceptsSource(bool xt, qint64 bytes);
    StepCache();
    explicit StepCache(QString directory, qint64 quotaBytes = 2LL << 30);
    bool enabled() const { return enabled_.load(); }
    void setEnabled(bool enabled);
    static QString defaultDirectory();
    QString directory() const;
    qint64 quotaBytes() const;
    bool ensureDirectory(QString* error = nullptr) const;
    bool configure(const QString& directory, qint64 quotaBytes, QString* error = nullptr);
    QVector<StepCacheEntry> entries() const;
    bool remove(const QString& id);
    bool clear();

private:
    friend class SessionImporter;
    using Stop = std::function<bool()>;
    // An import started before the user cleared or disabled the cache
    // must not repopulate it on completion.
    struct Ticket {
        quint64 session = 0;
        QByteArray revision;
        bool active = false;
        QString directory;
        qint64 quotaBytes = 0;
    };
    Ticket begin() const;
    std::shared_ptr<Document> load(const Ticket&, const QByteArray& key, const Stop&, ImportPolicy*,
                                   bool xt, quint64 generation, const StepPreviewSink*, CacheFallback&) const;
    qint64 save(const Ticket&, const QByteArray& key, const Document&, const Stop&, ImportPolicy*,
                const StepPreview*) const;
    bool erase(const QString& id);
    QString directory_;
    qint64 quotaBytes_;
    std::atomic<bool> enabled_{true};
    std::atomic<quint64> session_{0};
    mutable std::mutex commit_;
};
}
