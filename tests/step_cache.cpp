#include "cad/Import.h"
#include "cad/StepCache.h"
#include "cad/Measure.h"
#include "cad/GlbExport.h"
#include "cad/GlbImport.h"
#ifdef RCV_ENABLE_XT
#include "xt_sample.h"
#endif

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSet>
#ifdef Q_OS_WIN
#include <QStorageInfo>
#endif
#include <QTemporaryDir>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace rcv;
namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

QByteArray contents(const QString& path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "read test file");
    return file.readAll();
}

void write(const QString& path, const QByteArray& data) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(), "write test file");
}

void compare(const Document& original, const Document& restored) {
    require(original.generation != restored.generation && !restored.xde
            && original.canMeasure() == restored.canMeasure() && original.complete == restored.complete
            && original.partialMeasurement == restored.partialMeasurement
            && original.sourceFormat == restored.sourceFormat && original.internalUnit == restored.internalUnit
            && original.bounds.min == restored.bounds.min && original.bounds.max == restored.bounds.max
            && original.sourceUnit == restored.sourceUnit && original.contextToMm == restored.contextToMm
            && original.warnings == restored.warnings && original.nodes.size() == restored.nodes.size()
            && original.displayFaceCount == restored.displayFaceCount
            && original.displayTriangleCount == restored.displayTriangleCount, "document mismatch");
    for (int i = 0; i < original.nodes.size(); ++i) {
        const auto& a = original.nodes[i];
        const auto& b = restored.nodes[i];
        require(a.id == b.id && a.definitionId == b.definitionId && a.parent == b.parent && a.name == b.name
                && a.geometryOmitted == b.geometryOmitted && a.displayTriangleCount == b.displayTriangleCount
                && a.shape.IsNull() == b.shape.IsNull() && a.bounds.min == b.bounds.min && a.bounds.max == b.bounds.max
                && a.subshapeColors.size() == b.subshapeColors.size() && bool(a.color) == bool(b.color)
                && (!a.color || a.color->IsEqual(*b.color)), "occurrence mismatch");
        for (int j = 1; j <= 3; ++j) for (int k = 1; k <= 4; ++k) {
            const auto equal = [&](const TopLoc_Location& x, const TopLoc_Location& y) {
                return std::abs(x.Transformation().Value(j,k) - y.Transformation().Value(j,k)) < 1e-9;
            };
            require(equal(a.localToParent, b.localToParent) && equal(a.localToWorld, b.localToWorld)
                    && (a.shape.IsNull() || equal(a.shape.Location(), b.shape.Location())), "location mismatch");
        }
        if (a.shape.IsNull()) continue;
        TopTools_IndexedMapOfShape left, right;
        TopExp::MapShapes(a.shape, left);
        TopExp::MapShapes(b.shape, right);
        require(!a.shape.IsPartner(b.shape) && left.Extent() == right.Extent(), "topology mismatch");
        for (int j = 0; j < a.subshapeColors.size(); ++j) {
            const auto& first = a.subshapeColors[j];
            const auto& second = b.subshapeColors[j];
            require(left.FindIndex(first.shape) == right.FindIndex(second.shape)
                    && right.Contains(second.shape) && first.color.IsEqual(second.color), "face style mismatch");
        }
        require(bool(a.measurementGeometry) == bool(b.measurementGeometry), "lost permission");
        require(bool(a.analyticSupports) == bool(b.analyticSupports), "lost analytic supports");
        for (int j = 1; j <= left.Extent(); ++j) {
            require(left(j).ShapeType() == right(j).ShapeType(), "shape type mismatch");
            if (a.measurementGeometry)
                require(a.measurementGeometry->Contains(left(j)) == b.measurementGeometry->Contains(right(j)),
                        "permissions changed");
            if (a.analyticSupports)
                require(a.analyticSupports->Contains(left(j)) == b.analyticSupports->Contains(right(j)),
                        "analytic supports changed");
        }
    }
}

void checkSeparateProcess(const QString& file, const QString& dir) {
    QProcess process;
    process.start(QCoreApplication::applicationFilePath(), {"--check-hit", file, dir});
    require(process.waitForFinished(30000) && process.exitStatus() == QProcess::NormalExit
            && process.exitCode() == 0, "separate process hit");
}

