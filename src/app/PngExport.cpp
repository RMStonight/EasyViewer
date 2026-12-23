#include "app/PngExport.h"
#include "core/LocalPath.h"

#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QTemporaryFile>

#include <new>

namespace rcv {

QString savePng(const QString& path, const QImage& frame, bool overwrite) try {
    if (frame.isNull())
        return "未能获取视口图像，请在模型显示后重试。";
    if (!isLocalPath(path) || !path.endsWith(".png", Qt::CaseInsensitive))
        return "请选择扩展名为 .png 的本地文件。";

    QFileInfo target(path);
    if (target.isSymLink() || target.isAlias() || (target.exists() && !target.isFile()))
        return "不能写入目录、链接或别名，请选择普通 PNG 文件。";
    const bool replace = target.exists();
    if (replace && !overwrite)
        return "同名文件已存在，尚未确认覆盖。";
    if (replace && !target.isWritable())
        return "目标文件为只读，请更换文件名。";

    // Keep the temporary file on the same volume. It is removed automatically
    // on every failure, including decode errors and failed final renames.
    QTemporaryFile staged(target.absoluteDir().filePath(".rcv-png-XXXXXX"));
    if (!staged.open())
        return "无法在目标目录创建截图，请检查目录与写入权限。";
    if (!frame.save(&staged, "PNG") || !staged.flush() || !staged.seek(0))
        return "PNG 写入失败，请检查磁盘空间。";
    {
        QImageReader reader(&staged, "PNG");
        reader.setAutoDetectImageFormat(false);
        const auto decoded = reader.read();
        if (decoded.isNull() || decoded.size() != frame.size())
            return "PNG 回读校验失败，请重新截图。";
    }
    staged.close();
    target.refresh();
    if (target.isSymLink() || target.isAlias() || (replace && (!target.isFile() || !target.isWritable())))
        return "保存期间目标文件发生变化，请重新选择。";

    // The non-overwriting rename also protects a newly created destination
    // if another writer won the race while the image was being encoded.
    const auto dest = target.absoluteFilePath();
    if (!(replace ? staged.renameOverwrite(dest) : staged.rename(dest)))
        return "无法保存截图，请检查目标文件名、写入权限和同名文件。";
    staged.setAutoRemove(false);
    return {};
} catch (const std::bad_alloc&) {
    return "截图内存不足，请缩小视口后重试。";
}

} // namespace rcv
