#include "cad/StepCache.h"
#include "cad/StepImport.h"
#include "core/ImportPolicy.h"
#include "core/LocalPath.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QUuid>
#include <QtEndian>
#ifdef Q_OS_MACOS
#include <sys/mount.h>
#elif defined(Q_OS_WIN)
#include <QtCore/qt_windows.h>
#endif

#include <BRep_Tool.hxx>
#include <BinTools_ShapeSet.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <istream>
#include <ostream>
#include <utility>

namespace rcv {
namespace {
constexpr qint64 MiB = 1024 * 1024;
constexpr qint64 MaxFile = 1024 * MiB;
constexpr int MaxMetadata = 64 * MiB;
constexpr int MaxName = 4096;
constexpr int DigestSize = 32;
constexpr auto StepExtension = ".evstep";
constexpr auto XtExtension = ".evxt";
constexpr auto StepMagic = "EVSTEP03";
constexpr auto XtMagic = "EVXT0001";
const char* extension(bool xt) { return xt ? XtExtension : StepExtension; }
const char* magic(bool xt) { return xt ? XtMagic : StepMagic; }
using Stop = std::function<bool()>;

struct InvalidCache {};
void check(bool ok) {
    if (!ok) throw InvalidCache{};
}

bool validId(const QString& id) {
    return id.size() == 2 * DigestSize && std::all_of(id.cbegin(), id.cend(), [](QChar c) {
        return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f');
    });
}

QString localDirectory(const QString& path) {
    if (!isLocalPath(path) || !QDir::isAbsolutePath(path) || path.startsWith(':')) return {};
    const auto clean = QDir::cleanPath(path);
    return QDir(clean).isRoot() ? QString{} : clean;
}

#ifdef Q_OS_WIN
bool localDrive(const QString& path) {
    if (path.size() < 3 || path.at(1) != ':' || path.at(2) != '/') return false;
    const auto root = QDir::toNativeSeparators(path.left(3));
    const auto type = GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16()));
    return type == DRIVE_FIXED || type == DRIVE_REMOVABLE || type == DRIVE_RAMDISK;
}
#endif

bool directDirectory(const QFileInfo& info) {
#ifdef Q_OS_WIN
    // A junction is distinct from a symbolic link. Check parents before
    // accessing the leaf, including when EasyViewerCache does not exist yet.
    const auto path = info.filePath();
    if (!localDrive(path)) return false;
    for (auto slash = path.indexOf('/', 3); slash >= 0; slash = path.indexOf('/', slash + 1)) {
        const QFileInfo parent(path.left(slash));
        if (parent.isJunction() || parent.isSymbolicLink()) return false;
    }
    if (info.isJunction()) return false;
#endif
    return !info.isSymbolicLink();
}

bool localVolume(const QString& path) {
#ifdef Q_OS_MACOS
    struct statfs status {};
    return statfs(QFile::encodeName(path).constData(), &status) == 0 && (status.f_flags & MNT_LOCAL);
#elif defined(Q_OS_WIN)
    return localDrive(QFileInfo(path).canonicalFilePath());
#else
    return isLocalPath(path);
#endif
}

bool usable(const QString& path) {
    const QFileInfo info(path);
    return !path.isEmpty() && directDirectory(info) && info.isDir() && localVolume(path);
}

bool prepare(const QString& path) {
    if (path.isEmpty()) return false;
    const QFileInfo info(path);
    if (!directDirectory(info)) return false;
    if (info.exists()) return info.isDir() && localVolume(path);
    // The user's chosen parent must still be mounted. Never recreate an
    // unplugged disk's mount point or any of the directories above it.
    const auto permissions = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner;
    if (info.fileName().compare("EasyViewerCache", Qt::CaseInsensitive) == 0) {
        if (!localVolume(info.absolutePath())) return false;
        info.dir().mkdir(info.fileName(), permissions);
    } else {
        auto ancestor = info.dir();
        while (!ancestor.exists()) {
            if (ancestor.isRoot()) return false;
            ancestor = QFileInfo(ancestor.path()).dir();
        }
        if (!localVolume(ancestor.path())) return false;
        QDir().mkpath(path, permissions);
    }
    return usable(path);
}

