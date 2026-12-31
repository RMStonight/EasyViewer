#pragma once
#include "core/ImportBudget.h"
#include "core/OpenQueue.h"
#include "cad/StepPreview.h"
#include <QElapsedTimer>
#include <QMainWindow>
#include <optional>

class QLabel;
class QPushButton;
class QProgressBar;
class QStackedWidget;
class QToolButton;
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
    qint64 previewNs() const { return previewNs_; }
    qint64 shadedPreviewNs() const { return shadedPreviewNs_; }
    void openFiles(const QStringList& paths);
    void openFile(const QString& path) { openFiles({path}); }
    void replaceFile(const QString& path);
    bool loading() const;
    void cancelLoad();
signals:
    void opened();
    void openFailed(QString reason);
    void openDiagnostic(rcv::ImportError code);
    void previewDrawn(quint64 generation, int ready, int total, bool outline, bool cache);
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
    QAction* edges_;
    std::optional<bool> previousEdges_;
    AssemblyPanel* assembly_;
    QStackedWidget* trees_;
    AssemblyPanel* previewPanel_ = nullptr;
    struct PreviewUi {
        StepPreviewPtr frame;
        QElapsedTimer request;
        qint64 firstNs = 0, shadedNs = 0;
        QString title, info, tooltip, measureTip, clipTip;
        bool treeHidden = true;
    };
    std::optional<PreviewUi> preview_;
    qint64 previewNs_ = 0, shadedPreviewNs_ = 0;
    QAction *focusPart_, *transparentPart_;
    QToolButton* selectButton_;
    void showPreview(StepPreviewPtr frame, const QString& name, QElapsedTimer timer);
    void endPreview(bool installed);
    AssemblyPanel* currentTree() const;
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
#ifdef RCV_ENABLE_SLDPRT
    std::shared_ptr<std::atomic_bool> sldStop_;
    qint64 sldReadyNs_ = 0;
    void finishSldprt(ImportResult result, const QElapsedTimer& timer);
#endif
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