void roundTrip(const QString& file, const QString& dir) {
    auto cache = std::make_shared<StepCache>(dir);
    const auto first = SessionImporter(1, cache)(file, 31).document;
    require(first && !first->stepTimings.diskHit && first->stepTimings.cacheBytes > 0, "initial save");
    const auto catalog = cache->entries();
    require(catalog.size() == 1 && catalog.first().fileName == QFileInfo(file).fileName()
            && catalog.first().format == "STEP" && catalog.first().sourceUnit == first->sourceUnit
            && catalog.first().bytes == first->stepTimings.cacheBytes && catalog.first().modified.isValid(), "catalog");
    SessionImporter other(1, std::make_shared<StepCache>(dir));
    const auto second = other(file, 32).document;
    require(second && second->stepTimings.diskHit && !second->stepTimings.reused
            && !second->stepTimings.transferNs && second->stepTimings.cacheReadNs > 0
            && second->stepTimings.cacheBytes == catalog.first().bytes, "disk hit");
    compare(*first, *second);
    const auto precise = measure(*second, MeasureMode::Bounds);
    require(precise.ok(), "precise bounds");
    for (int i = 0; i < 3; ++i)
        require(std::abs(precise.bounds.span(i) - first->bounds.span(i)) < 1e-6, "bounds changed");
    const auto next = other(file, 33).document;
    require(next && next->stepTimings.reused && !next->stepTimings.diskHit && next->generation == 33, "memory hit");
    if (QFileInfo(file).baseName().startsWith("F02")) checkSeparateProcess(file, dir);
}

#ifdef RCV_ENABLE_XT
void xtRoundTrip(const QTemporaryDir& temp) {
    const auto file = temp.filePath("三角 片.X_T");
    write(file, xtSample());
    auto cache = std::make_shared<StepCache>(temp.filePath("X_T"));
    SessionImporter reader(1, cache);
    const auto first = reader(file, 60).document;
    require(first && first->sourceFormat == "X_T" && first->sourceUnit == "m"
            && first->stepTimings.cacheBytes > 0 && !first->stepTimings.diskHit, "X_T first save");
    const auto reused = reader.read(file, 61, {}, {}, nullptr, 1000.).document;
    require(reused && reused->stepTimings.reused && !reused->stepTimings.diskHit
            && reused->generation == 61, "X_T session hit");
    const auto mm = reader.read(file, 62, {}, {}, nullptr, 1.).document;
    const auto inch = reader.read(file, 63, {}, {}, nullptr, 25.4).document;
    require(mm && inch && mm->sourceUnit == "mm" && inch->sourceUnit == "inch"
            && !mm->stepTimings.reused && !inch->stepTimings.reused
            && !mm->stepTimings.diskHit && !inch->stepTimings.diskHit, "X_T unit collision");
    require(reader.read(file, 64, {}, {}, nullptr, 0.).code == ImportError::UnitUnknown,
            "invalid X_T unit accepted");
    checkSeparateProcess(file, cache->directory());
    QSet<QString> units;
    QString metreId;
    const auto catalog = cache->entries();
    for (const auto& entry : catalog) {
        require(entry.format == "X_T" && entry.fileName == QFileInfo(file).fileName(), "X_T catalog");
        units.insert(entry.sourceUnit);
        if (entry.sourceUnit == "m") metreId = entry.id;
    }
    require(catalog.size() == 3 && units == QSet<QString>{"m", "mm", "inch"}, "X_T unit catalog");
    const auto alias = temp.filePath("copy.x_t");
    write(alias, xtSample());
    for (const auto& original : {first, mm, inch}) {
        const double scale = original->sourceUnit == "m" ? 1000. : original->sourceUnit == "mm" ? 1. : 25.4;
        const auto restored = reader.read(alias, 65, {}, {}, nullptr, scale).document;
        require(restored && restored->stepTimings.diskHit && restored->fileName == "copy.x_t", "X_T disk hit");
        compare(*original, *restored);
        const auto bounds = measureBounds(*restored, {});
        require(bounds.ok() && std::abs(bounds.bounds.min[0] - .1 * scale) < 1e-5
                && std::abs(bounds.bounds.span(0) - .03 * scale) < 1e-5, "X_T scaled world bounds");
        double perimeter = 0.;
        for (TopExp_Explorer it(restored->nodes.at(1).shape, TopAbs_EDGE); it.More(); it.Next()) {
            const auto length = measure(*restored, MeasureMode::EdgeLength, {65, 1, it.Current()});
            require(length.ok(), "X_T exact edge inaccessible");
            perimeter += length.value;
        }
        require(std::abs(perimeter - .12 * scale) < 1e-5, "X_T scaled perimeter");
    }
    const auto files = QDir(cache->directory()).entryInfoList({metreId + ".*"}, QDir::Files);
    require(files.size() == 1, "X_T missing disk file");
    const auto entryPath = files.first().filePath();
    auto bytes = contents(entryPath);
    require(!bytes.isEmpty() && !bytes.contains(temp.path().toUtf8()), "X_T stored source path");
    bytes[bytes.size() / 2] ^= 1;
    write(entryPath, bytes);
    const auto rebuilt = SessionImporter(1, cache)(file, 66).document;
    require(rebuilt && !rebuilt->stepTimings.diskHit && rebuilt->stepTimings.cacheBytes > 0, "X_T corrupt fallback");
    checkSeparateProcess(file, cache->directory());
    cache->setEnabled(false);
    const auto uncached = SessionImporter(1, cache)(file, 67).document;
    require(uncached && !uncached->stepTimings.diskHit && !uncached->stepTimings.cacheBytes,
            "disabled X_T cache used");
    cache->setEnabled(true);
    const auto wrong = temp.filePath("copy.step");
    write(wrong, xtSample());
    require(!SessionImporter(1, cache)(wrong, 68).document, "X_T cache reused for STEP");
    write(file, xtSample().replace(".1 .2 .3 1 1 ?", ".5 .2 .3 1 1 ?"));
    const auto moved = SessionImporter(1, cache)(file, 69).document;
    require(moved && !moved->stepTimings.diskHit
            && std::abs(measureBounds(*moved, {}).bounds.min[0] - 500.) < 1e-5, "X_T same-size edit");
    write(entryPath, "unrelated");
    const auto collision = SessionImporter(1, cache)(alias, 70).document;
    require(collision && !collision->stepTimings.diskHit && !collision->stepTimings.cacheBytes
            && contents(entryPath) == "unrelated", "overwrote unrelated file with matching cache name");
}