bool writableDirectory(const QString& path, QString* error) {
    if (error) error->clear();
    if (prepare(path) && QFileInfo(path).isReadable()) {
        QTemporaryFile probe(QDir(path).filePath(".easyviewer-test-XXXXXX"));
        if (probe.open() && probe.write("1", 1) == 1 && probe.flush()) return true;
    }
    if (error) *error = QStringLiteral("无法使用缓存目录。请选择已连接、可读写的本地磁盘目录，避免使用符号链接或目录联接。");
    return false;
}

QString revisionPath(const QDir& dir) {
    return dir.filePath(dir.path() == StepCache::defaultDirectory() ? ".revision" : ".easyviewer-revision");
}

QString lockPath(const QDir& dir) {
    return dir.filePath(dir.path() == StepCache::defaultDirectory() ? ".catalog.lock" : ".easyviewer-catalog.lock");
}

bool acquire(QLockFile& lock, const QDir& dir) {
    const QFileInfo info(lockPath(dir));
    if (info.isSymbolicLink()) return false;
    if (info.exists()) {
        qint64 pid = 0;
        QString host, app;
        if (!info.isFile() || !lock.getLockInfo(&pid, &host, &app)) return false;
    }
    return lock.tryLock(100);
}

QByteArray revision(const QString& directory) {
    QFile file(revisionPath(QDir(directory)));
    if (QFileInfo(file).isSymbolicLink() || !QFileInfo(file).isFile()) return {};
    return file.open(QIODevice::ReadOnly) ? file.read(16) : QByteArray{};
}

// Coordinated by the directory lock. Reject unrelated control files rather
// than replacing them when a user chooses an already populated directory.
bool invalidate(const QDir& dir) {
    const QFileInfo previous(revisionPath(dir));
    if (previous.isSymbolicLink()) return false;
    if (previous.exists()) {
        if (!previous.isFile() || previous.size() != 16) return false;
        const auto uuid = QUuid::fromRfc4122(revision(dir.path()));
        if (uuid.variant() != QUuid::DCE || uuid.version() != QUuid::Random) return false;
    }
    QSaveFile file(previous.filePath());
    const auto version = QUuid::createUuid().toRfc4122();
    return file.open(QIODevice::WriteOnly) && file.write(version) == version.size() && file.commit();
}

// A fixed prefix and bounded UTF-8 basename suffice for the management page.
// No absolute source path or project directory is written.
QString nameFromHeader(QFile& file, const QByteArray& key, bool xt) {
    if (file.read(8) != magic(xt) || file.read(DigestSize) != key) return {};
    quint32 size = 0;
    QDataStream stream(&file);
    stream >> size;
    if (!size || size > MaxName) return {};
    const auto name = file.read(size);
    if (name.size() != size || name.contains('/') || name.contains('\0')) return {};
    return QString::fromUtf8(name);
}

// The first field of the bounded metadata is the source unit. Read at most
// 128 UTF-16 code units, without allocating from an unchecked length.
QString unitFromHeader(QFile& file) {
    QDataStream prefix(&file);
    qint32 size = 0;
    prefix >> size;
    if (size <= 4 || size > MaxMetadata) return {};
    const auto bytes = file.read(std::min(size, 260));
    if (bytes.size() < 4 || qFromBigEndian<quint32>(bytes.constData()) > quint32(bytes.size() - 4)) return {};
    QDataStream data(bytes);
    QString unit;
    data >> unit;
    return data.status() == QDataStream::Ok ? unit : QString{};
}

