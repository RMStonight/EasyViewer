#ifdef _WIN32
#include <windows.h>
#include <shobjidl.h>
#endif
#include "app/MainWindow.h"
#include "app/StepCacheDialog.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileOpenEvent>
#include <QIcon>
#include <QTimer>
#ifdef Q_OS_WIN
#include <QImage>
#include <QPixmap>
#include <cstdlib>
#endif
#include <utility>

namespace {
// Deployed OCCT data is relative to the executable, independent of the
// launch directory. Keep all resource overrides local to the process.
void locateResources() {
#ifdef Q_OS_WIN
    const auto local = QCoreApplication::applicationDirPath() + "/occt";
    const auto root = QDir(local).exists() ? local : qEnvironmentVariable("CSF_OCCTResourcePath");
    if (root.isEmpty()) return;
    const QDir data(root);
#else
    const QDir data(QCoreApplication::applicationDirPath() + "/../Resources/occt");
#endif
    if (!data.exists()) return;
    const auto set = [&](const char* key, const char* suffix){
        const auto path = QDir::cleanPath(data.filePath(suffix));
#ifdef Q_OS_WIN
        _wputenv_s(QString::fromLatin1(key).toStdWString().c_str(), path.toStdWString().c_str());
#else
        qputenv(key, QFile::encodeName(path));
#endif
    };
    set("CSF_OCCTResourcePath",".");
    for (const auto key : {"CSF_StandardDefaults","CSF_PluginDefaults","CSF_XCAFDefaults","CSF_StandardLiteDefaults"})
        set(key,"StdResource");
    set("CSF_STEPDefaults","XSTEPResource");
    set("CSF_IGESDefaults","XSTEPResource");
    set("CSF_ShadersDirectory","Shaders");
    set("CSF_MDTVTexturesDirectory","Textures");
    set("CSF_XSMessage","XSMessage");
    set("CSF_SHMessage","SHMessage");
    set("CSF_MIGRATION_TYPES","StdResource/MigrationSheet.txt");
#ifdef Q_OS_WIN
    set("CSF_UnitsDefinition","UnitsAPI/Units.dat");
#endif
}
}

class ViewerApplication final : public QApplication {
public:
    using QApplication::QApplication;
    void start() {
        // Deployment checks must not touch the user's persistent model cache.
        auto cache = qgetenv("EASYVIEWER_DISABLE_CACHE") == "1"
            ? nullptr : rcv::StepCacheDialog::fromSettings();
        auto* window = new rcv::MainWindow({}, rcv::systemMemory, std::move(cache));
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->show();
        pending_.append(arguments().mid(1));
        started_ = true;
        dispatch();
    }
    bool event(QEvent* event) override {
        if (event->type() == QEvent::FileOpen) {
            const auto url = static_cast<QFileOpenEvent*>(event)->url();
            if (!url.isLocalFile() || !url.host().isEmpty()) return false;
            pending_.append(url.toLocalFile());
            if (started_) QTimer::singleShot(0, this, &ViewerApplication::dispatch);
            return true;
        }
        return QApplication::event(event);
    }
private:
    void dispatch() {
        if (pending_.isEmpty()) return;
        auto* window = qobject_cast<rcv::MainWindow*>(activeWindow());
        if (!window || !window->isVisible()) {
            window = nullptr;
            for (auto* widget : topLevelWidgets()) {
                if (widget->isVisible() && (window = qobject_cast<rcv::MainWindow*>(widget))) break;
            }
        }
        if (window) window->openFiles(std::exchange(pending_, {}));
    }
    QStringList pending_;
    bool started_ = false;
};

int main(int argc, char** argv) {
#ifdef Q_OS_WIN
    // Keep model windows grouped under one taskbar identity across builds.
    if (FAILED(SetCurrentProcessExplicitAppUserModelID(L"EasyViewer.Desktop")))
        qWarning("Could not set the EasyViewer taskbar identity");
#endif
    ViewerApplication app(argc, argv);
    locateResources();
    app.setApplicationName("EasyViewer");
    app.setApplicationVersion(EASYVIEWER_VERSION);
    app.setApplicationDisplayName(app.applicationName());
    app.setOrganizationName(app.applicationName());
#ifdef Q_OS_WIN
    // Match Explorer's native resource selection for caption and taskbar
    // sizes between ICO entries, including 24/48 px on a 150% desktop.
    QIcon icon(QStringLiteral(":/icons/EasyViewer.ico"));
    for (int size : {16, 20, 24, 28, 40, 48, 56}) {
        auto handle = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),
            MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_DEFAULTCOLOR));
        if (!handle) continue;
        const auto image = QImage::fromHICON(handle);
        DestroyIcon(handle);
        if (!image.isNull()) icon.addPixmap(QPixmap::fromImage(image));
    }
    app.setWindowIcon(icon);
#endif
    app.start();
    return app.exec();
}