void xtPartial(const QTemporaryDir& temp) {
    // Replace one straight trim with a sampled intersection. Its carrier is
    // still a plane, but the resulting bounded face is only a preview.
    auto raw = xtSample();
    raw.replace("30 255 25 25 0 10 26 0 0 +0 0 0 1 0 0", R"XT(38 12 CCCCCCCCCCCA17 intersection_data204 0 Z
 25 25 0 10 26 0 0 +9 9 28 0 0 0
 40 255 3 28 0 0 3 .001 0 0 0 0 0 0 .015 -.005 0 .03 0 0)XT");
    raw.replace("30 26 26 0", "30 255 26 26 0");
    const auto file = temp.filePath("preview.x_t");
    write(file, raw);
    auto cache = std::make_shared<StepCache>(temp.filePath("preview-cache"));
    const auto result = SessionImporter(1, cache)(file, 71);
    require(bool(result.document), qPrintable(result.error));
    const auto restored = SessionImporter(1, cache)(file, 72).document;
    require(restored && restored->stepTimings.diskHit && !restored->complete && restored->partialMeasurement
            && !measureBounds(*restored, {}).ok(), "X_T partial bounds permitted or cache missed");
    compare(*result.document, *restored);
    const auto& part = restored->nodes.at(1);
    TopExp_Explorer face(part.shape, TopAbs_FACE);
    require(face.More() && part.analyticSupports && part.analyticSupports->Contains(face.Current())
            && part.measurementGeometry && !part.measurementGeometry->Contains(face.Current()),
            "X_T partial plane permission");
    const Entity plane{restored->generation, 1, face.Current()};
    require(validateInput(*restored, MeasureMode::PlaneDistance, plane, false).isEmpty()
            && !validateInput(*restored, MeasureMode::Minimum, plane, false).isEmpty(),
            "X_T analytic vs bounded face");
}