// OCCT consumes ordinary C++ streams. Keep scratch space fixed even for huge
// triangulations, with cancellation points throughout the binary read/write.
class Output final : public std::streambuf {
public:
    Output(QSaveFile& file, qint64 limit, const Stop& stop) : file_(file), limit_(limit), stop_(stop) {
        setp(block_.data(), block_.data() + block_.size());
    }
    QByteArray digest() const { return hash_.result(); }
private:
    int sync() override {
        const auto n = pptr() - pbase();
        if (stop_() || n > limit_ - file_.pos() || file_.write(pbase(), n) != n) return -1;
        hash_.addData(QByteArrayView(pbase(), n));
        pbump(-int(n));
        return 0;
    }
    int_type overflow(int_type ch) override {
        if (sync() < 0) return traits_type::eof();
        if (!traits_type::eq_int_type(ch, traits_type::eof())) sputc(traits_type::to_char_type(ch));
        return traits_type::not_eof(ch);
    }
    QSaveFile& file_;
    qint64 limit_;
    const Stop& stop_;
    QCryptographicHash hash_{QCryptographicHash::Sha256};
    QByteArray block_{256 * 1024, Qt::Uninitialized};
};

class Input final : public std::streambuf {
public:
    Input(QFile& file, const Stop& stop) : file_(file), start_(file.pos()), end_(file.size() - DigestSize), stop_(stop) {}
    bool finished() const { return gptr() == egptr() && file_.pos() == end_; }
private:
    // BinTools peeks at vertex representations and seeks back. Keep those
    // short seeks within the current block instead of rereading the file.
    pos_type seekoff(off_type offset, std::ios_base::seekdir way, std::ios_base::openmode mode) override {
        const auto current = file_.pos() - (gptr() ? egptr() - gptr() : 0);
        const auto base = way == std::ios_base::cur ? current : way == std::ios_base::end ? end_ : start_;
        if (offset < start_ - base || offset > end_ - base) return pos_type(-1);
        return seekpos(base + offset - start_, mode);
    }
    pos_type seekpos(pos_type position, std::ios_base::openmode) override {
        const off_type offset = position;
        if (offset < 0 || offset > end_ - start_) return pos_type(-1);
        const auto remaining = file_.pos() - start_ - offset;
        if (gptr() && remaining >= 0 && remaining <= egptr() - eback()) {
            setg(eback(), egptr() - remaining, egptr());
        } else {
            if (!file_.seek(start_ + offset)) return pos_type(-1);
            setg(nullptr, nullptr, nullptr);
        }
        return position;
    }
    int_type underflow() override {
        if (file_.pos() >= end_ || stop_()) return traits_type::eof();
        const auto n = file_.read(block_.data(), std::min<qint64>(block_.size(), end_ - file_.pos()));
        if (n <= 0) return traits_type::eof();
        setg(block_.data(), block_.data(), block_.data() + n);
        return traits_type::to_int_type(*gptr());
    }
    QFile& file_;
    qint64 start_, end_;
    const Stop& stop_;
    QByteArray block_{256 * 1024, Qt::Uninitialized};
};

void verifyDigest(QFile& file, const Stop& stop) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray block(1024 * 1024, Qt::Uninitialized);
    check(file.seek(0));
    for (qint64 left = file.size() - DigestSize; left > 0;) {
        const auto n = std::min<qint64>(block.size(), left);
        check(!stop() && file.read(block.data(), n) == n);
        hash.addData(QByteArrayView(block.constData(), n));
        left -= n;
    }
    check(file.read(DigestSize) == hash.result());
}

void putBounds(QDataStream& out, const Bounds& b) {
    for (int i = 0; i < 3; ++i) out << b.min[i] << b.max[i];
}

void getBounds(QDataStream& in, Bounds& b) {
    for (int i = 0; i < 3; ++i) {
        in >> b.min[i] >> b.max[i];
        check(std::isfinite(b.min[i]) && std::isfinite(b.max[i]) && b.min[i] <= b.max[i]);
    }
}

void putColor(QDataStream& out, const Quantity_Color& c) {
    out << c.Red() << c.Green() << c.Blue();
}

