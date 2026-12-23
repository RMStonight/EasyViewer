#include "app/PngExport.h"
#include "ExportChecks.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <iostream>
#include <stdexcept>

namespace {

void require(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

QByteArray bytes(const QString& path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "open test file");
    return file.readAll();
}

QStringList entries(const QDir& dir) {
    return dir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
}

void run(const QDir& dir) {
    const auto png = dir.filePath("安装 板_视图.PNG");
    QImage frame(318, 170, QImage::Format_ARGB32);
    frame.setDevicePixelRatio(2);
    frame.fill(qRgb(24, 72, 141));
    frame.setPixel(0, 0, qRgba(147, 84, 7, 197));
    frame.setPixel(frame.width() - 1, frame.height() - 1, qRgb(2, 130, 56));
    require(rcv::savePng(png, frame, false).isEmpty(), "new PNG");
    const auto original = bytes(png);
    require(original.startsWith("\x89PNG\r\n\x1a\n"), "PNG signature");
    const QImage decoded(png);
    require(!decoded.isNull() && decoded.size() == frame.size(), "physical pixel dimensions");
    require(decoded.convertToFormat(frame.format()) == frame, "pixel content and alpha");
    require(entries(dir).size() == 1, "temporary file after save");

    QImage replacement(89, 125, QImage::Format_RGB32);
    replacement.fill(qRgb(20, 50, 180));
    require(!rcv::savePng(png, replacement, false).isEmpty(), "overwrite must require confirmation");
    require(!rcv::savePng(png, {}, true).isEmpty(), "null frame");
    require(bytes(png) == original, "prior output changed on refusal");

#ifdef Q_OS_WIN
    export_checks::checkLocked(png, [&] { return rcv::savePng(png, replacement, true); });
    require(bytes(png) == original && entries(dir).size() == 1, "locked PNG changed");
    require(rcv::savePng(png, replacement, true).isEmpty(), "replace unlocked PNG");
#else
    // A reader already holding the old file must never observe a partial rewrite.
    QFile previous(png);
    require(previous.open(QIODevice::ReadOnly), "open previous version");
    require(rcv::savePng(png, replacement, true).isEmpty(), "confirmed replacement");
    require(previous.readAll() == original, "replacement was not atomic");
#endif
    require(QImage(png).convertToFormat(replacement.format()) == replacement, "new image content");
    require(entries(dir).size() == 1, "temporary file after replacement");
    const auto stored = bytes(png);
    const auto attributes = QFile::permissions(png);
    require(QFile::setPermissions(png, QFileDevice::ReadOwner), "lock test file");
    const auto denied = rcv::savePng(png, frame, true);
    require(QFile::setPermissions(png, attributes), "restore test file permissions");
    require(!denied.isEmpty() && bytes(png) == stored && entries(dir).size() == 1,
            "read-only target must remain intact");

    const auto model = dir.filePath("input.step");
    QFile source(model);
    const QByteArray data("synthetic model input");
    require(source.open(QIODevice::WriteOnly | QIODevice::NewOnly)
            && source.write(data) == data.size(), "prepare synthetic input");
    source.close();
    const auto link = dir.filePath("link.png");
    const bool hasLink = export_checks::makeSymlink(model, link);
    const auto missing = dir.filePath("missing.step");
    const auto dangling = dir.filePath("dangling.png");
    const bool hasDangling = export_checks::makeSymlink(missing, dangling);
    const auto folder = dir.filePath("folder.png");
    require(dir.mkdir("folder.png"), "create directory");

    const auto before = entries(dir);
    QStringList invalid{model, folder, dir.filePath("noext"), dir.filePath("absent/sub.png"),
                        model + QChar::Null + ".png", dir.filePath(QString(300, 'x') + ".png")};
    if (hasLink) invalid << link;
    if (hasDangling) invalid << dangling;
    for (const auto& path : invalid) {
        require(!rcv::savePng(path, frame, true).isEmpty(), "unsafe or invalid destination accepted");
        require(entries(dir) == before, "temporary output left after failure");
    }
    require(bytes(model) == data && (!hasLink || QFileInfo(link).isSymLink())
            && (!hasDangling || QFileInfo(dangling).isSymLink())
            && !QFileInfo::exists(missing) && QFileInfo(folder).isDir(), "source protection");

#ifndef Q_OS_WIN
    const auto locked = dir.filePath("locked");
    require(dir.mkdir("locked"), "create read-only test folder");
    const auto perms = QFile::permissions(locked);
    require(QFile::setPermissions(locked, QFileDevice::ReadOwner | QFileDevice::ExeOwner),
            "prepare read-only folder");
    const auto error = rcv::savePng(QDir(locked).filePath("shot.png"), frame, false);
    require(QFile::setPermissions(locked, perms), "restore test folder permissions");
    require(!error.isEmpty() && entries(QDir(locked)).isEmpty(), "read-only output failure");
#endif
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir tmp;
        require(tmp.isValid(), "temporary directory");
        run(QDir(tmp.path()));
        std::cout << "PNG physical resolution, atomic replacement and failure paths passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