#endif

void recovery(const QDir& fixtures, const QTemporaryDir& temp) {
    auto raw = contents(fixtures.filePath("F02_platform.stp"));
    const auto first = raw.indexOf(" = CLOSED_SHELL");
    const auto second = raw.indexOf(" = CLOSED_SHELL", first + 1);
    const auto id = raw.lastIndexOf('#', first);
    const auto edge = raw.indexOf("ORIENTED_EDGE(", second);
    const auto ref = raw.indexOf('#', edge);
    require(id >= 0 && second > first && edge > second && ref > edge, "locate shared body");
    raw.replace(ref, raw.indexOf(',', ref) - ref, raw.mid(id, first - id));
    const auto path = temp.filePath("部分装配.STEP");
    write(path, raw);
    auto cache = std::make_shared<StepCache>(temp.filePath("partial"));
    const auto original = SessionImporter(1, cache)(path, 41).document;
    const auto restored = SessionImporter(1, cache)(path, 42).document;
    require(original && restored && restored->stepTimings.diskHit && restored->recovery
            && restored->recovery->affectedInstances == 2 && restored->canMeasure() && !restored->complete,
            "partial model not restored");
    compare(*original, *restored);
    require(!measure(*restored, MeasureMode::Bounds).ok(), "partial overall bounds allowed");
    int allowed = 0, denied = 0;
    for (int i = 0; i < restored->nodes.size(); ++i) {
        const auto& node = restored->nodes[i];
        if (node.shape.IsNull()) continue;
        TopExp_Explorer edges(node.shape, TopAbs_EDGE);
        require(edges.More(), "no edge");
        const auto result = measure(*restored, MeasureMode::EdgeLength, {42, i, edges.Current()});
        if (node.geometryOmitted) {
            require(!result.ok() && node.measurementGeometry && node.measurementGeometry->IsEmpty(),
                    "recovered sheet became measurable");
            ++denied;
        } else {
            require(result.ok() && measureBounds(*restored, {i}).ok(), "intact geometry was locked");
            ++allowed;
        }
    }
    require(allowed == 1 && denied == 2, "local permission coverage");
    qputenv("EASYVIEWER_STEP_RECOVERY", "off");
    const auto strict = SessionImporter(1, cache)(path, 43);
    qunsetenv("EASYVIEWER_STEP_RECOVERY");
    require(!strict.document && strict.code == ImportError::UnsafeBoundary, "policy mismatch reused cache");
    const auto glb = temp.filePath("partial.glb");
    require(exportGlb(*restored, glb, false).isEmpty(), "partial export");
    const auto copy = importGlb(glb, 44);
    require(copy.document && !copy.document->complete, "partial GLB marker lost");

    // A native part with a missing curve can still have verified edges.
    raw = contents(fixtures.filePath("F01_mount.step"));
    const auto firstEdge = raw.indexOf("EDGE_CURVE(");
    const auto sense = raw.lastIndexOf(',', raw.indexOf(");", firstEdge));
    const auto curve = raw.lastIndexOf(',', sense - 1);
    require(firstEdge > 0 && curve > firstEdge && sense > curve, "locate edge curve");
    raw.replace(curve + 1, sense - curve - 1, "$");
    write(path, raw);
    const auto missing = SessionImporter(1, cache)(path, 45).document;
    const auto reloaded = SessionImporter(1, cache)(path, 46).document;
    require(missing && reloaded && reloaded->stepTimings.diskHit && reloaded->partialMeasurement
            && reloaded->nodes.first().measurementGeometry && !reloaded->nodes.first().measurementGeometry->IsEmpty(),
            "missing curve lost local geometry");
    compare(*missing, *reloaded);
}