Quantity_Color getColor(QDataStream& in) {
    double r = 0, g = 0, b = 0;
    in >> r >> g >> b;
    check(r >= 0 && r <= 1 && g >= 0 && g <= 1 && b >= 0 && b <= 1);
    return {r, g, b, Quantity_TOC_RGB};
}

int count(QDataStream& in, int maximum, int minimum = 0) {
    qint32 value = 0;
    in >> value;
    check(in.status() == QDataStream::Ok && value >= minimum && value <= maximum);
    return value;
}

// BinTools stores a single TShape and location table for the entire assembly.
// Subshape references use each leaf's world-space topology, never addresses.
QByteArray encode(const Document& doc, BinTools_ShapeSet& shapes, const Stop& stop) {
    check((doc.sourceFormat == "STEP" || doc.sourceFormat == "X_T")
          && doc.internalUnit == "mm" && !doc.sourceUnit.isEmpty());
    QByteArray data;
    QDataStream out(&data, QIODevice::WriteOnly);
    out << doc.sourceUnit << doc.warnings << doc.guardedDisplay << doc.complete << doc.partialMeasurement
        << doc.solids << doc.displayFaceCount << doc.displayTriangleCount << doc.contextToMm
        << doc.stepTimings.recovered << doc.stepTimings.omitted << bool(doc.recovery);
    if (doc.recovery) {
        const auto& r = *doc.recovery;
        out << r.wrongReferences << r.missingCurves << r.badFaces << r.solids << r.openShells
            << r.candidates << r.submitted << r.retained << r.affectedInstances;
    }
    putBounds(out, doc.bounds);
    out << qint32(doc.nodes.size());
    auto& locations = shapes.ChangeLocations();
    for (const auto& node : doc.nodes) {
        check(!stop() && data.size() < MaxMetadata);
        out << node.id << node.name << node.definitionId << node.parent << node.geometryOmitted
            << node.displayTriangleCount << locations.Add(node.localToParent)
            << locations.Add(node.localToWorld) << bool(node.color);
        if (node.color) putColor(out, *node.color);
        putBounds(out, node.bounds);
        out << !node.shape.IsNull();
        if (node.shape.IsNull()) continue;
        out << shapes.Add(node.shape) << locations.Add(node.shape.Location()) << int(node.shape.Orientation());
        TopTools_IndexedMapOfShape members;
        if (!node.subshapeColors.isEmpty() || (node.measurementGeometry && !node.measurementGeometry->IsEmpty())
            || (node.analyticSupports && !node.analyticSupports->IsEmpty()))
            TopExp::MapShapes(node.shape, members);
        auto putRef = [&](const TopoDS_Shape& s) {
            const int index = members.FindIndex(s);
            check(index > 0);
            out << index << quint8(s.ShapeType()) << quint8(s.Orientation());
        };
        out << qint32(node.subshapeColors.size());
        for (const auto& style : node.subshapeColors) {
            putRef(style.shape);
            putColor(out, style.color);
        }
        for (const auto& allowed : {node.measurementGeometry, node.analyticSupports}) {
            // -1 and 0 are distinct. An explicitly empty geometry map denies all.
            out << qint32(allowed ? allowed->Extent() : -1);
            if (allowed) for (TopTools_MapOfShape::Iterator it(*allowed); it.More(); it.Next())
                putRef(it.Key());
        }
    }
    check(data.size() <= MaxMetadata && out.status() == QDataStream::Ok);
    return data;
}

