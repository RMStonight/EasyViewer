#include <QElapsedTimer>
#include "app/MainWindow.h"
#include "core/LocalPath.h"
#include "cad/Demo.h"
#include "app/AssemblyPanel.h"
#include "app/ClipPanel.h"
#include "app/MeasurePanel.h"
#include "cad/Construction.h"
#include <BRepAdaptor_Surface.hxx>
#include <TopoDS.hxx>
#include "app/OrientationTools.h"
#include "app/PngExport.h"
#include <QDockWidget>
#include <QScopedValueRollback>
#include "app/ModelWindows.h"
#include "app/MeasureTools.h"
#include "cad/GlbExport.h"
#include "cad/XtImport.h"
#include "view/Viewport.h"
#include <TopExp_Explorer.hxx>
#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QTimer>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QDragEnterEvent>
#include <QCloseEvent>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QScreen>
#include <QStackedWidget>
#include <QStatusBar>
#include <QToolBar>
#include <array>

namespace rcv {
namespace {
constexpr std::array xtUnitFactors{XtDefaultMmPerUnit, 1., 25.4};
int xtUnitIndex(const QString& sourceUnit) {
    return sourceUnit == "mm" ? 1 : sourceUnit == "inch" ? 2 : 0;
}
QString mm(double n) { return QString::number(std::abs(n) < .005 ? 0. : n, 'f', 2); }
QStringList droppedFiles(const QMimeData* mime) {
    QStringList paths;
    for (const auto& url : mime->urls()) {
        if (!url.isLocalFile() || !url.host().isEmpty()) return {};
        const auto file = url.toLocalFile();
        if (!isLocalPath(file)) return {};
        paths << file;
    }
    return paths;
}
}
MainWindow::MainWindow(OpenQueue::Loader loader, MemoryReader memory, std::shared_ptr<StepCache> cache)
    : MainWindow(std::make_shared<ModelWindows>(std::move(loader),std::move(memory),std::move(cache))) {}

MainWindow::MainWindow(std::shared_ptr<ModelWindows> windows)
    : windows_(std::move(windows)), viewport_(new Viewport(this)) {
    setAcceptDrops(true);
    // The OCCT surface has its own native child. Explicitly register it as
    // a drop site as well as the surrounding Qt window.
    viewport_->setAcceptDrops(true);
    viewport_->installEventFilter(this);
    setWindowTitle(tr("方向测试块 — EasyViewer"));
    setCentralWidget(viewport_);
    resize(QSize(1200,800).boundedTo(screen()->availableSize() * .90));
    auto* file = menuBar()->addMenu(tr("文件"));
    auto* open = file->addAction(tr("打开…"), QKeySequence::Open, this, [this]{
        const auto paths = QFileDialog::getOpenFileNames(this, tr("打开本地模型（可多选）"), {},
#ifdef RCV_ENABLE_SLDPRT
            tr("三维模型 (*.step *.stp *.x_t *.iges *.igs *.stl *.glb *.sldprt *.STEP *.STP *.X_T *.IGES *.IGS *.STL *.GLB *.SLDPRT);;"
               "SOLIDWORKS 零件（实验性） (*.sldprt *.SLDPRT);;"
#else
            tr("三维模型 (*.step *.stp *.x_t *.iges *.igs *.stl *.glb *.STEP *.STP *.X_T *.IGES *.IGS *.STL *.GLB);;"
#endif
               "STEP 模型 (*.step *.stp *.STEP *.STP);;Parasolid 文本 (*.x_t *.X_T);;所有文件 (*)"));
        if (!paths.isEmpty()) openFiles(paths);
    });
    open->setObjectName("openModels");
    open->setToolTip(tr("打开一个或多个本地模型，也可直接拖入窗口。每个模型在独立窗口中显示。"));
    reload_ = file->addAction(tr("重新载入当前模型"), QKeySequence::Refresh, this,
                              [this]{ replaceFile(sourcePath_); });
    reload_->setObjectName("reloadModel");
    changeXtUnit_ = file->addAction(tr("更改 X_T 源单位…"), this, &MainWindow::changeXtUnit);
    changeXtUnit_->setObjectName("changeXtUnit");
    changeXtUnit_->setToolTip(tr("X_T 默认按米读入。若尺寸不符，可更改源单位并重新载入当前模型。"));
    screenshot_ = file->addAction(tr("截图…"),Qt::CTRL | Qt::SHIFT | Qt::Key_P,
        this,[this]{ exportView(); });
    screenshot_->setObjectName("exportPng");
    screenshot_->setToolTip(tr("将当前视口保存为 PNG，包含剖切和可见测量标注"));
    glb_ = file->addAction(tr("导出 GLB（完整模型，含隐藏零件）…"),
                           Qt::CTRL | Qt::SHIFT | Qt::Key_E,this,&MainWindow::exportModel);
    glb_->setObjectName("exportGlb");
    glb_->setIconText(tr("导出 GLB…"));
    if (windows_->hasCache()) {
        file->addSeparator();
        auto* manage = file->addAction(tr("管理模型缓存…"), this, [this]{ windows_->manageCache(this); });
        manage->setObjectName("manageStepCache");
        manage->setMenuRole(QAction::NoRole);
        file->addSeparator();
    }
    file->addAction(tr("关闭窗口"), QKeySequence::Close, this, &QWidget::close);
    auto* view = menuBar()->addMenu(tr("视图"));
    auto* bar = addToolBar(tr("模型"));
    bar->setMovable(false);
    // Qt uses the toolbar's icon size when painting its direct tool buttons.
    bar->setIconSize(modelToolIconSize);
    bar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    bar->addAction(open);
    auto* afterMeasure = bar->addSeparator();
    auto* fit = view->addAction(tr("适应窗口"), Qt::Key_F, viewport_, &Viewport::fit);
    bar->addAction(fit);
    auto* zoomIn = view->addAction(tr("放大"), viewport_, [this]{ viewport_->zoom(1.25); });
    zoomIn->setShortcuts({QKeySequence::ZoomIn, QKeySequence(Qt::CTRL | Qt::Key_Equal)});
    view->addAction(tr("缩小"), QKeySequence::ZoomOut, viewport_, [this]{ viewport_->zoom(.8); });
    auto* directions = view->addMenu(tr("标准视图"));
    bar->addSeparator();
    bar->addWidget(new OrientationTools(directions, viewport_, bar));
    bar->addSeparator();
    auto* gizmo = view->addAction(tr("交互坐标轴"));
    gizmo->setObjectName("interactiveAxes");
    gizmo->setCheckable(true);
    gizmo->setChecked(true);
    connect(gizmo,&QAction::toggled,viewport_,&Viewport::enableGizmo);
    edges_ = view->addAction(tr("显示边线"));
    edges_->setObjectName("showEdges");
    edges_->setCheckable(true);
    edges_->setChecked(true);
    connect(edges_, &QAction::toggled, viewport_, &Viewport::setEdges);
    bar->addAction(edges_);
    auto* scrolling = view->addAction(tr("双指滚动用于缩放"));
    scrolling->setCheckable(true);
    connect(scrolling, &QAction::toggled, viewport_, &Viewport::setScrollZoom);
    view->addAction(tr("取消或清除选择"), Qt::Key_Escape, this, [this]{
        if (viewport_->cancelGizmoGesture()) return;
        if (loading()) cancelLoad();
        else if (measure_->active()) {
            if (!measure_->escape()) measureDock_->hide();
        } else viewport_->clearSelection();
    });
    assemblyDock_ = new QDockWidget(tr("模型结构"), this);
    assemblyDock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    assemblyDock_->setFeatures(QDockWidget::DockWidgetClosable);
    assembly_ = new AssemblyPanel;
    trees_ = new QStackedWidget;
    trees_->addWidget(assembly_);
    assemblyDock_->setWidget(trees_);
    addDockWidget(Qt::LeftDockWidgetArea,assemblyDock_);
    assemblyDock_->hide();
    view->addAction(assemblyDock_->toggleViewAction());
    auto* parts = menuBar()->addMenu(tr("零件"));
    focusPart_ = parts->addAction(tr("定位选中"), Qt::SHIFT | Qt::Key_F, assembly_, &AssemblyPanel::focusSelected);
    parts->addAction(tr("隐藏选中"), Qt::Key_H, this, [this]{ currentTree()->hideSelected(); });
    auto* isolate = parts->addAction(tr("隔离"), Qt::Key_I, this, [this]{ currentTree()->isolate(); });
    parts->addAction(tr("恢复隔离"), Qt::SHIFT | Qt::Key_I, this, [this]{ currentTree()->restoreIsolation(); });
    parts->addAction(tr("显示全部"), this, [this]{ currentTree()->showAll(); });
    transparentPart_ = parts->addAction(tr("切换临时透明"), assembly_, &AssemblyPanel::toggleTransparent);
    bar->addSeparator();
    bar->addAction(isolate);
    connect(assembly_, &AssemblyPanel::selectionRequested, this, [this](const QSet<int>& nodes, bool userPick){
        if (preview_) return;
        if (measure_->active() && measure_->mode() != MeasureMode::Bounds) {
            if (userPick && nodes.size() == 1 && measure_->mode() == MeasureMode::Minimum &&
                viewport_->pickType() == TopAbs_SOLID) {
                auto doc = viewport_->document();
                int i = *nodes.begin();
                measure_->acceptPick({doc->generation,i,doc->nodes.at(i).shape});
            }
            return;
        }
        // Keep a selected parent row when highlighting its visible leaves.
        QScopedValueRollback guard(fromTree_, true);
        viewport_->selectNodes(nodes);
    });
    connect(assembly_, &AssemblyPanel::focusRequested, viewport_, &Viewport::focusNodes);
    connect(assembly_, &AssemblyPanel::displayChanged, this, [this]{
        if (preview_) return;
        viewport_->applyDisplay(assembly_->hidden(),assembly_->transparent());
        measure_->onHidden(assembly_->hidden());
    });
    connect(assembly_, &AssemblyPanel::hint, this, [this](const QString& text){
        statusBar()->showMessage(text,4000);
    });
    connect(viewport_, &Viewport::selectionChanged, this, [this]{
        if (preview_) return;
        const auto nodes = viewport_->selectedNodes();
        if (!fromTree_) assembly_->selectFromView(nodes);
        if (!changingPickType_ && (!measure_->active() || measure_->mode() == MeasureMode::Bounds))
            measure_->setSelection(nodes);
    });
    measureDock_ = new QDockWidget(tr("测量"), this);
    measureDock_->setObjectName("measureDock");
    setCorner(Qt::TopLeftCorner, Qt::TopDockWidgetArea);
    setCorner(Qt::TopRightCorner, Qt::TopDockWidgetArea);
    measureDock_->setAllowedAreas(Qt::TopDockWidgetArea);
    auto* title = new QWidget(measureDock_);
    title->setFixedHeight(0);
    measureDock_->setTitleBarWidget(title);
    measureDock_->setFeatures(QDockWidget::DockWidgetClosable);
    measure_ = new MeasurePanel;
    measureDock_->setWidget(measure_);
    addDockWidget(Qt::TopDockWidgetArea,measureDock_);
    measureDock_->hide();
    auto* action = measureDock_->toggleViewAction();
    action->setShortcut(Qt::Key_M);
    auto* measuring = menuBar()->addMenu(tr("测量"));
    measuring->addAction(action);
    auto* select = selectButton_ = createModeButton(bar);
    select->setObjectName("selectButton");
    select->setText(tr("选择"));
    select->setToolTip(tr("选择单个实体或结构，按住 %1 可多选。右键可隐藏或设置透明，右键拖动平移。").arg(multiSelectKey));
    select->setIcon(QIcon(new SelectionIcon));
    select->setCheckable(true);
    select->setChecked(true);
    bar->insertWidget(afterMeasure,select);
    auto* measureButton = createMeasureButton(action, bar);
    bar->insertWidget(afterMeasure,measureButton);
    // An accessibility toggle updates the button and QAction check marks
    // without firing QAction::triggered. Keep the dock in sync in that case.
    connect(measureButton, &QToolButton::toggled, this, [this](bool checked) {
        if (preview_) return;
        if (checked == measureDock_->isHidden()) measureDock_->setVisible(checked);
    });
    connect(select, &QToolButton::toggled, this, [this,select](bool checked){
        if (checked) measureDock_->hide();
        else if (!measureDock_->isVisible()) select->setChecked(true);
    });
    connect(measureDock_, &QDockWidget::visibilityChanged, this, [this,select](bool shown){
        if (shown && preview_) { measureDock_->hide(); return; }
        // A minimized main window may temporarily obscure the dock.
        if (isMinimized()) return;
        select->setChecked(!shown);
        if (shown && !measure_->active()) {
            measure_->activate();
        } else if (!shown && measure_->active()) {
            measure_->deactivate();
            viewport_->captureMeasurements(false);
            viewport_->showInputs({},{});
            viewport_->setPickType(TopAbs_SHAPE);
        }
        updateSelection();
    });
    connect(measure_, &MeasurePanel::pickTypeRequested, this, [this](TopAbs_ShapeEnum type){
        // Changing local topology clears OCCT's selection. Keep the previous
        // body selection for Bounds, independent of the local A/B inputs.
        QScopedValueRollback guard(changingPickType_, true);
        viewport_->setPickType(type, measure_->pointSource(), measure_->faceSource());
        const bool capture = type != TopAbs_SHAPE || measure_->mode() == MeasureMode::Diameter;
        viewport_->captureMeasurements(capture);
        if (!capture && !measure_->selection().isEmpty())
            viewport_->selectNodes(measure_->selection());
    });
    connect(measure_, &MeasurePanel::inputsChanged, this, &MainWindow::updateMeasurementInputs);
    connect(measure_, &MeasurePanel::annotationsChanged, this, [this]{
        viewport_->setPins(measure_->annotations());
    });
    connect(measure_, &MeasurePanel::hint, this, [this](const QString& text){
        statusBar()->showMessage(text,4000);
    });
    connect(viewport_, &Viewport::measurementPicked, this, [this]{
        if (preview_) return;
        auto p = viewport_->hovered();
        if (p.valid()) measure_->acceptPick(p);
        else if (isGuide(measure_->pointSource()))
            statusBar()->showMessage(tr("这里无法构造%1，请选择可见、完整且光滑的原始几何。")
                                     .arg(MeasurePanel::guideName(measure_->pointSource())),2500);
        else if (const auto doc = viewport_->document(); doc && doc->hasSldprtIndex())
            statusBar()->showMessage(tr("未命中可测几何。请放大后选取当前工具支持的可见原始几何。"),3500);
        else if (doc && doc->recovery)
            statusBar()->showMessage(tr("未命中可测对象。恢复片体仅供预览，请点选完整零件上的可见几何。"),3500);
        else statusBar()->showMessage(tr("未命中，请靠近所需几何再点选。"),2500);
    });
    auto* selectionMenu = new QMenu(this);
    selectionMenu->setObjectName("selectionMenu");
    selectionMenu->addAction(tr("隐藏"), assembly_, &AssemblyPanel::hideSelected)
        ->setObjectName("hideSelection");
    auto* transparent = selectionMenu->addAction(tr("透明"), this, [this]{
        assembly_->toggleTransparent();
        viewport_->clearSelection(); // Reveal the new appearance without the selection tint.
    });
    transparent->setObjectName("toggleSelectionTransparency");
    connect(viewport_, &Viewport::selectionChanged, selectionMenu, &QMenu::hide);
    connect(assembly_, &AssemblyPanel::displayChanged, selectionMenu, &QMenu::hide);
    connect(measureDock_, &QDockWidget::visibilityChanged, selectionMenu, &QMenu::hide);
    connect(viewport_, &Viewport::selectionMenuRequested, this, [this,selectionMenu,transparent](QPoint pos){
        if (preview_ || measure_->active() || viewport_->clipped()) return;
        const auto selected = viewport_->selectedNodes();
        if (selected.isEmpty() || selected != assembly_->selectedLeaves()) return;
        transparent->setText(assembly_->transparent().contains(selected) ? tr("取消透明") : tr("透明"));
        selectionMenu->popup(pos);
    });
    clip_ = new ClipPanel(this);
    addDockWidget(Qt::RightDockWidgetArea,clip_);
    clip_->hide();
    auto* clip = clip_->toggleViewAction();
    clip->setShortcut(Qt::Key_S);
    view->addAction(clip);
    bar->addAction(clip);
    bar->addAction(screenshot_);
    bar->addAction(glb_);
    connect(clip_, &ClipPanel::planeChanged, this, [this](int axis,double position,bool flip){
        viewport_->setClip(axis,position,flip);
        measure_->setClipped(axis >= 0);
        updateActions();
        if (axis < 0) measure_->setSelection(viewport_->selectedNodes());
    });
    windowMenu_ = menuBar()->addMenu(tr("窗口"));
    windowMenu_->setObjectName("modelWindows");
    showWindow_ = new QAction(this);
    showWindow_->setMenuRole(QAction::NoRole);
    showWindow_->setCheckable(true);
    connect(showWindow_, &QAction::triggered, this, [this]{
        if (isMinimized()) showNormal();
        raise();
        activateWindow();
    });
    auto* help = menuBar()->addMenu(tr("帮助"));
    help->addAction(tr("显示视口尺寸"), this, [this]{ statusBar()->showMessage(viewport_->diagnostic(), 10000); });
    stepStats_ = help->addAction(tr("模型加载统计…"), this, &MainWindow::showStepStats);
    stepStats_->setObjectName("stepStats");
    connect(viewport_, &Viewport::sceneSubmitted, this, [this](qint64 elapsed){ submitNs_ = elapsed; });
    connect(viewport_, &Viewport::previewFrameDrawn, this, [this](quint64 generation) {
        if (!preview_ || preview_->frame->generation != generation) return;
        const auto& frame = *preview_->frame;
        const bool outline = frame.stage == StepPreview::Stage::Outline;
        const auto elapsed = preview_->request.nsecsElapsed();
        if (!preview_->firstNs) preview_->firstNs = elapsed;
        if (!outline && !preview_->shadedNs) preview_->shadedNs = elapsed;
        emit previewDrawn(generation,frame.ready,int(frame.meshes.size()),outline,frame.stage == StepPreview::Stage::Cache);
    });
    connect(viewport_, &Viewport::previewFailed, this, [this](quint64 generation) {
        if (preview_ && preview_->frame->generation == generation) endPreview(false);
    });
    selection_ = new QLabel;
    selection_->setObjectName("selectionInfo");
    selection_->setTextFormat(Qt::PlainText);
    selection_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    info_ = new QLabel;
    info_->setTextFormat(Qt::PlainText);
    info_->setObjectName("modelInfo");
    progress_ = new QProgressBar;
    progress_->setRange(0,0);
    progress_->setFixedWidth(100);
    cancel_ = new QPushButton(tr("取消"));
    cancel_->setObjectName("cancelLoad");
    failures_ = new QPushButton;
    failures_->setObjectName("openErrors");
    failures_->hide();
    connect(failures_, &QPushButton::clicked, this, [this]{
        QMessageBox log(QMessageBox::Warning,tr("未打开的文件"),openErrors_.join("\n"),QMessageBox::Ok,this);
        log.setTextFormat(Qt::PlainText);
        log.exec();
    });
    warnings_ = new QPushButton;
    warnings_->hide();
    xtUnitButton_ = new QPushButton;
    xtUnitButton_->setObjectName("xtUnitButton");
    xtUnitButton_->setToolTip(changeXtUnit_->toolTip());
    connect(xtUnitButton_, &QPushButton::clicked, changeXtUnit_, &QAction::trigger);
    statusBar()->addWidget(selection_, 1);
    statusBar()->addPermanentWidget(progress_);
    statusBar()->addPermanentWidget(cancel_);
    statusBar()->addPermanentWidget(failures_);
    statusBar()->addPermanentWidget(warnings_);
    statusBar()->addPermanentWidget(xtUnitButton_);
    statusBar()->addPermanentWidget(info_);
    progress_->hide();
    cancel_->hide();
    connect(cancel_, &QPushButton::clicked, this, &MainWindow::cancelLoad);
    connect(warnings_, &QPushButton::clicked, this, [this]{
        QMessageBox::warning(this, tr("导入诊断"), viewport_->document()->warnings.join("\n"));
    });
    connect(viewport_, &Viewport::selectionChanged, this, &MainWindow::updateSelection);
    connect(viewport_, &Viewport::hoverChanged, this, &MainWindow::updateSelection);
    connect(viewport_, &Viewport::initialized, this, [this]{
        viewport_->applyDisplay(assembly_->hidden(), assembly_->transparent());
        viewport_->setPickType(measure_->active() ? measure_->pickType() : TopAbs_SHAPE,
                               measure_->active() ? measure_->pointSource() : SnapKind::Original,
                               measure_->active() ? measure_->faceSource() : FaceUse::Bounded);
        if (measure_->active()) updateMeasurementInputs();
        viewport_->setPins(measure_->annotations());
        clip_->apply();
    });
    connect(viewport_, &Viewport::failed, this, [this](const QString& error){
        statusBar()->showMessage(error, viewport_->ready() ? 5000 : 0);
    });
    installDocument(makeDemo());
    windows_->attach(this);
}

void MainWindow::updateMeasurementInputs() {
    if (!measure_->active() || (measure_->previewingGuide() && measure_->result().ok()))
        return viewport_->showInputs({},{});
    viewport_->showInputs(measure_->first(),measure_->second(),measure_->visibleGuides(),measure_->precision());
}

void MainWindow::updateSelection() {
    if (preview_) {
        selection_->setText(tr("预览中，可旋转或缩放。几何核验后可测量。"));
        return;
    }
    const auto selected = viewport_->selected();
    const auto hover = viewport_->hovered();
    const bool preview = hover.valid() && (!selected.valid() || hover.node != selected.node
        || hover.snap != selected.snap || hover.parameter != selected.parameter || !hover.shape.IsSame(selected.shape));
    const auto& pick = preview ? hover : selected;
    if (!pick.valid()) {
#ifdef Q_OS_WIN
        selection_->setText(tr("中键或 Alt 拖动旋转    右键或 Shift+Alt 拖动平移    滚轮缩放    F 适应"));
#else
        selection_->setText(tr("中键或 ⌥ 拖动旋转    右键或 ⇧⌥ 拖动平移    滚轮缩放    F 适应"));
#endif
        return;
    }
    auto label = preview ? tr("悬停") : tr("已选");
    const auto type = viewport_->pickType();
    if (isGuide(pick.snap)) {
        label = MeasurePanel::guideName(pick.snap);
        if (pick.aligned) label += tr(" · 已吸附轴向极点");
        if (const auto frame = guideFrame(pick))
            label += tr("    X %1    Y %2    Z %3 mm")
                .arg(mm(frame->origin.X()),mm(frame->origin.Y()),mm(frame->origin.Z()));
    } else if (type == TopAbs_VERTEX && pick.isPoint()) {
        const auto p = snappedPoint(pick);
        label += pick.isMidpoint() ? tr("线段中点")
            : pick.snap == SnapKind::CircleCenter ? tr("圆心")
            : pick.snap == SnapKind::Extremum ? tr("曲线极点") : tr("顶点");
        if (pick.snap == SnapKind::CircleCenter)
            if (const auto r = circleRadius(pick.shape))
                label += tr("   Ø%1   R%2 mm").arg(mm(2. * *r),mm(*r));
        if (p) label += tr("    X %1    Y %2    Z %3 mm").arg(mm(p->X()), mm(p->Y()), mm(p->Z()));
    } else {
        const auto doc = viewport_->document();
        if (pick.sldBinding && pick.shape.ShapeType()==TopAbs_FACE) {
            switch (BRepAdaptor_Surface(TopoDS::Face(pick.shape),false).GetType()) {
            case GeomAbs_Plane: label += tr("平面"); break;
            case GeomAbs_Cylinder: label += tr("圆柱面"); break;
            case GeomAbs_Cone: label += tr("圆锥面"); break;
            case GeomAbs_Torus: label += tr("圆环面"); break;
            case GeomAbs_Sphere: label += tr("球面"); break;
            default: label += tr("面"); break;
            }
        } else if (pick.sldBinding && measure_->mode() == MeasureMode::Diameter) label += tr("圆边");
        else if (type == TopAbs_EDGE) label += tr("边");
        else if (type == TopAbs_FACE) label += tr("面");
        else if (!doc->meshOnly() && TopExp_Explorer(pick.shape, TopAbs_SOLID).More()) label += tr("实体");
        else label += tr("结构");
        label += "    " + doc->nodes[pick.node].name;
        if (doc->recovery) {
            switch (doc->stepAccess(doc->nodes[pick.node])) {
            case StepAccess::Full: label += tr(" · 可精确测量"); break;
            case StepAccess::Local: label += tr(" · 仅可测已核验的局部几何"); break;
            case StepAccess::Preview: label += tr(" · 仅预览"); break;
            }
        }
        if (!preview && !measure_->active()) label += tr("    右键可隐藏或设置透明");
    }
    selection_->setText(label);
}

void MainWindow::openFiles(const QStringList& paths) {
    windows_->enqueue(paths);
}

void MainWindow::replaceFile(const QString& path) {
    if (prompting_) return;
    // Only the published document owns the chosen unit, even after a failed or cancelled change.
    const auto doc = viewport_->document();
    if (doc && doc->sourceFormat == "X_T" && QFileInfo(path) == QFileInfo(sourcePath_))
        windows_->replace(this, path, xtUnitFactors.at(xtUnitIndex(doc->sourceUnit)));
    else windows_->replace(this, path);
}

void MainWindow::changeXtUnit() {
    const auto doc = viewport_->document();
    if (prompting_ || loading() || !doc || doc->sourceFormat != "X_T" || sourcePath_.isEmpty()) return;
    const QScopedValueRollback guard(prompting_, true);
    QInputDialog units(this);
    units.setObjectName("xtUnits");
    units.setWindowTitle(tr("更改 X_T 源单位"));
    units.setLabelText(tr("请选择源文件使用的长度单位。X_T 默认按米读入。\n更改后将重新载入当前模型，测量结果仍以毫米显示。"));
    units.setComboBoxItems({tr("米 (m)"),tr("毫米 (mm)"),tr("英寸 (in)")});
    units.setComboBoxEditable(false);
    const int current = xtUnitIndex(doc->sourceUnit);
    units.setTextValue(units.comboBoxItems().at(current));
    units.setOkButtonText(tr("重新载入"));
    units.setCancelButtonText(tr("取消"));
    if (units.exec() != QDialog::Accepted) return;
    const int selected = units.comboBoxItems().indexOf(units.textValue());
    if (selected < 0 || selected == current) return;
    windows_->replace(this, sourcePath_, xtUnitFactors.at(selected));
}

bool MainWindow::loading() const { return windows_->busy(); }
void MainWindow::cancelLoad() { windows_->cancel(); }

AssemblyPanel* MainWindow::currentTree() const {
    return preview_ ? previewPanel_ : assembly_;
}

void MainWindow::showPreview(StepPreviewPtr frame, const QString& name, QElapsedTimer timer) {
    // The real model, selection and measure session remain untouched until
    // setDocument succeeds. Only the provisional panel knows these indices.
    if (!viewport_->showPreview(*frame)) { endPreview(false); return; }
    if (!previewPanel_) {
        previewPanel_ = new AssemblyPanel;
        previewPanel_->setObjectName("previewAssembly");
        trees_->addWidget(previewPanel_);
        connect(previewPanel_, &AssemblyPanel::displayChanged, this, [this]{
            if (preview_) viewport_->setPreviewHidden(previewPanel_->hidden());
        });
        connect(previewPanel_, &AssemblyPanel::prioritize, this, [this](int row) {
            if (preview_ && preview_->frame->stage == StepPreview::Stage::Mesh)
                windows_->prioritize(this,row);
        });
        connect(previewPanel_, &AssemblyPanel::hint, this, [this](const QString& text){
            if (preview_) statusBar()->showMessage(text,4000);
        });
    }
    if (!preview_) {
        auto* measure = measureDock_->toggleViewAction();
        auto* clip = clip_->toggleViewAction();
        preview_.emplace(PreviewUi{frame, timer, 0, 0, windowTitle(), info_->text(), info_->toolTip(),
                                   measure->toolTip(), clip->toolTip(), assemblyDock_->isHidden()});
        const auto hint = tr("预览期间不可测量、剖切或导出。请等待原始几何核验。");
        for (auto* action : {measure,clip}) {
            action->setEnabled(false);
            action->setToolTip(hint);
        }
        focusPart_->setEnabled(false);
        transparentPart_->setEnabled(false);
        selectButton_->setEnabled(false);
        if (auto* menu = findChild<QMenu*>("selectionMenu")) menu->hide();
        setWindowTitle(tr("%1 — 加载预览 — EasyViewer").arg(name));
        showWindow_->setText(QString(windowTitle()).replace("&","&&"));
        info_->setToolTip(hint);
        trees_->setCurrentWidget(previewPanel_);
        if (assemblyDock_->isHidden()) {
            assemblyDock_->show();
            resizeDocks({assemblyDock_},{250},Qt::Horizontal);
        }
        updateActions();
        updateSelection();
    }
    preview_->frame = frame;
    previewPanel_->setPreview(frame);
    const auto type = frame->stage == StepPreview::Stage::Outline ? tr("轮廓预览")
        : frame->stage == StepPreview::Stage::Cache ? tr("缓存预览") : tr("着色预览");
    info_->setText(tr("%1 · %2/%3 个定义已有图形 · 暂不可测量")
                       .arg(type).arg(frame->ready).arg(frame->meshes.size()));
}

void MainWindow::endPreview(bool installed) {
    if (!preview_) return;
    if (installed) {
        assembly_->adoptPreviewState(*previewPanel_);
        if (!assembly_->hidden().isEmpty()) {
            viewport_->applyDisplay(assembly_->hidden(),{});
            measure_->onHidden(assembly_->hidden());
        }
    } else {
        viewport_->clearPreview();
        setWindowTitle(preview_->title);
        showWindow_->setText(QString(windowTitle()).replace("&","&&"));
        info_->setText(preview_->info);
        info_->setToolTip(preview_->tooltip);
        auto* measure = measureDock_->toggleViewAction();
        auto* clip = clip_->toggleViewAction();
        measure->setEnabled(viewport_->document()->canMeasure());
        measure->setToolTip(preview_->measureTip);
        clip->setEnabled(viewport_->document()->complete);
        clip->setToolTip(preview_->clipTip);
        assemblyDock_->setVisible(!preview_->treeHidden);
    }
    trees_->setCurrentWidget(assembly_);
    previewPanel_->setDocument({});
    preview_.reset();
    focusPart_->setEnabled(true);
    transparentPart_->setEnabled(true);
    selectButton_->setEnabled(true);
    updateActions();
    updateSelection();
}

void MainWindow::showStepStats() {
    const auto doc = viewport_->document();
    if (!doc || !doc->generation || (!doc->sldprt && doc->sourceFormat != "STEP" && doc->sourceFormat != "X_T")) return;
    const bool step = doc->sourceFormat == "STEP";
    const auto& t = doc->stepTimings;
    const auto ms = [](qint64 ns){ return QString::number(ns / 1.e6, 'f', 1); };
    const auto source = t.reused ? tr("当前会话复用") : t.diskHit ? tr("本地缓存命中") : tr("解析原文件");
    QMessageBox report(QMessageBox::Information, tr("%1 加载统计").arg(doc->sourceFormat),
        firstFrameNs_ ? tr("%1 · 正式首帧 %2 秒").arg(source,QString::number(firstFrameNs_ / 1.e9,'f',2)) : source,
        QMessageBox::Ok, this);
    report.setObjectName("stepStatsReport");
    report.setOption(QMessageBox::Option::DontUseNativeDialog);
    report.setTextFormat(Qt::PlainText);
    QStringList rows;
    if (previewNs_) rows << tr("可交互预览 %1 ms").arg(ms(previewNs_));
    if (shadedPreviewNs_) rows << tr("着色预览 %1 ms").arg(ms(shadedPreviewNs_));
    if (t.outlineNs) rows << tr("轮廓准备 %1 ms（已计入读取）").arg(ms(t.outlineNs));
    if (t.preflightNs) rows << tr("内存预检 %1 ms").arg(ms(t.preflightNs));
    if (t.sourceEstimate)
        rows << tr("源文件读取预算 %1 MiB（估算新增量）").arg((t.sourceEstimate + 1048575) >> 20);
    if (doc->sldprt) {
        const auto& info = *doc->sldprt;
        const auto& s = info.stats;
        rows << tr("保存的网格 · 布局 %1 · 米转毫米").arg(info.version)
             << tr("显示体 %1/%2　空体 %3　含空面的体 %4")
                    .arg(doc->nodes.size() - 1).arg(s.bodies).arg(s.emptyBodies).arg(s.mixedBodies)
             << tr("面记录 %1　空面 %2　三角形 %3").arg(s.faces).arg(s.emptyFaces).arg(doc->displayTriangleCount)
             << tr("容器读取及解压 %1 ms　解析 %2 ms　构造网格 %3 ms")
                    .arg(ms(info.containerNs), ms(info.decodeNs), ms(info.meshNs));
#ifdef RCV_ENABLE_SLDPRT
        if (doc->hasSldprtIndex())
            rows << tr("原始几何核验 %1 ms　打开至可局部精测 %2 ms").arg(ms(info.indexNs),ms(sldReadyNs_))
                 << tr("有可精测几何的面 %1 / 非空面 %2").arg(info.measurableFaces).arg(s.faces-s.emptyFaces);
        else if (!info.source.canIndex()) rows << tr("此布局仅支持网格浏览，暂不支持精测。");
        else rows << (sldStop_ ? tr("正在后台核验原始几何…") : tr("未通过原始几何核验，保留网格显示。"));
#endif
    } else if (!step) {
        rows << tr("源单位 %1").arg(doc->sourceUnit);
        if (t.readNs) {
            rows << tr("读取及还原几何 %1 ms").arg(ms(t.readNs))
                 << tr("独立定义 %1　实例 %2　并发峰值 %3")
                         .arg(t.xt.definitions).arg(t.xt.instances).arg(t.xt.peakWorkers);
        }
    } else if (!t.diskHit && !t.reused) {
        rows << tr("读取及检查 %1 ms　转换 %2 ms").arg(ms(t.readNs),ms(t.transferNs))
             << tr("装配和拓扑 %1 ms　网格 %2 ms").arg(ms(t.extractNs),ms(t.meshNs))
             << tr("线程上限　拓扑 %1　网格 %2").arg(t.checkWorkers).arg(t.meshWorkers);
    }
    rows << tr("内容校验 %1 ms　显示提交 %2 ms").arg(ms(doc->sldprt ? doc->sldprt->verifyNs : t.fingerprintNs),ms(submitNs_));
    if (t.cacheReadNs || t.cacheWriteNs) {
        rows << tr("缓存读取 %1 ms　写入 %2 ms").arg(ms(t.cacheReadNs),ms(t.cacheWriteNs));
        if (t.cacheFallback == CacheFallback::Budget)
            rows << tr("读取缓存的内存余量不足，已保留缓存并读取源文件。");
        if (t.cacheFallback == CacheFallback::Unreadable)
            rows << (t.cacheBytes ? tr("旧缓存未能还原，已从源文件重新生成缓存。")
                                 : tr("旧缓存未能还原，本次从源文件读取。"));
        if (t.cacheWriteNs && !t.cacheBytes) rows << tr("本次未写入缓存，原文件仍可正常使用。");
    }
    if (t.reducedForPressure)
        rows << tr("系统出现内存警告，已按可用余量限制并行和预览。");
    if (step || doc->sldprt) rows << tr("累计内存等待 %1 ms（已计入首帧用时）").arg(t.pausedMs);
    if (t.limitedTransfer)
        rows << tr("转换时出现内存压力，已限制内存增量并下调后续并行度。");
    report.setInformativeText(rows.join('\n'));
    const auto limits = [](const QMap<int,int>& counts) {
        QStringList labels;
        for (auto it = counts.cbegin(); it != counts.cend(); ++it)
            labels << tr("%1 线程 × %2").arg(it.key()).arg(it.value());
        return labels.isEmpty() ? tr("无批次") : labels.join("，");
    };
    QStringList details;
    if (step && !t.diskHit && !t.reused) {
        details = QStringList{
            tr("以下为各阶段的子项，单位为毫秒。"),
            tr("初读 %1　隔离 %2　重读 %3　记录与单位 %4").arg(ms(t.parseNs),ms(t.isolateNs),ms(t.reparseNs),ms(t.validationNs)),
            tr("内核转换 %1　追溯来源 %2　释放会话 %3").arg(ms(t.convertNs),ms(t.bindNs),ms(t.releaseNs)),
            tr("拓扑 %1　范围 %2　实例色 %3").arg(ms(t.topologyNs),ms(t.boundsNs),ms(t.styleNs)),
            tr("预览装配扫描 %1　显示数据提取 %2").arg(ms(t.previewScanNs),ms(t.previewCopyNs)),
            tr("测量权限 %1　源文件复核 %2").arg(ms(t.permissionNs),ms(t.verifyNs)),
            tr("首轮剖分 %1　逐面重试 %2　未完成批次 %3").arg(ms(t.initialMeshNs),ms(t.retryNs)).arg(t.failedBatches),
            tr("重试 %1 面（含二次尝试 %2 面）　恢复 %3 面　排除 %4 面")
                .arg(t.retryFaces).arg(t.secondAttempts).arg(t.recovered).arg(t.omitted),
            tr("进程 CPU 用时（含并行线程）"),
            tr("读取 %1　转换 %2　装配含网格 %3").arg(ms(t.readCpuNs),ms(t.transferCpuNs),ms(t.prepareCpuNs)),
            tr("各批次的线程上限及批次数"),
            tr("拓扑　%1").arg(limits(t.checkLimits)),
            tr("网格　%1").arg(limits(t.meshLimits)),
            tr("准备显示耗时最长的零件定义（按源装配顺序编号）")};
        for (const auto& d : t.slowest)
            details << tr("#%1　%2 面　总计 %3　拓扑 %4　网格 %5（首轮 %6　重试 %7 面耗时 %8　排除 %9 面）")
                .arg(d.ordinal).arg(d.faces).arg(ms(d.totalNs),ms(d.checkNs),ms(d.meshNs),ms(d.initialMeshNs))
                .arg(d.retryFaces).arg(ms(d.retryNs)).arg(d.omitted);
        if (t.convertPeakBytes && t.convertRssPeakBytes) {
            const auto mib = [](quint64 bytes){ return QString::number(bytes / 1048576., 'f', 1); };
#ifdef Q_OS_WIN
            details << tr("内核转换前后私有提交 %1 → %2 MiB").arg(mib(t.preTransferFootprintBytes),mib(t.convertFootprintBytes))
                    << tr("截至转换完成的进程峰值　提交量 %1 MiB　工作集 %2 MiB")
#else
            details << tr("内核转换前后进程占用 %1 → %2 MiB").arg(mib(t.preTransferFootprintBytes),mib(t.convertFootprintBytes))
                    << tr("截至转换完成的进程峰值　物理占用 %1 MiB　RSS %2 MiB")
#endif
                           .arg(mib(t.convertPeakBytes),mib(t.convertRssPeakBytes));
        }
#ifdef Q_OS_WIN
        if (!t.kernel.isEmpty()) {
            const auto k = [&](const char* name) { return t.kernel.value(QString::fromLatin1(name)); };
            details << tr("OCCT 转换明细（毫秒，父项包含子项）")
                    << tr("曲线补建 %1　投影 %2 次　投影网格 %3").arg(ms(k("addPCurveNs"))).arg(k("projectCalls")).arg(ms(k("gridNs")))
                    << tr("投影优化 %1 次　回退 %2 次　候选搜索 %3")
                           .arg(k("projectionCalls")).arg(k("projectionFallbacks")).arg(ms(k("projectionSearchNs")))
                    << tr("拓扑副本　实际创建 %1　避免创建 %2　回退 %3")
                           .arg(k("emptyCopies")).arg(k("avoidedCopies")).arg(k("lazyCopyFallbacks"))
                    << tr("自交处理 %1　单边 %2　相邻 %3　非相邻 %4").arg(ms(k("selfNs")),ms(k("singleNs")),ms(k("adjacentNs")),ms(k("nonAdjacentNs")))
                    << tr("分组排除 %1 对　送入线段求交 %2 对").arg(k("intersectionSkippedPairs")).arg(k("intersectionCandidates"))
                    << tr("拓扑替换 %1　同参数检查 %2　面方向 %3").arg(ms(k("applyNs")),ms(k("sameParameterNs")),ms(k("orientationNs")));
        }
#endif
        if (t.preflightNs) {
            constexpr auto MiB = 1024 * 1024;
#ifdef Q_OS_WIN
            if (t.beforeRelease && t.afterRelease)
                details << tr("读取会话释放前后私有提交 %1 → %2 MiB").arg(t.beforeRelease / MiB).arg(t.afterRelease / MiB);
#else
            details << tr("读取会话释放前后进程占用 %1 → %2 MiB").arg(t.beforeRelease / MiB).arg(t.afterRelease / MiB);
#endif
            if (t.minRoom) details << tr("网格批次结束时的最小内存余量 %1 MiB").arg(t.minRoom / MiB);
        }
    } else if (doc->sldprt) {
        const auto& s = doc->sldprt->stats;
        details << tr("三角带 %1　顶点记录 %2　声明三角形 %3").arg(s.strips).arg(s.vertices).arg(s.triangles)
                << doc->warnings;
        if (!s.examples.isEmpty()) details << tr("三角形诊断样例（按文件顺序，最多 16 面）");
        for (const auto& issue : s.examples)
            details << tr("显示体 %1，面 %2　零面积 %3　方向差异 %4")
                           .arg(issue.body).arg(issue.face).arg(issue.degenerate).arg(issue.opposed);
    } else if (!step && !t.diskHit && !t.reused) {
        const auto& x = t.xt;
        details << tr("各阶段实际经过时间（毫秒）")
                << tr("文件读取 %1　文本解码 %2　索引及任务规划 %3").arg(ms(x.ioNs),ms(x.decodeNs),ms(x.indexNs))
                << tr("并行重建及合并 %1　装配 %2（其中范围 %3）").arg(ms(x.buildNs),ms(x.assemblyNs),ms(x.boundsNs))
                << tr("共 %1 批，最后一批派发后等待 %2").arg(x.tasks).arg(ms(x.tailNs))
                << tr("动态上限及采样次数　%1").arg(limits(x.limits))
                << tr("工作线程累计时间（毫秒），两种统计口径有重叠")
                << tr("首轮 %1　重试 %2").arg(ms(x.firstNs),ms(x.retryNs))
                << tr("边界与曲面 %1　校验与授权 %2　网格 %3").arg(ms(x.boundaryNs),ms(x.validationNs),ms(x.meshNs))
                << tr("重试 %1 面，其中 %2 面得到网格（含预览）").arg(x.retries).arg(x.recovered)
                << tr("精确 %1　近似 %2（含解析支撑 %3）　缺失 %4").arg(x.exact).arg(x.approximate).arg(x.supports).arg(x.omitted)
                << tr("定义累计耗时第 95 百分位 %1 ms，以下按累计耗时排序").arg(ms(x.p95Ns));
        for (const auto& d : x.slowest)
            details << tr("定义 %1　%2 ms　%3 面　%4 环　%5 次边引用　%6 过渡面　%7 重试")
                       .arg(d.ordinal).arg(ms(d.totalNs)).arg(d.faces).arg(d.loops).arg(d.fins).arg(d.blends).arg(d.retries);
    }
    const auto v = viewport_->stats();
    details << tr("本次窗口显示与交互（毫秒）")
            << tr("模型树初始化 %1　显示对象 %2 个").arg(ms(treeSetupNs_)).arg(v.objects)
            << tr("创建及样式 %1　提交 %2　空间索引 %3").arg(ms(v.presentationNs),ms(v.displayNs),ms(v.indexNs))
            << tr("首次绘制 %1　空间索引叶数 %2").arg(ms(v.firstDrawNs)).arg(v.indexed);
    if (v.deferred) {
        details << tr("按需激活 %1 次　累计 %2").arg(v.activations).arg(ms(v.activationNs));
        if (v.firstPickNs) details << tr("首次拾取候选 %1 个").arg(v.firstCandidates);
    }
    details << (v.firstPickNs ? tr("首次拾取检测 %1").arg(ms(v.firstPickNs)) : tr("尚未拾取"))
            << (doc->meshOnly() && !doc->hasSldprtIndex() ? tr("保存的网格不支持精测")
                : measure_->firstExactNs() ? tr("首次成功精测计算 %1").arg(ms(measure_->firstExactNs())) : tr("尚未完成精测"));
    report.setDetailedText(details.join('\n'));
    report.exec();
}

void MainWindow::showLoadState(const QString& message, bool cancelling) {
    const auto busy = loading();
    progress_->setVisible(busy);
    cancel_->setVisible(busy);
    cancel_->setEnabled(!cancelling);
    cancel_->setToolTip(tr("取消正在读取和等待中的文件，保留已打开的模型"));
    if (busy) {
        failures_->hide();
        statusBar()->showMessage(message);
    } else {
        statusBar()->clearMessage();
    }
    updateActions();
}

void MainWindow::showOpenErrors(const QStringList& errors) {
    openErrors_ = errors;
    failures_->setVisible(!errors.isEmpty());
    if (errors.isEmpty()) return;
    failures_->setText(tr("%1 份未打开").arg(errors.size()));
    failures_->setToolTip(tr("查看未打开的文件及原因"));
    statusBar()->showMessage(errors.last() + tr("  当前模型已保留。"),12000);
}

void MainWindow::updateActions() {
    const auto doc = viewport_->document();
    stepStats_->setEnabled(!preview_ && doc && doc->generation && (doc->sldprt || doc->sourceFormat == "STEP" || doc->sourceFormat == "X_T"));
    screenshot_->setEnabled(!loading());
    reload_->setEnabled(!sourcePath_.isEmpty() && !loading());
    changeXtUnit_->setEnabled(changeXtUnit_->isVisible() && reload_->isEnabled());
    xtUnitButton_->setEnabled(changeXtUnit_->isEnabled());
    const bool allowed = doc && doc->generation && doc->internalUnit == "mm" && !doc->sourceUnit.trimmed().isEmpty();
    glb_->setEnabled(allowed && !loading());
    glb_->setText(doc && !doc->complete ? tr("导出 GLB（部分模型，含隐藏零件）…")
                                        : tr("导出 GLB（含隐藏零件）…"));
    glb_->setToolTip(!allowed ? tr("请先打开有明确单位的模型。")
        : !doc->complete ? tr("只导出已读入的部分几何，包含隐藏零件。缺失内容无法恢复。")
        : tr("导出所有已读入几何及基础色，包含隐藏零件。忽略剖切、临时透明和标注。"));
}

QString MainWindow::saveTarget(bool glb, bool& overwrite) {
    const QString name = QFileInfo(viewport_->document()->fileName).completeBaseName();
    const bool partial = !viewport_->document()->complete;
    const auto title = partial ? tr("导出部分模型 · 仅含已导入几何，含隐藏零件") : tr("导出 GLB · 包含隐藏零件");
    QFileDialog dialog(this,glb ? title : tr("保存当前视口 · 含剖切和可见测量标注"),
                       {},glb ? tr("GLB 模型 (*.glb)") : tr("PNG 图像 (*.png)"));
    dialog.setOptions(QFileDialog::DontUseNativeDialog | QFileDialog::DontConfirmOverwrite);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(glb ? "glb" : "png");
    dialog.selectFile(name + (glb ? (partial ? tr("_部分模型.glb") : tr("_模型.glb")) : tr("_视图.png")));
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) return {};
    const auto path = dialog.selectedFiles().first();
    if (!isLocalPath(path)) {
        QMessageBox::warning(this, tr("无法保存"), tr("请选择本地文件。"));
        return {};
    }
    const QFileInfo target(path);
    if (target.exists() && windows_->isSource(target)) {
        QMessageBox::warning(this,tr("无法保存"),tr("请勿覆盖已打开或等待读取的源模型。"));
        return {};
    }
    overwrite = target.isFile();
    if (overwrite) {
        QMessageBox ask(QMessageBox::Question,tr("替换文件"),
            tr("已存在同名文件，确定替换“%1”吗？").arg(target.fileName()),
            QMessageBox::Yes | QMessageBox::Cancel,this);
        ask.setOption(QMessageBox::Option::DontUseNativeDialog);
        ask.setTextFormat(Qt::PlainText);
        ask.setDefaultButton(QMessageBox::Cancel);
        if (ask.exec() != QMessageBox::Yes) return {};
    }
    return path;
}

void MainWindow::exportModel() {
    const auto doc = viewport_->document();
    if (!doc || loading() || prompting_ || !glb_->isEnabled()) return;
    const QScopedValueRollback guard(prompting_, true);
    bool overwrite = false;
    if (!doc->complete) {
        QMessageBox ask(QMessageBox::Warning,tr("导出部分模型"),
            doc->sldprt
                ? tr("此 SLDPRT 有缺失网格。GLB 将保留部分模型标记，包含已读入的隐藏显示体及名称，无法补全缺失内容。继续导出吗？")
            : doc->sourceFormat == "X_T"
                ? tr("此 X_T 仅部分还原。GLB 将保存已读入的几何，包含近似预览和隐藏件。继续导出吗？")
                : tr("源模型存在异常。GLB 仅包含已成功读入的几何（含隐藏零件），无法补全缺失内容。继续导出吗？"),
            QMessageBox::Yes | QMessageBox::Cancel,this);
        ask.setObjectName("partialExport");
        ask.setOption(QMessageBox::Option::DontUseNativeDialog);
        ask.setDefaultButton(QMessageBox::Cancel);
        if (ask.exec() != QMessageBox::Yes) return;
    }
    const auto path = saveTarget(true,overwrite);
    if (path.isEmpty()) return;
    // Read only the published triangulations, with UI commands suspended.
    // The export has no access to the viewport, clipping or visibility state.
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto error = exportGlb(*doc,path,overwrite);
    QApplication::restoreOverrideCursor();
    if (!error.isEmpty()) QMessageBox::warning(this,tr("无法导出 GLB"),error);
    else statusBar()->showMessage((doc->complete ? tr("已导出 GLB（含隐藏零件）  %1")
                                               : tr("已导出部分模型（仅含已导入几何）  %1"))
                                     .arg(QFileInfo(path).fileName()),6000);
}

bool MainWindow::exportView() {
    const QScopedValueRollback guard(prompting_, true);
    const auto frame = viewport_->captureFrame();
    if (frame.isNull()) {
        statusBar()->showMessage(tr("未能获取视口图像，请在模型显示后重试。"),5000);
        return false;
    }
    bool overwrite = false;
    const auto path = saveTarget(false,overwrite);
    if (path.isEmpty()) return false;
    auto error = savePng(path,frame,overwrite);
    if (!error.isEmpty()) {
        QMessageBox::warning(this,tr("无法保存截图"),error);
        return false;
    }
    statusBar()->showMessage(tr("已保存 %1    %2 × %3 像素")
        .arg(QFileInfo(path).fileName()).arg(frame.width()).arg(frame.height()),6000);
    return true;
}

bool MainWindow::confirmEndSession(bool closing) {
    const QScopedValueRollback guard(prompting_, true);
    QMessageBox ask(QMessageBox::Warning,tr("保留评审截图"),
        tr("%1 项固定测量只保留在当前会话。%2后会清除这些结果。")
            .arg(measure_->pins().size()).arg(closing ? tr("关闭") : tr("换模型")),
        QMessageBox::Cancel,this);
    ask.setOption(QMessageBox::Option::DontUseNativeDialog);
    auto* save = ask.addButton(tr("先截图…"),QMessageBox::AcceptRole);
    auto* discard = ask.addButton(closing ? tr("直接关闭") : tr("直接替换"),QMessageBox::DestructiveRole);
    ask.setDefaultButton(QMessageBox::Cancel);
    ask.exec();
    return ask.clickedButton() == discard || (ask.clickedButton() == save && exportView());
}

#ifdef RCV_ENABLE_SLDPRT
void MainWindow::finishSldprt(ImportResult result, const QElapsedTimer& timer) {
    sldStop_.reset();
    auto doc = viewport_->document();
    if (result.document) {
        viewport_->adoptSldprtIndex(result.document);
        doc = viewport_->document();
    }
    const bool ready = doc->hasSldprtIndex();
    if (ready) {
        assembly_->adoptSldprtIndex(doc);
        measure_->setDocument(doc);
        warnings_->setText(tr("%1 条提示").arg(doc->warnings.size()));
        sldReadyNs_ = timer.nsecsElapsed();
    }
    const auto reason = result.code == ImportError::ResourceLimit ? tr("内存不足，已停止原始几何核验。")
        : tr("未能核验原始几何，无法精测。");
    const auto tip = ready ? tr("按 M 局部精测已核验的原始点、边和解析曲面。")
        : reason + (doc->complete ? tr("可查看近似包围盒。") : tr("仅供预览。"));
    auto text = preview_ ? preview_->info : info_->text();
    text.replace(tr("正在核验原始几何…"),ready ? tr("可局部精测 · M")
        : doc->complete ? tr("仅近似包围盒") : tr("仅预览"));
    const auto detail = tip + "\n" + doc->warnings.join('\n');
    if (preview_) {
        preview_->info = text;
        preview_->tooltip = detail;
        preview_->measureTip = tip;
        return;
    }
    info_->setText(text);
    info_->setToolTip(detail);
    auto* action = measureDock_->toggleViewAction();
    action->setEnabled(doc->canMeasure());
    action->setToolTip(tip);
    if (ready) statusBar()->showMessage(tip,4500);
}
#endif

bool MainWindow::installDocument(DocumentPtr doc, const QString& source) {
    if (!viewport_->setDocument(doc)) return false;
    // Saved triangle strips have artificial seams. Leave them available for
    // inspection without hiding the surface under strip edges on first open.
    if (doc->sldprt && !previousEdges_) {
        previousEdges_ = edges_->isChecked();
        edges_->setText(tr("显示网格边线"));
        edges_->setChecked(false);
    } else if (!doc->sldprt && previousEdges_) {
        edges_->setText(tr("显示边线"));
        edges_->setChecked(*previousEdges_);
        previousEdges_.reset();
    }
    previewNs_ = preview_ ? preview_->firstNs : 0;
    shadedPreviewNs_ = preview_ ? preview_->shadedNs : 0;
    sourcePath_ = source;
    clip_->setBounds(doc->bounds);
    clip_->toggleViewAction()->setEnabled(doc->complete);
    clip_->toggleViewAction()->setToolTip(doc->complete ? tr("开关剖切面") : tr("模型不完整，已停用剖切。"));
    if (measure_->active()) measureDock_->hide();
    measure_->setDocument(doc);
    auto* measureAction = measureDock_->toggleViewAction();
    measureAction->setEnabled(doc->canMeasure());
    measureAction->setToolTip(doc->sldprt && !doc->sldprt->source.canIndex()
        ? (doc->complete ? tr("此布局仅支持近似包围盒，暂不支持精测。") : tr("此布局仅支持网格浏览，部分模型无法测量。"))
        : doc->sldprt && !doc->complete ? tr("正在核验原始几何，通过后可局部精测。")
        : doc->recovery && !doc->canMeasure() ? tr("错误边界已隔离，当前仅供预览。请查看导入诊断。")
        : !doc->canMeasure() ? tr("无法确认几何或长度单位，请查看导入诊断。")
        : doc->recovery ? tr("仅可精确测量已核验的原始几何。恢复片体仅供预览。按 M 开关测量工具栏。")
        : !doc->complete ? tr("局部精确测量。世界包围盒可选完整零件，或切换「显示估算」。")
        : doc->meshOnly() ? tr("网格仅支持近似包围盒。") : tr("打开或关闭顶部测量工具栏  M"));
    QElapsedTimer treeTimer;
    treeTimer.start();
    assembly_->setDocument(doc);
    if (preview_) endPreview(true);
    treeSetupNs_ = treeTimer.nsecsElapsed();
    if (doc->generation && !assemblyDock_->isVisible()) {
        assemblyDock_->show();
        resizeDocks({assemblyDock_},{250},Qt::Horizontal);
    }
    viewport_->setPickType(TopAbs_SHAPE);
    setWindowTitle(doc->fileName + tr(" — EasyViewer"));
    showWindow_->setText(QString(doc->fileName).replace("&","&&"));
    auto leaves = std::count_if(doc->nodes.cbegin(), doc->nodes.cend(),
                                [](const auto& node){ return !node.shape.IsNull(); });
    const bool xt = doc->sourceFormat == "X_T";
    changeXtUnit_->setVisible(xt);
    xtUnitButton_->setVisible(xt);
    if (xt) xtUnitButton_->setText(tr("源单位 %1…").arg(doc->sourceUnit));
    auto info = doc->sldprt ? tr("SLDPRT    %1 个显示体 · 保存的网格").arg(leaves)
                   : xt ? tr("X_T    %1 件").arg(leaves)
                   : tr("%1    源 %2    %3 件").arg(doc->sourceFormat, doc->sourceUnit).arg(leaves);
    if (doc->sldprt) info += tr(" · 近似");
    else if (doc->meshOnly()) info += tr(" · 网格近似");
    else if (!doc->solids) info += tr(" · 无实体");
    if (doc->complete) {
        const auto& b = doc->bounds;
        info += tr("     %1 × %2 × %3 mm").arg(mm(b.span(0)),mm(b.span(1)),mm(b.span(2)));
    } else if (doc->sldprt) {
        info += tr("    部分模型 · %1 个空面").arg(doc->sldprt->stats.emptyFaces);
    } else if (doc->recovery && doc->canMeasure()) {
        info += tr("    部分模型 · 可局部测量 · %1 个实例有缺失").arg(doc->recovery->affectedInstances);
    } else if (doc->sourceFormat == "X_T" && doc->canMeasure()) {
        info += tr("    部分还原 · 可局部测量");
    } else info += doc->canMeasure() ? tr("    模型有异常 · 可局部测量") : tr("    部分模型 · 仅预览");
    if (doc->sldprt) info += doc->sldprt->source.canIndex()
        ? tr(" · 正在核验原始几何…") : tr(" · 网格预览 · 暂不支持精测");
    info_->setText(info);
    info_->setToolTip(doc->complete ? tr("世界轴对齐外形，按 X、Y、Z 排列，含隐藏件")
                                   : doc->warnings.join('\n'));
    warnings_->setText(tr("%1 条提示").arg(doc->warnings.size()));
    warnings_->setVisible(!doc->warnings.isEmpty());
    updateActions();
    updateSelection();
    return true;
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == viewport_) {
        if (event->type() == QEvent::DragEnter) {
            dragEnterEvent(static_cast<QDragEnterEvent*>(event));
            return true;
        }
        if (event->type() == QEvent::Drop) {
            dropEvent(static_cast<QDropEvent*>(event));
            return true;
        }
    }
    return QMainWindow::eventFilter(watched,event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (!droppedFiles(e->mimeData()).isEmpty() && e->possibleActions().testFlag(Qt::CopyAction)) {
        e->setDropAction(Qt::CopyAction);
        e->accept();
    }
}

void MainWindow::dropEvent(QDropEvent* e) {
    const auto paths = droppedFiles(e->mimeData());
    if (!paths.isEmpty() && e->possibleActions().testFlag(Qt::CopyAction)) {
        e->setDropAction(Qt::CopyAction);
        e->accept();
        // Leave Cocoa's drag session before showing a modal unit picker.
        QTimer::singleShot(0, this, [this, paths]{ openFiles(paths); });
    }
}

MainWindow::~MainWindow() {
    // QMainWindow hides its docks again after the derived object is gone.
    disconnect(measureDock_,nullptr,this,nullptr);
    disconnect(measure_,nullptr,this,nullptr);
    windows_->detach(this);
    viewport_->shutdown();
}
void MainWindow::closeEvent(QCloseEvent* e) {
    if (prompting_) return e->ignore();
    if (!measure_->pins().isEmpty()) {
        if (!confirmEndSession(true)) return e->ignore();
    }
    windows_->detach(this);
    viewport_->shutdown();
    QMainWindow::closeEvent(e);
}
}