void management(const QDir& fixtures, const QTemporaryDir& temp) {
    const auto dir = temp.filePath("管理");
    auto cache = std::make_shared<StepCache>(dir);
    const auto source = temp.filePath("尺寸 A.step");
    auto raw = contents(fixtures.filePath("F01_mount.step"));
    write(source, raw);
    const auto load = [&](int generation) { return SessionImporter(1, cache)(source, generation).document; };
    const auto first = load(11);
    require(first && cache->entries().size() == 1, "missing initial cache");
    const auto item = cache->entries().first();
    const auto entryPath = QDir(dir).filePath(item.id + ".evstep");
    const auto saved = contents(entryPath);
    require(item.fileName == "尺寸 A.step" && !saved.contains(temp.path().toUtf8()), "private path in catalog");
    const auto copy = temp.filePath("alias.stp");
    write(copy, raw);
    const auto renamed = SessionImporter(1, cache)(copy, 12).document;
    require(renamed && renamed->fileName == "alias.stp" && renamed->stepTimings.diskHit,
            "identical file not reused");

    auto broken = saved;
    broken[broken.size() / 2] ^= 1;
    write(entryPath, broken);
    const auto rebuilt = load(13);
    require(rebuilt && !rebuilt->stepTimings.diskHit && load(14)->stepTimings.diskHit, "corrupt fallback");
    write(entryPath, saved.left(12));
    require(cache->entries().size() == 1 && !load(15)->stepTimings.diskHit, "short header fallback");
    const auto oldSize = raw.size();
    raw.replace(".MILLI.", ".CENTI.");
    require(raw.size() == oldSize && raw.contains(".CENTI."), "same-size change");
    write(source, raw);
    const auto changed = load(16);
    require(changed && changed->sourceUnit == "cm" && !changed->stepTimings.diskHit && cache->entries().size() == 2,
            "source edit did not invalidate");
    require(!cache->remove("../alias.stp") && !cache->remove(""), "unsafe deletion");
    const auto other = QDir(dir).filePath("other.evstep");
    write(other, "untouched");
    require(cache->remove(item.id) && !QFile::exists(entryPath) && cache->entries().size() == 1
            && load(17)->stepTimings.diskHit, "targeted deletion");
    cache->setEnabled(false);
    require(!cache->enabled() && !load(18)->stepTimings.diskHit && cache->entries().size() == 1, "disable read");
    require(cache->clear() && cache->entries().isEmpty() && contents(other) == "untouched" && contents(source) == raw,
            "clear scope");
    require(load(19) && cache->entries().isEmpty(), "disable write");
    cache->setEnabled(true);
    const auto otherProcess = std::make_shared<StepCache>(dir);
    const auto cleared = SessionImporter(1, cache)(source, 20, {}, [&](const QString& stage) {
        if (stage.contains("保存本地")) require(otherProcess->clear(), "in-flight clear");
    });
    require(cleared.document && cache->entries().isEmpty(), "stale commit after clear");
    bool cancel = false;
    const auto cancelled = SessionImporter(1, cache)(source, 21, [&] { return cancel; },
        [&](const QString& stage) { if (stage.contains("保存本地")) cancel = true; });
    require(cancelled.cancelled && !cancelled.document && cache->entries().isEmpty(), "cancelled cache saved");
    require(load(22) && cache->entries().size() == 1, "re-enable");
    const auto replaced = SessionImporter(1, cache)(source, 23, {}, [&](const QString& stage) {
        if (stage.contains("已读取本地")) write(source, contents(copy));
    });
    require(!replaced.document && replaced.code == ImportError::InvalidInput, "stale cache on source change");
    const auto quota = std::max(item.bytes, cache->entries().first().bytes);
    auto limited = std::make_shared<StepCache>(dir, quota);
    require(SessionImporter(1, limited)(source, 24).document && limited->entries().size() == 1
            && limited->entries().first().id == item.id, "quota eviction");
    auto tiny = std::make_shared<StepCache>(temp.filePath("small"), 128);
    require(SessionImporter(1, tiny)(source, 25).document && tiny->entries().isEmpty(), "quota failure");
    auto invalid = std::make_shared<StepCache>(other);
    require(SessionImporter(1, invalid)(source, 26).document && contents(other) == "untouched", "write failure");

    // A directory full of tiny entries must still respect the count cap.
    for (int i = 0; i < StepCache::MaxEntries; ++i)
        write(QDir(dir).filePath(QString::number(i, 16).rightJustified(64, '0') + ".evstep"), "EVSTEP03expired");
    write(source, raw);
    require(load(27) && cache->entries().size() == StepCache::MaxEntries && load(28)->stepTimings.diskHit,
            "entry limit");
#ifdef Q_OS_UNIX
    const QString linkId(64, 'f');
    const auto link = QDir(dir).filePath(linkId + ".evstep");
    require(QFile::link(source, link) && !cache->remove(linkId) && cache->clear()
            && QFile::exists(link) && contents(link) == raw && contents(source) == raw, "link deletion");
#endif
}