std::shared_ptr<Document> decode(const QByteArray& data, BinTools_ShapeSet& shapes, bool xt, const Stop& stop) {
    auto result = std::make_shared<Document>();
    auto& doc = *result;
    if (xt) doc.sourceFormat = QStringLiteral("X_T");
    QDataStream in(data);
    bool recovered = false;
    in >> doc.sourceUnit >> doc.warnings >> doc.guardedDisplay >> doc.complete >> doc.partialMeasurement
       >> doc.solids >> doc.displayFaceCount >> doc.displayTriangleCount >> doc.contextToMm
       >> doc.stepTimings.recovered >> doc.stepTimings.omitted >> recovered;
    check(!doc.sourceUnit.isEmpty() && doc.displayTriangleCount >= 0 && doc.displayTriangleCount <= 8'000'000
          && (!doc.complete || (!doc.partialMeasurement && !recovered)));
    if (xt) {
        check((doc.sourceUnit == "m" || doc.sourceUnit == "mm" || doc.sourceUnit == "inch")
              && !recovered && !doc.guardedDisplay && doc.contextToMm.isEmpty() && doc.solids == 0
              && doc.displayTriangleCount > 0 && doc.displayFaceCount > 0 && doc.displayFaceCount <= 500000);
    }
    for (double value : std::as_const(doc.contextToMm)) check(std::isfinite(value) && value > 0.);
    if (recovered) {
        auto& r = doc.recovery.emplace();
        in >> r.wrongReferences >> r.missingCurves >> r.badFaces >> r.solids >> r.openShells
           >> r.candidates >> r.submitted >> r.retained >> r.affectedInstances;
        check(r.wrongReferences > 0 && r.affectedInstances > 0 && r.retained <= r.submitted);
    }
    getBounds(in, doc.bounds);
    const int size = count(in, 100000, 1);
    const auto& locations = shapes.Locations();
    auto location = [&] {
        const int index = count(in, locations.NbLocations());
        return index ? locations.Location(index) : TopLoc_Location{};
    };
    qint64 triangles = 0, faces = 0;
    int solids = 0;
    bool hasMeasurement = false;
    for (int i = 0; i < size; ++i) {
        check(!stop());
        Occurrence node;
        in >> node.id >> node.name >> node.definitionId >> node.parent >> node.geometryOmitted
           >> node.displayTriangleCount;
        check(node.parent >= -1 && node.parent < i && !node.id.isEmpty() && !node.definitionId.isEmpty());
        node.localToParent = location();
        node.localToWorld = location();
        bool color = false, leaf = false;
        in >> color;
        if (color) node.color = getColor(in);
        getBounds(in, node.bounds);
        in >> leaf;
        if (xt) check((leaf || node.displayTriangleCount == 0) && (!doc.complete || !node.geometryOmitted));
        if (leaf) {
            node.shape = shapes.Shape(count(in, shapes.NbShapes(), 1)).Located(location());
            node.shape.Orientation(TopAbs_Orientation(count(in, TopAbs_EXTERNAL)));
            TopTools_IndexedMapOfShape members;
            auto getRef = [&] {
                if (members.IsEmpty()) TopExp::MapShapes(node.shape, members);
                const auto& shape = members.FindKey(count(in, members.Extent(), 1));
                quint8 type = 0, orientation = 0;
                in >> type >> orientation;
                check(type == shape.ShapeType() && orientation <= TopAbs_EXTERNAL);
                return shape.Oriented(TopAbs_Orientation(orientation));
            };
            for (int j = count(in, 1'000'000); j > 0; --j) {
                const auto shape = getRef();
                node.subshapeColors.append({shape, getColor(in)});
            }
            for (auto* allowed : {&node.measurementGeometry, &node.analyticSupports}) {
                const int n = count(in, 8'000'000, -1);
                if (n < 0) continue;
                auto restored = std::make_shared<TopTools_MapOfShape>();
                for (int j = 0; j < n; ++j) {
                    const auto member = getRef();
                    if (xt) {
                        const auto type = member.ShapeType();
                        if (allowed == &node.analyticSupports)
                            check(type == TopAbs_FACE && node.geometryOmitted && node.measurementGeometry
                                  && !node.measurementGeometry->Contains(member));
                        else check(type == TopAbs_FACE || type == TopAbs_EDGE || type == TopAbs_VERTEX);
                    }
                    check(restored->Add(member));
                }
                *allowed = restored;
            }
            check(!recovered || !doc.partialMeasurement || !node.geometryOmitted || node.measurementGeometry);
            // Every X_T leaf carries an explicit allowlist, even a preview
            // whose original geometry could not be reconstructed at all.
            if (xt) {
                check(node.measurementGeometry != nullptr);
                hasMeasurement |= !node.measurementGeometry->IsEmpty()
                    || (node.analyticSupports && !node.analyticSupports->IsEmpty());
            }
            qint64 leafTriangles = 0;
            for (TopExp_Explorer it(node.shape, TopAbs_FACE); it.More(); it.Next()) {
                const auto& face = TopoDS::Face(it.Current());
                TopLoc_Location loc;
                const auto& mesh = BRep_Tool::Triangulation(face, loc);
                check(mesh && mesh->NbTriangles() > 0 && BRep_Tool::IsGeometric(face));
                leafTriangles += mesh->NbTriangles();
                ++faces;
            }
            check(leafTriangles == node.displayTriangleCount);
            triangles += leafTriangles;
            for (TopExp_Explorer it(node.shape, TopAbs_SOLID); it.More(); it.Next()) ++solids;
        }
        doc.nodes.append(std::move(node));
    }
    check(in.status() == QDataStream::Ok && in.atEnd() && faces == doc.displayFaceCount
          && triangles == doc.displayTriangleCount && solids == doc.solids);
    if (xt) check(hasMeasurement == doc.canMeasure());
    return result;
}

