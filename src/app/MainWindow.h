#pragma once
#include "core/ImportBudget.h"
#include "core/OpenQueue.h"
#include <QMainWindow>

class QLabel;
class QPushButton;
class QProgressBar;
namespace rcv {
class AssemblyPanel;
class ClipPanel;
class MeasurePanel;
class ModelWindows;
class StepCache;
class Viewport;
class MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(OpenQueue::Loader loader = {}, MemoryReader memory = systemMemory,
                        std::shared_ptr<StepCache> cache = {});
    ~MainWindow() override;
    Viewport* viewport() const { return viewport_; }
    qint64 treeSetupNs() const { return treeSetupNs_; }
    void openFiles(const QStringList& paths);
    void openFile(const QString& path) { openFiles({path}); }
    void replaceFile(const QString& path);
    bool loading() const;
    void cancelLoad();
signals:
    void opened();
    void openFailed(QString reason);
    void openDiagnostic(rcv::ImportError code);
protected:
    void closeEvent(QCloseEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;
    bool eventFilter(QObject*, QEvent*) override;
private:
    friend class ModelWindows;
    explicit MainWindow(std::shared_ptr<ModelWindows> windows);
    std::shared_ptr<ModelWindows> windows_;
    QMenu* windowMenu_;
    QAction* showWindow_;
    AssemblyPanel* assembly_;
    ClipPanel* clip_;
    QString sourcePath_;
    QStringList openErrors_;
    bool prompting_ = false;
    MeasurePanel* measure_;
    QDockWidget* measureDock_;
    QDockWidget* assemblyDock_;
    bool fromTree_ = false;
    bool changingPickType_ = false;
    Viewport* viewport_;
    QLabel *info_, *selection_;
    QAction *glb_, *screenshot_, *reload_, *changeXtUnit_;
    QAction* stepStats_;
    qint64 submitNs_ = 0, firstFrameNs_ = 0, treeSetupNs_ = 0;
    void showStepStats();
    QProgressBar* progress_;
    QPushButton *cancel_, *warnings_, *failures_, *xtUnitButton_;
    void changeXtUnit();
    void updateSelection();
    void updateMeasurementInputs();
    bool confirmEndSession(bool closing);
    bool exportView();
    void exportModel();
    void updateActions();
    QString saveTarget(bool glb, bool& overwrite);
    bool installDocument(DocumentPtr document, const QString& source = {});
    void showLoadState(const QString& message, bool cancelling);
    void showOpenErrors(const QStringList& errors);
};
}