#ifdef Q_OS_WIN
void windowsCachePaths(const QTemporaryDir& temp) {
    StepCache cache(temp.filePath("local"));
    require(!cache.configure("//server/share/EasyViewerCache", 1024)
            && !cache.configure(temp.filePath("cache:stream"), 1024), "invalid Windows cache path");
    if (QStorageInfo(temp.path()).fileSystemType().toUpper() != "NTFS") {
        std::cout << "SKIP junction subcase (temporary directory is not on NTFS)\n";
        return;
    }
    const auto target = temp.filePath("cache-real");
    const auto link = temp.filePath("cache-link");
    require(QDir().mkdir(target), "junction target");
    const auto sentinel = QDir(target).filePath(QString(64, 'c') + ".evstep");
    write(sentinel, "EVSTEP03protected");
    // Use fixed relative names inside our temporary directory. Junctions
    // require no elevated symlink privilege on a local NTFS volume.
    QProcess junction;
    junction.setWorkingDirectory(temp.path());
    junction.start(qEnvironmentVariable("SystemRoot") + "/System32/cmd.exe",
                   {"/D", "/C", "mklink", "/J", "cache-link", "cache-real"});
    require(junction.waitForFinished() && junction.exitCode() == 0
            && QFileInfo(link).isJunction() && QFileInfo::exists(QDir(link).filePath(QFileInfo(sentinel).fileName())),
            "create NTFS junction");
    StepCache redirected(link);
    require(!cache.configure(link, 1024) && !cache.configure(QDir(link).filePath("EasyViewerCache"), 1024)
            && !redirected.ensureDirectory() && redirected.entries().isEmpty() && !redirected.clear()
            && !QDir(target).exists("EasyViewerCache") && contents(sentinel) == "EVSTEP03protected",
            "cache followed NTFS junction");
    require(QDir().rmdir(link) && QFileInfo::exists(sentinel), "remove test junction");
}
#endif

void configureCache(const QDir& fixtures, const QTemporaryDir& temp) {
    const auto oldDir = temp.filePath("原缓存");
    const auto newDir = temp.filePath("新 位置/EasyViewerCache");
    const auto stepFile = fixtures.filePath("F01_mount.step");
#ifdef RCV_ENABLE_XT
    const auto otherFile = temp.filePath("switch.x_t");
    const auto otherBytes = xtSample();
#else
    const auto otherFile = temp.filePath("switch.step");
    const auto otherBytes = contents(fixtures.filePath("F03_inch.step"));
#endif
    write(otherFile, otherBytes);
    auto cache = std::make_shared<StepCache>(oldDir);
    SessionImporter reader(1, cache);
    constexpr qint64 limit = 4LL << 20;
    require(!cache->configure(newDir, limit) && cache->directory() == oldDir
            && !QDir(temp.filePath("新 位置")).exists(), "missing custom parent recreated");
    require(QDir(temp.path()).mkdir("新 位置"), "custom parent setup");
    const auto first = reader(stepFile, 80).document;
    require(first && first->stepTimings.cacheBytes > 0, "initial directory setup");
    const auto pending = reader(otherFile, 81, {}, [&](const QString& stage) {
        if (stage.contains("保存本地"))
            require(cache->configure(newDir, limit), "directory switch during save");
    });
    require(pending.document && cache->directory() == newDir && cache->quotaBytes() == limit
            && QDir(newDir).exists() && cache->entries().isEmpty()
            && StepCache(oldDir).entries().size() == 1, "stale write after directory switch");
    const auto second = reader(otherFile, 82).document;
    const auto third = reader(stepFile, 83).document;
    require(second && third && second->stepTimings.cacheBytes > 0 && !second->stepTimings.reused
            && !third->stepTimings.diskHit && cache->entries().size() == 2, "mixed cache in new location");
    const auto other = QDir(newDir).filePath(QString(64, 'a') + ".evstep");
    const auto unrelated = QDir(newDir).filePath(QString(64, 'b') + ".evxt");
    write(other, "unrelated");
    write(unrelated, "unrelated");
    QString error;
    require(!cache->configure(otherFile, limit, &error) && !error.isEmpty()
            && !cache->configure("relative", limit) && !cache->configure(newDir, 0)
            && cache->directory() == newDir && cache->quotaBytes() == limit
            && cache->entries().size() == 2, "invalid configuration replaced prior settings");
#ifdef Q_OS_UNIX
    const auto link = temp.filePath("symlink");
    require(QFile::link(oldDir, link) && !cache->configure(link, limit), "directory symlink accepted");
#endif
    const auto reduced = std::max(second->stepTimings.cacheBytes, third->stepTimings.cacheBytes);
    require(cache->configure(newDir, reduced) && cache->quotaBytes() == reduced
            && cache->entries().size() == 1 && cache->entries().first().bytes <= reduced, "quota not enforced");
    require(cache->clear() && cache->entries().isEmpty() && contents(other) == "unrelated"
            && contents(unrelated) == "unrelated" && contents(otherFile) == otherBytes, "custom clear scope");
    require(cache->configure(oldDir, limit), "restore old directory");
    const auto restored = reader(stepFile, 84).document;
    require(restored && restored->stepTimings.diskHit, "old cache not preserved");
}