// A chosen directory may contain unrelated files. A hash-like name alone
// never authorizes replacement, deletion or automatic eviction.
bool managed(const QFileInfo& info, bool xt) {
    if (info.isSymbolicLink() || !info.isFile()) return false;
    QFile file(info.filePath());
    return file.open(QIODevice::ReadOnly) && file.read(8) == magic(xt);
}

QVector<StepCacheEntry> catalog(const QString& directory) {
    QVector<StepCacheEntry> result;
    if (!usable(directory)) return result;
    const auto files = QDir(directory).entryInfoList({"*.evstep", "*.evxt"},
                                                     QDir::Files | QDir::NoSymLinks, QDir::Time);
    for (const auto& file : files) {
        const auto id = file.completeBaseName();
        const bool xt = file.suffix() == "evxt";
        if (!validId(id) || file.fileName() != id + extension(xt)) continue;
        QFile input(file.absoluteFilePath());
        if (!input.open(QIODevice::ReadOnly) || input.peek(8) != magic(xt)) continue;
        const auto name = nameFromHeader(input, QByteArray::fromHex(id.toLatin1()), xt);
        result.append({id, name.isEmpty() ? QStringLiteral("无法识别的缓存") : name, file.size(), file.lastModified(),
                       xt ? QStringLiteral("X_T") : QStringLiteral("STEP"),
                       name.isEmpty() ? QString{} : unitFromHeader(input)});
    }
    return result;
}

bool removeEntry(const QDir& dir, const QString& id, bool xt) {
    const QFileInfo file(dir.filePath(id + extension(xt)));
    if (file.isSymbolicLink()) return false;
    return !file.exists() || (managed(file, xt) && QFile::remove(file.filePath()));
}

bool trim(const QDir& dir, qint64 quota, const QString& keep = {}) {
    const auto items = catalog(dir.path());
    qint64 total = 0;
    for (const auto& entry : items) total += entry.bytes;
    auto remaining = items.size();
    for (auto it = items.crbegin(); it != items.crend() && (remaining > StepCache::MaxEntries || total > quota); ++it) {
        if (it->id != keep && removeEntry(dir, it->id, it->format == "X_T")) {
            total -= it->bytes;
            --remaining;
        }
    }
    return remaining <= StepCache::MaxEntries && total <= quota;
}
}

QString StepCache::defaultDirectory() {
    const auto base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    return base.isEmpty() ? QString{} : QDir(base).filePath("step");
}

StepCache::StepCache() : StepCache(defaultDirectory()) {}

StepCache::StepCache(QString directory, qint64 quotaBytes)
    : directory_(localDirectory(directory)), quotaBytes_(std::max<qint64>(quotaBytes, 0)) {}

