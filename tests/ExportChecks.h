#pragma once

#include <QFile>
#include <iostream>
#include <stdexcept>

#ifdef Q_OS_WIN
#include "core/LocalPath.h"
#include <cstdio>
#include <filesystem>
#include <memory>
#include <share.h>
#endif

namespace export_checks {
inline bool makeSymlink(const QString& target, const QString& link) {
#ifdef Q_OS_WIN
    // QFile::link creates a shell shortcut on Windows, not an NTFS symlink.
    std::error_code ec;
    std::filesystem::create_symlink(target.toStdWString(), link.toStdWString(), ec);
    if (!ec) return true;
    if (ec.value() != 1314) throw std::system_error(ec, "create test symlink");
    std::cout << "SKIP NTFS symlink subcase (ERROR_PRIVILEGE_NOT_HELD)\n";
    return false;
#else
    if (!QFile::link(target, link)) throw std::runtime_error("create test symlink");
    return true;
#endif
}

#ifdef Q_OS_WIN
// Windows read-only directory attributes don't deny creating a child. Use
// a real sharing violation and verify that the old bytes survive instead.
inline void checkLocked(const QString& path, const auto& replace) {
    using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
    File lock(_wfsopen(rcv::nativeLocalPath(path).toStdWString().c_str(), L"rb", _SH_DENYRW), std::fclose);
    if (!lock || replace().isEmpty()) throw std::runtime_error("exclusive output lock");
}
#endif
} // namespace export_checks
