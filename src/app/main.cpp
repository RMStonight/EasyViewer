#include "app/MainWindow.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileOpenEvent>
#include <QTimer>
#include <utility>

namespace {
// Only the staged application carries its own OCCT data. Apply the same
// layout as the installed OCCT env.sh, scoped to this process.
void locateResources() {
    const QDir data(QCoreApplication::applicationDirPath() + "/../Resources/occt");
    if (!data.exists()) return;
    const auto set = [&](const char* key, const char* suffix){
        qputenv(key,QFile::encodeName(QDir::cleanPath(data.filePath(suffix))));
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
}
}

class ViewerApplication final : public QApplication {
public:
    using QApplication::QApplication;
    void start() {
        auto* window = new rcv::MainWindow;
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
    ViewerApplication app(argc, argv);
    locateResources();
    app.setApplicationName("EasyViewer");
    app.setApplicationDisplayName(app.applicationName());
    app.setOrganizationName(app.applicationName());
    app.start();
    return app.exec();
}