QString StepCache::directory() const {
    std::lock_guard guard(commit_);
    return directory_;
}

qint64 StepCache::quotaBytes() const {
    std::lock_guard guard(commit_);
    return quotaBytes_;
}

bool StepCache::ensureDirectory(QString* error) const {
    return writableDirectory(directory(), error);
}

bool StepCache::configure(const QString& directory, qint64 quotaBytes, QString* error) {
    const auto path = localDirectory(directory);
    if (quotaBytes <= 0) {
        if (error) *error = QStringLiteral("缓存容量必须大于零。");
        return false;
    }
    if (!writableDirectory(path, error)) return false;
    std::lock_guard guard(commit_);
    QDir dir(path);
    QLockFile lock(lockPath(dir));
    const bool changed = directory_ != path || quotaBytes_ != quotaBytes;
    if (!acquire(lock, dir) || (changed && !invalidate(dir)) || !trim(dir, quotaBytes)) {
        if (error) *error = QStringLiteral("无法调整缓存容量。请检查目录权限，或在其他程序停止使用缓存后重试。");
        return false;
    }
    // The worker owns an immutable snapshot of both settings. Changing
    // either invalidates even a write that already finished serialization.
    if (changed) {
        ++session_;
        directory_ = path;
        quotaBytes_ = quotaBytes;
    }
    return true;
}

void StepCache::setEnabled(bool value) {
    std::lock_guard guard(commit_);
    if (enabled_.exchange(value) != value) ++session_;
}

StepCache::Ticket StepCache::begin() const {
    std::lock_guard guard(commit_);
    Ticket ticket;
    ticket.session = session_.load();
    if (!enabled() || !quotaBytes_ || directory_.isEmpty() || !directDirectory(QFileInfo(directory_))) return ticket;
    ticket.directory = directory_;
    ticket.quotaBytes = quotaBytes_;
    if (usable(directory_)) ticket.revision = revision(directory_);
    ticket.active = true;
    return ticket;
}

QVector<StepCacheEntry> StepCache::entries() const {
    return catalog(directory());
}

bool StepCache::remove(const QString& id) {
    return validId(id) && erase(id);
}

bool StepCache::clear() { return erase({}); }

bool StepCache::erase(const QString& id) {
    std::lock_guard guard(commit_);
    // Empty catalogs can still have a first import in progress.
    if (!prepare(directory_)) return false;
    const QDir dir(directory_);
    QLockFile lock(lockPath(dir));
    // Invalidate in-flight writes, including writers in other processes.
    if (!acquire(lock, dir) || !invalidate(dir)) return false;
    ++session_;
    if (!id.isEmpty()) {
        const bool step = removeEntry(dir, id, false);
        const bool xt = removeEntry(dir, id, true);
        return step && xt;
    }
    bool ok = true;
    for (const auto& entry : catalog(directory_)) ok &= removeEntry(dir, entry.id, entry.format == "X_T");
    return ok;
}

std::shared_ptr<Document> StepCache::load(const Ticket& ticket, const QByteArray& key,
                                          const Stop& stop, ImportPolicy* policy, bool xt) const {
    if (!ticket.active || !usable(ticket.directory)) return {};
    const QDir dir(ticket.directory);
    const auto id = QString::fromLatin1(key.toHex());
    const QFileInfo info(dir.filePath(id + extension(xt)));
    if (!info.isFile() || info.isSymbolicLink() || info.size() > std::min(MaxFile, ticket.quotaBytes)) return {};
    if (policy && policy->room() < 64 * MiB + quint64(info.size()) * 3) return {};
    const Stop abort = [&] {
        return stop() || session_ != ticket.session || !enabled() || (policy && !policy->pauseIfNeeded());
    };
    try {
        QFile file(info.filePath());
        check(file.open(QIODevice::ReadOnly) && !nameFromHeader(file, key, xt).isEmpty());
        const auto offset = file.pos();
        // No OCCT reader or container decoding runs on an unverified file.
        verifyDigest(file, abort);
        check(file.seek(offset));
        QDataStream prefix(&file);
        const int size = count(prefix, MaxMetadata, 1);
        const auto data = file.read(size);
        check(data.size() == size && !abort());
        BinTools_ShapeSet shapes;
        Input buffer(file, abort);
        std::istream stream(&buffer);
        shapes.Read(stream);
        check(!abort() && stream && buffer.finished() && shapes.NbShapes() > 0);
        auto doc = decode(data, shapes, xt, abort);
        check(!abort() && doc->guardedDisplay == bool(policy) && ticket.revision == revision(ticket.directory));
        doc->stepTimings.diskHit = true;
        doc->stepTimings.cacheBytes = file.size();
        return doc;
    } catch (const InvalidCache&) {
    } catch (const Standard_Failure&) {
    } catch (const std::exception&) {}
    return {}; // Invalid or evicted cache. Reimport with all normal safety checks.
}