void faceColors(const QDir& fixtures, const QTemporaryDir& temp) {
    auto raw = contents(fixtures.filePath("F02_platform.stp"));
    const auto solid = raw.indexOf(" = MANIFOLD_SOLID_BREP");
    const auto face = raw.indexOf(" = ADVANCED_FACE", solid);
    const auto id = raw.lastIndexOf('#', face);
    const auto item = raw.indexOf("STYLED_ITEM(");
    const auto target = raw.indexOf('#', raw.indexOf("),", item));
    require(solid > 0 && face > solid && id > solid && target > item, "locate color");
    raw.replace(target, raw.indexOf(')', target) - target, raw.mid(id, face - id));
    const auto path = temp.filePath("face-color.step");
    write(path, raw);
    auto cache = std::make_shared<StepCache>(temp.filePath("styles"));
    const auto original = SessionImporter(1, cache)(path, 51).document;
    const auto restored = SessionImporter(1, cache)(path, 52).document;
    require(original && restored && restored->stepTimings.diskHit, "styled hit");
    compare(*original, *restored);
    bool hasStyle = false, shared = false;
    QMap<QString, TopoDS_Shape> seen;
    for (const auto& node : restored->nodes) {
        hasStyle |= !node.subshapeColors.isEmpty();
        if (node.shape.IsNull()) continue;
        if (seen.contains(node.definitionId)) {
            require(node.shape.IsPartner(seen.value(node.definitionId))
                    && !node.shape.IsSame(seen.value(node.definitionId)), "lost shared TShape or placement");
            shared = true;
        }
        seen.insert(node.definitionId, node.shape);
    }
    require(hasStyle && shared, "no face style or shared definitions");
}
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        if (argc == 4 && app.arguments().at(1) == "--check-hit") {
            const auto cache = std::make_shared<StepCache>(app.arguments().at(3));
            const auto doc = SessionImporter(1, cache)(app.arguments().at(2), 77).document;
            return doc && doc->stepTimings.diskHit && doc->generation == 77
                && measure(*doc, MeasureMode::Bounds).ok() ? 0 : 1;
        }
        QTemporaryDir temp;
        require(temp.isValid() && argc == 2, "setup");
        const QDir fixtures(app.arguments().at(1));
        for (auto name : {"F01_mount.step", "F02_platform.stp", "F03_inch.step", "F09_array.step"})
            roundTrip(fixtures.filePath(name), temp.filePath(QString(name) + "-cache"));
        recovery(fixtures, temp);
        management(fixtures, temp);
        faceColors(fixtures, temp);
#ifdef RCV_ENABLE_XT
        xtRoundTrip(temp);
        xtPartial(temp);
#endif
#ifdef Q_OS_WIN
        windowsCachePaths(temp);
#endif
        configureCache(fixtures, temp);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
