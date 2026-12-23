#pragma once

#include <QDir>
#include <QFileInfo>

namespace rcv {

// Reject UNC and device namespaces before a stat, hash or reader can
// resolve them. Explorer and Qt can supply different separator styles.
inline bool isLocalPath(const QString& path) {
    if (path.isEmpty() || path.contains(QChar::Null)) return false;
    if (path.startsWith("//")) return false;
#ifdef Q_OS_WIN
    // fromNativeSeparators can strip a \\?\ prefix. Check the raw spelling.
    if (path.size() >= 2 && (path[0] == '/' || path[0] == '\\')
                         && (path[1] == '/' || path[1] == '\\')) return false;
    // Only a drive letter can be followed by ':' (no NTFS data streams).
    const auto colon = path.indexOf(':');
    if (colon >= 0 && (colon != 1 || !path.at(0).isLetter()
                      || path.indexOf(':', 2) >= 0)) return false;
#endif
    return true;
}

#ifdef Q_OS_WIN
// Internal conversion for non-Qt readers only, after isLocalPath().
inline QString nativeLocalPath(const QString& path) {
    const auto full = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    if (full.size() >= 260 && full.at(1) == ':' && full.at(2) == '\\')
        return QStringLiteral("\\\\?\\") + full;
    return full;
}
#endif

} // namespace rcv