qint64 StepCache::save(const Ticket& ticket, const QByteArray& key, const Document& doc,
                       const Stop& stop, ImportPolicy* policy) const {
    if (!ticket.active || ticket.directory.isEmpty() || (policy && policy->room() < 192 * MiB)) return 0;
    const Stop abort = [&] {
        return stop() || session_ != ticket.session || !enabled() || (policy && policy->room() < 64 * MiB);
    };
    try {
        const QDir dir(ticket.directory);
        const auto id = QString::fromLatin1(key.toHex());
        const bool xt = doc.sourceFormat == "X_T";
        const auto target = dir.filePath(id + extension(xt));
        const auto name = QFileInfo(doc.fileName).fileName().toUtf8();
        check(!abort() && validId(id) && !name.isEmpty() && name.size() <= MaxName);
        check(prepare(ticket.directory) && !QFileInfo(target).isSymbolicLink());
        QSaveFile file(target);
        check(file.open(QIODevice::WriteOnly));
#ifdef Q_OS_UNIX
        check(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner));
#endif
        {
            BinTools_ShapeSet shapes;
            shapes.SetFormatNb(BinTools_FormatVersion_CURRENT);
            shapes.SetWithTriangles(true);
            shapes.SetWithNormals(true);
            const auto data = encode(doc, shapes, abort);
            QByteArray header = QByteArray(magic(xt)) + key;
            QDataStream prefix(&header, QIODevice::Append);
            prefix << quint32(name.size());
            prefix.writeRawData(name.constData(), name.size());
            prefix << qint32(data.size());
            check(prefix.status() == QDataStream::Ok);
            Output buffer(file, std::min(MaxFile, ticket.quotaBytes) - DigestSize, abort);
            std::ostream stream(&buffer);
            stream.exceptions(std::ios::badbit | std::ios::failbit);
            stream.write(header.constData(), header.size());
            stream.write(data.constData(), data.size());
            shapes.Write(stream);
            stream.flush();
            check(stream && file.write(buffer.digest()) == DigestSize);
        }
        const auto bytes = file.pos();
        check(!abort() && bytes > 0 && bytes <= ticket.quotaBytes);
        // Hold the catalog lock only for commit and quota enforcement. The
        // user can still inspect and remove other entries during serialization.
        std::lock_guard guard(commit_);
        QLockFile lock(lockPath(dir));
        check(session_ == ticket.session && enabled() && usable(ticket.directory)
              && acquire(lock, dir) && ticket.revision == revision(ticket.directory));
        const QFileInfo existing(target);
        check(!existing.isSymbolicLink() && (!existing.exists() || managed(existing, xt)));
        check(file.commit());
        if (!trim(dir, ticket.quotaBytes, id)) {
            removeEntry(dir, id, xt);
            return 0;
        }
        return bytes;
    } catch (const InvalidCache&) {
    } catch (const Standard_Failure&) {
    } catch (const std::exception&) {}
    return 0; // Caching is optional. Never drop a valid import on write failure.
}
}
