#include "view/Viewport.h"
#include "view/MeasurementVisibility.h"
#include "view/PickIndex.h"
#ifdef RCV_ENABLE_SLDPRT
#include "view/SldprtPick.h"
#include "cad/SldprtIndex.h"
#endif
#include "view/PinLayer.h"
#include "view/GizmoLayer.h"
#include "view/PreviewLayer.h"
#include <QToolTip>
#include <QKeyEvent>
#include <QAction>
#include <QScopeGuard>
#include "cad/Pinned.h"
#include "cad/StepImport.h"
#include "platform/NativeView.h"

#include "cad/Measure.h"
#include "view/Presentation.h"
#include <BRepBndLib.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <V3d_DirectionalLight.hxx>
#include <V3d_AmbientLight.hxx>
#include <AIS_InteractiveContext.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <Image_PixMap.hxx>
#include <Bnd_Box.hxx>
#include <Graphic3d_RenderingParams.hxx>
#include <Graphic3d_ClipPlane.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_PointAspect.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <V3d_View.hxx>
#include <V3d_Viewer.hxx>
#include <gp_Lin.hxx>
#include <QApplication>
#include <QBitArray>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPlatformSurfaceEvent>
#include <QWindow>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>

namespace rcv {
namespace {
#ifdef Q_OS_WIN
// Give WGL a dedicated device context for the lifetime of the Qt child.
constexpr Qt::WindowFlags viewFlags = Qt::MSWindowsOwnDC;
#else
constexpr Qt::WindowFlags viewFlags{};
#endif
using Object = Handle(AIS_Shape);
constexpr float faceHighlightTransparency = .22f;
Quantity_Color rgb(double r, double g, double b) { return {r, g, b, Quantity_TOC_sRGB}; }

// Counts actual OCCT lifetimes, including references outside Scene. All
// construction and release of these resources takes place on the GUI thread.
int contexts = 0, drivers = 0;
class ViewContext final : public AIS_InteractiveContext {
public:
    explicit ViewContext(const Handle(V3d_Viewer)& v) : AIS_InteractiveContext(v) { ++contexts; }
    ~ViewContext() override { --contexts; }
};
class ViewDriver final : public OpenGl_GraphicDriver {
public:
    ViewDriver() : OpenGl_GraphicDriver(Handle(Aspect_DisplayConnection)()) { ++drivers; }
    ~ViewDriver() override { --drivers; }
};
}
int Viewport::liveContexts() { return contexts; }
int Viewport::liveDrivers() { return drivers; }

struct Viewport::Scene {
    Handle(Aspect_Window) window;
    Handle(OpenGl_GraphicDriver) driver;
    Handle(V3d_Viewer) viewer;
    Handle(V3d_View) view;
    Handle(AIS_InteractiveContext) context;
    Handle(MeasurementVisibility) visibility;
    Handle(Graphic3d_ClipPlane) plane;
    PinLayer pinLayer;
    GizmoLayer gizmo;
    bool staticAxis = false, layerFailed = false;
    QVector<Pinned> pins;
    InputAnchors inputAnchors;
    QVector<GuideMarker> guides;
    QVector<Object> inputs;
    QVector<Object> objects; // Indexed by occurrence, never by name or shared definition.
    QHash<const SelectMgr_SelectableObject*, int> indices;
    QBitArray active;
    PickIndex pickIndex;
    Stats stats;
    SnapKind snap = SnapKind::Original;
    FaceUse faceUse = FaceUse::Bounded;
    BoundaryLines boundaries;
    bool large = false, reduced = false, linesVisible = true;
    double normalCulling = 0., largestPart = 0.;
    struct Preview {
        quint64 generation;
        Handle(Graphic3d_Camera) previousCamera;
        bool previousFit;
        PreviewLayer layer;
        Bnd_Box framed;
        bool pending = false, userFit = false;
    };
    std::optional<Preview> preview;

    Object highlight(const Entity& item, const Quantity_Color& color, bool depthTest) {
        Handle(AIS_Shape) mark = new AIS_Shape(item.shape);
        const auto& style = mark->Attributes();
        style->SetAutoTriangulation(false);
        mark->SetOwner(objects.at(item.node));
        mark->SetColor(color);
        const bool face = item.shape.ShapeType() == TopAbs_FACE;
        if (face) {
            // Reuse the trimmed face mesh, including holes. Top inherits the
            // model depth buffer so a face behind another part stays hidden.
            mark->SetZLayer(Graphic3d_ZLayerId_Top);
            style->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit, true);
            mark->SetTransparency(faceHighlightTransparency);
            mark->SetPolygonOffsets(Aspect_POM_Fill, 0.f, -1.f);
            style->SetFaceBoundaryDraw(true);
            style->SetFaceBoundaryAspect(new Prs3d_LineAspect(color, Aspect_TOL_SOLID, 3.));
        } else {
            mark->SetWidth(3.);
            mark->SetZLayer(depthTest ? Graphic3d_ZLayerId_Top : Graphic3d_ZLayerId_Topmost);
            style->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_O_PLUS,color,6.));
        }
        context->Display(mark, face ? AIS_Shaded : AIS_WireFrame, -1, false);
        // AIS_Shape falls back to wireframe when marked infinite during Compute.
        mark->SetInfiniteState(true);
        return mark;
    }

#ifdef RCV_ENABLE_SLDPRT
    Entity sldHover;
    Object sldMark;
    std::array<Entity,2> sldInputs;

    void syncSldMark(const Document& doc) {
        // Keep the A/B colours on selected geometry. PinLayer draws points.
        const bool show = sldHover.valid() && sldHover.shape.ShapeType() != TopAbs_VERTEX &&
            !sldHover.isMidpoint() && !sldprt::sameSource(sldHover,sldInputs[0]) &&
            !sldprt::sameSource(sldHover,sldInputs[1]);
        if (show && !sldMark) {
            Entity item = sldHover;
            item.shape = sldprt::highlightShape(doc,item);
            if (!item.shape.IsNull()) sldMark = highlight(item,rgb(.0,.78,.96),true);
        } else if (!show && sldMark) {
            context->Remove(sldMark,false);
            sldMark.Nullify();
        }
    }
#endif
    bool hasDetected() const {
#ifdef RCV_ENABLE_SLDPRT
        if (sldHover.valid()) return true;
#endif
        return context->HasDetected();
    }
    void clearDetected() {
#ifdef RCV_ENABLE_SLDPRT
        sldHover = {};
        if (sldMark) {
            context->Remove(sldMark,false);
            sldMark.Nullify();
        }
#endif
        context->ClearDetected(false);
    }

    // Preserve selection owners, isolation and measurements for cancellation.
    // View affinity affects drawing only, so all input paths also check preview.
    void displayCommitted(bool show) {
        if (!show) {
            clearDetected();
            if (context->NbSelected()) context->UnhilightSelected(false);
            pinLayer.clear(context);
            if (plane) view->RemoveClipPlane(plane);
        }
        for (const auto& obj : objects)
            if (obj && context->IsDisplayed(obj)) context->SetViewAffinity(obj,view,show);
        for (const auto& mark : inputs) context->SetViewAffinity(mark,view,show);
        if (show) {
            if (plane) view->AddClipPlane(plane);
            if (context->NbSelected()) context->HilightSelected(false);
        }
    }

    void init(const Handle(Aspect_Window)& surface) {
        window = surface;
        driver = new ViewDriver;
#ifdef Q_OS_MACOS
        // The Qt child already owns a native double-buffered Cocoa surface.
        driver->ChangeOptions().useSystemBuffer = true;
#elif defined(Q_OS_WIN)
        // The windowed WGL surface is composited by DWM. Blocking on another
        // swap interval here stalls the UI thread on some virtual displays.
        driver->ChangeOptions().swapInterval = 0;
#endif
        viewer = new V3d_Viewer(driver);
        // A single axial headlight gives identical brightness to three
        // orthogonal faces in isometric view. Offset the key light instead.
        Handle(V3d_DirectionalLight) key = new V3d_DirectionalLight(
            gp_Dir(.35,-.65,-1.), Quantity_NOC_WHITE, true);
        key->SetIntensity(.85f);
        Handle(V3d_DirectionalLight) front = new V3d_DirectionalLight(
            gp_Dir(0.,0.,-1.),Quantity_NOC_WHITE,true);
        front->SetIntensity(.38f);
        Handle(V3d_AmbientLight) fill = new V3d_AmbientLight();
        fill->SetIntensity(.75f);
        viewer->SetLightOn(key);
        viewer->SetLightOn(front);
        viewer->SetLightOn(fill);
        view = viewer->CreateView();
        view->View()->SetImmediateModeDrawToFront(false);
        view->SetImmediateUpdate(false);
        view->SetWindow(window);
        view->Camera()->SetProjectionType(Graphic3d_Camera::Projection_Orthographic);
        view->SetBackgroundColor(rgb(.935, .945, .96));
        view->ZBufferTriedronSetup(axisColors[0], axisColors[1], axisColors[2], .60);
        context = new ViewContext(viewer);
        context->SetAutoActivateSelection(false);
        context->DefaultDrawer()->SetAutoTriangulation(false);
        for (auto kind : {Prs3d_TypeOfHighlight_LocalDynamic, Prs3d_TypeOfHighlight_LocalSelected,
                          Prs3d_TypeOfHighlight_Dynamic, Prs3d_TypeOfHighlight_Selected}) {
            bool dynamic = kind == Prs3d_TypeOfHighlight_LocalDynamic || kind == Prs3d_TypeOfHighlight_Dynamic;
            auto style = context->HighlightStyle(kind);
            style->SetAutoTriangulation(false);
            auto color = dynamic ? rgb(.0,.78,.96) : rgb(1.,.49,.04);
            style->SetColor(color);
            if (kind == Prs3d_TypeOfHighlight_LocalDynamic || kind == Prs3d_TypeOfHighlight_LocalSelected)
                style->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit, true);
            // PinLayer draws the hover marker in logical pixels on all displays.
            const bool localHover = kind == Prs3d_TypeOfHighlight_LocalDynamic;
            style->SetPointAspect(new Prs3d_PointAspect(localHover ? Aspect_TOM_POINT : Aspect_TOM_O_PLUS,
                                                        color, localHover ? 1. : 5.));
        }
    }

    void setLocalHighlight(TopAbs_ShapeEnum type) {
        // Both normal selection and measurement use the same subshape owners.
        // Shade only faces and keep depth testing against the displayed model.
        const bool face = type == TopAbs_FACE;
        for (auto kind : {Prs3d_TypeOfHighlight_LocalDynamic, Prs3d_TypeOfHighlight_LocalSelected}) {
            const auto& style = context->HighlightStyle(kind);
            style->SetDisplayMode(face ? AIS_Shaded : AIS_WireFrame);
            style->SetTransparency(face ? faceHighlightTransparency : 0.f);
            if (kind == Prs3d_TypeOfHighlight_LocalDynamic)
                style->SetZLayer(face ? Graphic3d_ZLayerId_Top : Graphic3d_ZLayerId_Topmost);
        }
    }

    bool detectedInputShape() const {
        if (inputs.isEmpty()) return false;
        const auto owner = Handle(StdSelect_BRepOwner)::DownCast(context->DetectedOwner());
        if (!owner || !owner->HasShape()) return false;
        for (const auto& mark : inputs)
            if (mark->GetOwner() == owner->Selectable() && mark->Shape().IsSame(owner->Shape()))
                return true;
        return false;
    }

    void updatePartSize() {
        if (!large) return;
        // Use the actual displayed extent, including the current isolation
        // and hiding state. Do not recompute any B-Rep bounds on the UI thread.
        double squared = 0.;
        for (const auto& obj : objects) {
            if (!obj || !context->IsDisplayed(obj)) continue;
            for (const auto& prs : obj->Presentations())
                squared = std::max(squared, prs->MinMaxValues().SquareExtent());
        }
        largestPart = std::sqrt(squared);
    }

    void detail(bool moving, bool edges) {
        if (preview) return;
        if (moving || reduced) {
            auto settings = viewer->ZLayerSettings(Graphic3d_ZLayerId_Default);
            if (!reduced) normalCulling = settings.CullingSize();
            // OCCT scales the threshold by the resolution ratio. Keep large
            // silhouettes visible even when every part is smaller than 22 px.
            double threshold = normalCulling;
            if (moving) {
                const double pixel = std::abs(view->Convert(1)) * view->RenderingParams().Resolution / 96.;
                threshold = pixel > 0. ? std::min(22., .4 * largestPart / pixel) : 0.;
            }
            if (settings.CullingSize() != threshold) {
                settings.SetCullingSize(threshold);
                viewer->SetZLayerSettings(Graphic3d_ZLayerId_Default, settings);
            }
            reduced = moving;
        }
        const bool visible = edges && !moving;
        if (visible == linesVisible) return;
        // Keep the prepared segment arrays and all AIS selection structures.
        // A Redisplay here would reprocess the entire assembly twice per drag.
        for (const auto& line : boundaries)
            line->SetTypeOfLine(visible ? Aspect_TOL_SOLID : Aspect_TOL_EMPTY);
        for (const auto& obj : objects)
            if (obj) obj->SynchronizeAspects();
        linesVisible = visible;
    }

    void activate(int i, TopAbs_ShapeEnum type) {
        if (active.testBit(i)) return;
        // Display(..., -1) skips selector registration. Activate alone can
        // create an owner without making it discoverable by MoveTo.
        QElapsedTimer timer;
        if (stats.deferred) {
            timer.start();
            context->Load(objects.at(i), pickMode(type, snap));
        }
        context->Activate(objects.at(i), pickMode(type, snap));
        if (type == TopAbs_VERTEX && snap == SnapKind::Auto) {
            context->Activate(objects.at(i), extremaMode);
            context->Activate(objects.at(i), pickMode(TopAbs_EDGE));
        }
        active.setBit(i);
        if (stats.deferred) {
            ++stats.activations;
            stats.activationNs += timer.nsecsElapsed();
        }
    }

    void preparePick(const Document& doc, int x, int y, TopAbs_ShapeEnum type, bool measuring) {
        if (!stats.deferred && !measuring) return;
        if (measuring && !visibility) {
            visibility = new MeasurementVisibility(context->MainSelector(), view, objects.size());
            for (int i = 0; i < objects.size(); ++i)
                visibility->restrictTo(objects.at(i).get(), doc, doc.nodes.at(i));
        }
        // Use the same conservative broad phase for feature activation and
        // occlusion. Add each occurrence to the surface index only on demand.
        double px, py, pz, dx, dy, dz;
        view->ConvertWithProj(x, y, px, py, pz, dx, dy, dz);
        const gp_Lin ray(gp_Pnt(px, py, pz), gp_Dir(dx, dy, dz));
        const double margin = std::abs(view->Convert(2 * context->PixelTolerance() + 4));
        const auto needsIndex = [&](int i) {
            return !active.testBit(i) || (measuring && !visibility->indexed(i));
        };
        const auto needed = [&](int i) { return !stats.firstPickNs || needsIndex(i); };
        pickIndex.query(doc, ray, margin, needed, [&](int i, Bnd_Box box) {
            const auto& obj = objects.at(i);
            if (!context->IsDisplayed(obj) || (measuring && obj->IsTransparent())) return;
            if (!stats.firstPickNs) ++stats.firstCandidates;
            if (!needsIndex(i)) return;
            if (measuring) {
                // Invalid import bounds bypass ray culling. Use the already
                // displayed presentation for the separate depth selector.
                if (box.IsVoid()) obj->BoundingBox(box);
                if (box.IsVoid()) box.SetWhole();
                visibility->add(i, obj->Shape(), box);
            }
            activate(i, type);
        });
    }

    Pick pick(const Handle(SelectMgr_EntityOwner)& owner, quint64 generation) const {
        auto brep = Handle(StdSelect_BRepOwner)::DownCast(owner);
        if (brep.IsNull() || !brep->HasShape()) return {};
        int index = indices.value(brep->Selectable().get(), -1);
        // No AIS local transformation: the owner already describes the world shape.
        if (auto* point = dynamic_cast<SnapOwner*>(brep.get()))
            return {generation, index, brep->Shape(), point->anchor.kind, point->parameter};
        if (snap == SnapKind::Auto)
            return {generation,index,brep->Shape(),brep->Shape().ShapeType()==TopAbs_EDGE
                    ? SnapKind::CircleCenter : SnapKind::Original};
        if (isGuide(snap)) {
            if (!visibility || !visibility->guide() || !brep->Shape().IsSame(visibility->guide()->shape)) return {};
            auto guide = *visibility->guide();
            guide.generation = generation;
            guide.node = index;
            return guide;
        }
        return {generation, index, brep->Shape(), snap};
    }

    void updateOverlay(TopAbs_ShapeEnum type) {
        if (preview) return;
        SnapMarkers markers;
        if (!plane) markers.guides = guides;
        if (isGuide(snap) && context->HasDetected() && visibility && visibility->guide()) {
            if (const auto g = guideFrame(*visibility->guide()))
                markers.guides.append({*g,snap,0});
        }
        if (type == TopAbs_VERTEX) {
#ifdef RCV_ENABLE_SLDPRT
            if (sldHover.valid()) {
                if (auto point = snappedPoint(sldHover))
                    markers.hover = InputAnchor{*point,sldHover.snap};
            }
#endif
            const auto& detected = context->DetectedOwner();
            if (auto hover = Handle(SnapOwner)::DownCast(detected); hover && !hover->IsSelected())
                markers.hover = hover->anchor;
            else if (detected) {
                const auto input = pick(detected, 0);
                if (auto point = snappedPoint(input))
                    markers.hover = InputAnchor{*point,input.snap};
            }
            for (context->InitSelected(); context->MoreSelected(); context->NextSelected()) {
                auto selected = Handle(SnapOwner)::DownCast(context->SelectedOwner());
                if (selected) markers.selected.append(selected->anchor);
            }
        }
        pinLayer.update(context, pins, inputAnchors, markers, staticAxis);
    }

    ~Scene() {
        try {
            if (!context.IsNull()) {
                if (preview) preview->layer.clear(context);
                gizmo.clear(context);
                pinLayer.clear(context);
                context->RemoveAll(false);
            }
            inputs.clear();
            visibility.Nullify();
            objects.clear();
            context.Nullify();
            if (view) {
                view->TriedronErase();
                view->Remove();
                view.Nullify();
            }
            if (viewer) {
                viewer->Remove();
                viewer.Nullify();
            }
            if (driver) driver->ReleaseContext();
        } catch (const Standard_Failure&) {
            qWarning("OCCT view cleanup failed");
        }
    }
};

Viewport::Viewport(QWidget* parent) : QWidget(parent, viewFlags) {
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(true);
    setAccessibleDescription(tr("可拖动右上坐标轴旋转，点击端点切换方向。也可使用视图菜单中的标准视图。"));
    hint_.setSingleShot(true);
    connect(&hint_, &QTimer::timeout, this, [this] {
        if (!inside_ || drag_ != Drag::None || !ready()) return;
        QString text = tr("拖动旋转视图");
        if (int target=layout_.clickTarget(highlighted_); target>=0) {
            const auto dir = axes[target];
            for (auto action : window()->findChildren<QAction*>()) {
                if (action->objectName().startsWith("orientation") && action->data().isValid()
                    && action->data().toInt()==int(dir)) {
                    text = action->toolTip() + tr(" · 点击切换 · 拖动旋转");
                    break;
                }
            }
        }
        QToolTip::showText(QCursor::pos(), text, this);
    });
    setFocusPolicy(Qt::StrongFocus);
    redraw_.setSingleShot(true);
    redraw_.setTimerType(Qt::PreciseTimer);
    connect(&redraw_, &QTimer::timeout, this, &Viewport::render);
}

Viewport::~Viewport() { shutdown(); }
void Viewport::unbind() {
    finishGesture();
    layout_ = {};
    redraw_.stop();
    hoverTimer_.stop();
    settleTimer_.stop();
    navigating_ = pinching_ = false;
    drag_ = Drag::None;
    const auto interrupted = previewing() ? scene_->preview->generation : 0;
    scene_.reset();
    bound_ = 0;
    if (interrupted && !stopped_) emit previewFailed(interrupted);
}
void Viewport::shutdown() {
    stopped_ = true;
    unbind();
    document_.reset();
}
bool Viewport::ready() const { return scene_ && !scene_->context.IsNull(); }
bool Viewport::previewing() const { return ready() && scene_->preview.has_value(); }
Viewport::Stats Viewport::stats() const { return ready() ? scene_->stats : Stats{}; }
void Viewport::schedule(bool resized) {
    resized_ |= resized;
    if (stopped_) return;
    // Merge high-rate input at the latest camera position. Count the time
    // spent drawing towards the interval, rather than adding it afterwards.
    bool pace = navigating_;
#ifdef Q_OS_WIN
    // WGL swaps do not throttle the event loop. Coalesce high-rate mouse
    // drags on small models too, without reducing their edge detail.
    pace = pace || drag_ == Drag::Rotate || drag_ == Drag::Pan;
#endif
    const int delay = pace && lastFrame_.isValid()
        ? int(std::max<qint64>(0, 16 - lastFrame_.elapsed())) : 0;
    if (!redraw_.isActive() || delay < redraw_.remainingTime()) redraw_.start(delay);
}
void Viewport::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (windowHandle()) windowHandle()->installEventFilter(this);
    schedule(true);
}
void Viewport::paintEvent(QPaintEvent*) { schedule(); }
void Viewport::resizeEvent(QResizeEvent*) {
    finishGesture();
    layout_ = {};
    schedule(true);
}
bool Viewport::eventFilter(QObject* object, QEvent* event) {
    if (object == windowHandle()) {
        // Cocoa can expose the drawable after MustBeResized(). Treating an
        // exposure as a size change would keep resizing and fitting forever.
        // Resize, screen and DPR changes already invalidate the size explicitly.
        if (event->type() == QEvent::Expose) schedule();
        if (event->type() == QEvent::PlatformSurface &&
            static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType()
                == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) unbind();
    }
    return QWidget::eventFilter(object, event);
}

void Viewport::render() {
    if (stopped_ || !isVisible() || size().isEmpty() || !internalWinId()) return;
    try {
        if (bound_ != internalWinId()) unbind();
        // A screen change or restore can temporarily detach the drawable.
        // Keep the resize pending until the native surface has a pixel grid.
        if (window()->isMinimized() || backingSize(internalWinId()).isEmpty()) return;
        bool fresh = !scene_;
        if (fresh) {
            auto surface = wrapView(internalWinId());
            if (surface.IsNull()) return; // Wait for exposure of the native view.
            bound_ = internalWinId();
            scene_ = std::make_unique<Scene>();
            scene_->init(surface);
        }
        if (fresh || resized_) {
            scene_->view->MustBeResized();
            const auto map = pixelMap();
            if (!map.valid()) {
                if (fresh) unbind();
                return;
            }
            resized_ = false;
            if (!fresh && autoFit_) fitVisible();
            scene_->view->ChangeRenderingParams().Resolution =
                qRound(96. * map.pixelWidth / map.logicalWidth);
            scene_->context->SetPixelTolerance(pickTolerance(map));
        }
        if (fresh && document_ && !setDocument(document_)) {
            unbind();
            emit failed(tr("无法显示模型，请检查原始几何和可用内存。"));
            return;
        }
        lastFrame_.start();
        scene_->detail(navigating_, edges_);
        const auto next = updateGizmo(false);
        scene_->updateOverlay(pickType_);
        QElapsedTimer draw;
        if (!previewing() && scene_->stats.objects && !scene_->stats.firstDrawNs) draw.start();
        scene_->view->Redraw();
        if (draw.isValid()) scene_->stats.firstDrawNs = draw.nsecsElapsed();
        layout_ = next;
        if (inside_ && drag_==Drag::None)
            setAxisHover(layout_.contains(hoverPosition_),layout_.hit(hoverPosition_));
        if (previewing() && std::exchange(scene_->preview->pending,false))
            emit previewFrameDrawn(scene_->preview->generation);
        emit frameDrawn();
        if (fresh) emit initialized();
    } catch (const Standard_Failure& failure) {
        if (previewing()) return failPreview();
        qWarning("OCCT initialization or redraw failed: %s", failure.GetMessageString());
        unbind();
        emit failed(tr("无法绘制三维视图，请检查图形环境。"));
    } catch (const std::exception&) {
        if (previewing()) return failPreview();
        unbind();
        emit failed(tr("视图资源不足。"));
    }
}

void Viewport::resetPreviewInput() {
    finishGesture();
    endNavigation();
    hoverTimer_.stop();
    drag_ = Drag::None;
    pinching_ = false;
    layout_ = {};
    unsetCursor();
}

bool Viewport::showPreview(const StepPreview& next) {
    if (!ready() || stopped_ || !next.generation || !next.tree || !pixelMap().valid()) return false;
    if (previewing() && next.generation != scene_->preview->generation) clearPreview();
    if (!ready()) return false;
    try {
        const auto& view = scene_->view;
        if (!previewing()) {
            resetPreviewInput();
            scene_->detail(false,edges_);
            scene_->preview.emplace(next.generation,new Graphic3d_Camera(view->Camera()),autoFit_);
            scene_->displayCommitted(false);
            applyCamera(frame(Orientation::Iso));
            autoFit_ = true;
        }
        auto& preview = *scene_->preview;
        if (!preview.layer.update(scene_->context,next)) {
            clearPreview();
            return false;
        }
        if (preview.layer.visible()) {
            if (autoFit_ && !preview.userFit) {
                const auto bounds = preview.layer.bounds();
                if (preview.framed.IsVoid() || preview.framed.IsOut(bounds.CornerMin()) ||
                    preview.framed.IsOut(bounds.CornerMax())) {
                    view->FitAll(bounds,.08,false);
                    preview.framed = bounds;
                }
            }
            view->ZFitAll();
        }
        preview.pending = true;
        schedule();
        return true;
    } catch (...) {
        // A preview is optional. Import may still commit the verified model.
        clearPreview();
        return false;
    }
}

void Viewport::setPreviewHidden(const QSet<int>& rows) {
    if (!previewing()) return;
    try {
        scene_->preview->layer.setHidden(scene_->context,rows);
        if (scene_->preview->layer.visible()) scene_->view->ZFitAll();
        schedule();
    } catch (...) {
        failPreview();
    }
}

void Viewport::failPreview() {
    const auto generation = scene_->preview->generation;
    clearPreview();
    emit previewFailed(generation);
}

void Viewport::clearPreview() {
    if (!previewing()) return;
    resetPreviewInput();
    auto preview = std::move(*scene_->preview);
    scene_->preview.reset();
    autoFit_ = preview.previousFit;
    try {
        preview.layer.clear(scene_->context);
        scene_->displayCommitted(true);
        const auto& camera = scene_->view->Camera();
        preview.previousCamera->SetAspect(camera->Aspect());
        camera->Copy(preview.previousCamera);
        schedule();
    } catch (...) {
        // Rebind from the committed document if the drawable was lost.
        unbind();
        schedule(true);
    }
}

bool Viewport::setDocument(DocumentPtr doc) {
    Handle(Graphic3d_Camera) adopted;
    const bool fitOnCommit = autoFit_;
    const bool userFit = previewing() && scene_->preview->userFit;
    if (previewing()) {
        if (doc && doc->generation == scene_->preview->generation)
            adopted = new Graphic3d_Camera(scene_->view->Camera());
        // No redraw occurs between restoration and the atomic scene switch.
        // A failed guarded submission then simply leaves the old scene intact.
        clearPreview();
    }
    if (!doc || stopped_) return false;
    finishGesture();
    layout_ = {};
    if (!ready()) { document_ = std::move(doc); return true; }
    // One native drawable must keep a single GL context for its lifetime.
    // Staging another context on the same NSView can invalidate the active
    // swap surface when the previous driver is destroyed.
    QElapsedTimer submit;
    submit.start();
    const auto& ctx = scene_->context;
    QVector<Object> next(doc->nodes.size());
    QHash<const SelectMgr_SelectableObject*, int> indices;
    const bool large = doc->displayFaceCount >= 10000 || doc->displayTriangleCount >= 500000;
    Stats stats;
    stats.objects = static_cast<int>(std::count_if(doc->nodes.cbegin(), doc->nodes.cend(),
        [](const Occurrence& item) { return !item.shape.IsNull(); }));
    // Many small parts can be cheap to draw but costly to register for
    // selection. Leave the navigation detail policy tied to geometry cost.
    stats.deferred = large || stats.objects >= PickIndex::leafThreshold;
    PickIndex pickIndex;
    BoundaryLines boundaries;
    QBitArray active(doc->nodes.size(), !stats.deferred);
    constexpr auto type = TopAbs_SHAPE;
    try {
        QElapsedTimer phase;
        if (stats.objects >= PickIndex::leafThreshold) {
            phase.start();
            pickIndex = PickIndex(*doc);
            stats.indexNs = phase.nsecsElapsed();
            stats.indexed = pickIndex.indexed();
        }
        indices.reserve(stats.objects);
        for (int i = 0; i < doc->nodes.size(); ++i) {
            const auto& item = doc->nodes[i];
            if (item.shape.IsNull()) continue;
            auto& obj = next[i];
            phase.start();
            obj = makePresentation(item, boundaries, doc->meshOnly());
            const auto presentationNs = phase.nsecsElapsed();
            ctx->Display(obj, AIS_Shaded, stats.deferred ? -1 : pickMode(type), false);
            stats.displayNs += phase.nsecsElapsed() - presentationNs;
            stats.presentationNs += presentationNs;
            indices.insert(obj.get(), i);
        }
        if (indices.isEmpty()) throw std::runtime_error("no displayable entries");
        if (doc->guardedDisplay && document_!=doc) {
            const auto map=pixelMap();
            if (!map.valid()) throw std::runtime_error("invalid surface");
            const auto& view=scene_->view;
            Handle(Graphic3d_Camera) saved=new Graphic3d_Camera(view->Camera());
            const auto restore=qScopeGuard([&] {
                view->Camera()->Copy(saved);
                if (scene_->plane) view->AddClipPlane(scene_->plane);
                for (const auto& obj:scene_->objects)
                    if (obj && ctx->IsDisplayed(obj)) ctx->SetViewAffinity(obj,view,true);
            });
            if (scene_->plane) view->RemoveClipPlane(scene_->plane);
            // Keep selection, hidden objects, pins and the previous document
            // alive until the candidate has rendered offscreen successfully.
            for (const auto& obj:scene_->objects)
                if (obj && ctx->IsDisplayed(obj)) ctx->SetViewAffinity(obj,view,false);
            applyCamera(frame(Orientation::Iso));
            view->FitAll(.08,false);
            view->ZFitAll();
            Image_PixMap trial;
            if (!view->ToPixMap(trial,map.pixelWidth,map.pixelHeight))
                throw std::runtime_error("preview render failed");
        }
    } catch (...) {
        for (const auto& obj : next) if (obj) ctx->Remove(obj, false);
        schedule();
        return false;
    }
    endNavigation();
    hoverTimer_.stop();
    scene_->pinLayer.clear(ctx);
    scene_->pins.clear();
    setClip();
    showInputs({},{});
    scene_->clearDetected();
    ctx->ClearSelected(false);
    for (const auto& obj : scene_->objects) if (obj) ctx->Remove(obj, false);
    scene_->visibility.Nullify();
    scene_->objects.swap(next);
    scene_->indices.swap(indices);
    scene_->active.swap(active);
    scene_->pickIndex = std::move(pickIndex);
    scene_->stats = stats;
    scene_->boundaries.swap(boundaries);
    scene_->large = large;
    scene_->updatePartSize();
    scene_->linesVisible = true;
    scene_->detail(false, edges_);
    // A whole-object hover should reuse the shaded presentation rather than
    // synchronously build another wireframe for all edges of a large part.
    for (auto kind : {Prs3d_TypeOfHighlight_Dynamic, Prs3d_TypeOfHighlight_Selected})
        ctx->HighlightStyle(kind)->SetDisplayMode(large ? AIS_Shaded : AIS_WireFrame);
    document_ = std::move(doc);
    pickType_ = type;
    scene_->snap = SnapKind::Original;
    scene_->faceUse = FaceUse::Bounded;
    scene_->setLocalHighlight(type);
    drag_ = Drag::None;
    emit sceneSubmitted(submit.nsecsElapsed());
    if (adopted) {
        scene_->view->Camera()->Copy(adopted);
        autoFit_ = fitOnCommit;
        if (autoFit_ && !userFit) scene_->view->FitAll(.08,false);
        scene_->view->ZFitAll();
        schedule();
    } else setOrientation(Orientation::Iso);
    emit selectionChanged();
    return true;
}

#ifdef RCV_ENABLE_SLDPRT
void Viewport::adoptSldprtIndex(DocumentPtr doc) {
    // Publishing the worker's immutable index must not reset the camera,
    // interrupt a drag, register selectors or replace displayed objects.
    if (stopped_ || !doc || !doc->hasSldprtIndex() || !document_ || !document_->sldprt ||
        doc->generation != document_->generation || doc->nodes.size() != document_->nodes.size() ||
        doc->sldprt->source.digest != document_->sldprt->source.digest ||
        doc->sldprt->index->nodes.size() != doc->nodes.size()) return;
    for (int i=0; i<doc->nodes.size(); ++i)
        if (!doc->nodes[i].shape.IsEqual(document_->nodes[i].shape)) return;
    document_ = std::move(doc);
}
#endif

bool Viewport::visibleModel() const {
    if (previewing()) return scene_->preview->layer.visible();
    return ready() && std::any_of(scene_->objects.cbegin(), scene_->objects.cend(),
        [this](const auto& obj){return obj && scene_->context->IsDisplayed(obj);});
}

void Viewport::setOrientation(Orientation orientation) {
    if (!ready()) return;
    finishGesture();
    if (!visibleModel()) return fit();
    applyCamera(frame(orientation));
    fit();
}

void Viewport::applyCamera(const CameraFrame& pose) {
    orientCamera(*scene_->view->Camera(), pose);
}
void Viewport::fit() {
    // A standard view or an explicit Fit is a user choice even when
    // auto-fitting on future window resizes remains enabled.
    if (previewing() && visibleModel()) scene_->preview->userFit = true;
    fitVisible();
}
void Viewport::fitVisible() {
    if (!ready()) return;
    finishGesture();
    endNavigation();
    // A preset view can turn a visible snap into a hidden one without a mouse move.
    if (measuring_) clearHover();
    if (!visibleModel()) {
        emit failed(tr("全部零件已隐藏，请先显示零件。"));
        return;
    }
    autoFit_ = true;
    if (previewing()) scene_->view->FitAll(scene_->preview->layer.bounds(),.08,false);
    else scene_->view->FitAll(.08, false);
    scene_->view->ZFitAll();
    schedule();
}
void Viewport::setEdges(bool enabled) {
    if (enabled == edges_) return;
    edges_ = enabled;
    if (!ready()) return;
    scene_->detail(navigating_, edges_);
    schedule();
}
void Viewport::captureMeasurements(bool active) {
    if (previewing() || measuring_ == active) return;
    measuring_ = active;
    clearHover();
    // Entering a tool with the same pick type bypasses setPickType(). Keep
    // ordinary selection colors out of its A/B inputs, even on the same face.
    if (active && ready() && scene_->context->NbSelected()) clearSelection();
}

void Viewport::setPickType(TopAbs_ShapeEnum type, SnapKind snap, FaceUse use) {
    if (!isGuide(snap) && (type != TopAbs_VERTEX ||
        (snap == SnapKind::Midpoint && (!document_ || !document_->hasSldprtIndex())))) snap = SnapKind::Original;
    if (!ready() || previewing()) return;
    if (pickType_ == type && scene_->snap == snap) {
        if (scene_->faceUse != use) clearHover();
        scene_->faceUse = use;
        return;
    }
    pickType_ = type;
    scene_->snap = snap;
    scene_->faceUse = use;
    clearSelection();
    scene_->setLocalHighlight(type);
    // Indexed measurements use independent rays. Keep the whole-body
    // selection mode intact for ordinary browsing.
    if (document_ && document_->hasSldprtIndex()) return;
    auto& ctx = scene_->context;
    for (int i = 0; i < scene_->objects.size(); ++i) {
        const auto& obj = scene_->objects.at(i);
        if (!obj || !scene_->active.testBit(i)) continue;
        ctx->Deactivate(obj);
        scene_->active.clearBit(i);
        if (!scene_->stats.deferred) scene_->activate(i, type);
    }
}
void Viewport::clearSelection() {
    if (!ready() || previewing()) return;
    hoverTimer_.stop();
    scene_->clearDetected();
    scene_->context->ClearSelected(false);
    schedule();
    emit selectionChanged();
}

void Viewport::setPins(const QVector<Pinned>& pins) {
    if (!ready() || previewing()) return;
    scene_->pins = pins;
    schedule();
}

bool Viewport::clipped() const { return ready() && !previewing() && !scene_->plane.IsNull(); }
void Viewport::setClip(int axis, double position, bool flip) {
    if (!ready() || previewing() || (axis >= 0 && document_ && !document_->complete)) return;
    hoverTimer_.stop();
    auto& plane = scene_->plane;
    if (axis < 0) {
        if (plane.IsNull()) return;
        scene_->view->RemoveClipPlane(plane);
        plane.Nullify();
    } else {
        if (axis > 2 || !std::isfinite(position)) return;
        const double sign = flip ? -1. : 1.;
        Graphic3d_Vec4d equation(0.,0.,0.,-sign * position);
        equation[axis] = sign;
        if (plane.IsNull()) {
            plane = new Graphic3d_ClipPlane(equation);
            plane->SetCapping(false);
            scene_->view->AddClipPlane(plane);
            scene_->clearDetected();
            emit hoverChanged();
        } else plane->SetEquation(equation);
    }
    schedule();
}

void Viewport::showInputs(const Entity& first, const Entity& second, const QVector<Entity>& guides,
                          int precision) {
    if (!ready() || previewing()) return;
    const auto& ctx = scene_->context;
    const bool wasInput = scene_->detectedInputShape();
    for (const auto& obj : scene_->inputs) ctx->Remove(obj, false);
    scene_->inputs.clear();
    scene_->inputAnchors = {};
    scene_->guides.clear();
#ifdef RCV_ENABLE_SLDPRT
    scene_->sldInputs = {};
#endif
    const auto eligible = [&](const Entity& e) {
        if (!document_ || e.generation != document_->generation || e.shape.IsNull()
            || !isDisplayed(e.node)) return false;
#ifdef RCV_ENABLE_SLDPRT
        if (document_->hasSldprtIndex()) return sldprt::owns(*document_,e);
#endif
        if (!document_->recovery) return true;
        const auto& node = document_->nodes.at(e.node);
        return document_->stepAccess(node) != StepAccess::Preview &&
               (!node.measurementGeometry || node.measurementGeometry->Contains(e.shape));
    };
    for (const auto& guide : guides) {
        if (!eligible(guide)) continue;
        const int slot = first.guideId==guide.guideId ? 0 : second.guideId==guide.guideId ? 1 : -1;
        if (const auto g = guideFrame(guide))
            scene_->guides.append({*g,guide.snap,guide.guideId,slot});
    }
    auto show = [&](Entity item, int index) {
        if (!eligible(item)) return;
        if (isGuide(item.snap)) return;
        if (item.snap != SnapKind::Original) {
            const auto point = snappedPoint(item);
            if (!point) return;
            auto& anchor = scene_->inputAnchors[index];
            anchor = InputAnchor{*point, item.snap};
            if (item.snap == SnapKind::CircleCenter) {
                if (const auto radius = circleRadius(item.shape))
                    anchor->detail = QString("  Dia %1  R %2 mm")
                        .arg(2. * *radius,0,'f',precision).arg(*radius,0,'f',precision);
            }
        }
        const auto& color = inputColors[index];
#ifdef RCV_ENABLE_SLDPRT
        if (document_->hasSldprtIndex()) {
            const auto display = sldprt::highlightShape(*document_,item);
            if (display.IsNull()) return;
            scene_->sldInputs[index] = item;
            item.shape = display;
        }
#endif
        scene_->inputs.append(scene_->highlight(item,color,document_->hasSldprtIndex()));

        // A vertex can terminate several straight edges. Show each incident
        // segment with a thinner, depth-tested stroke. Never infer one from
        // coincident coordinates of another body or from a meshing seam.
        if (item.shape.ShapeType()==TopAbs_VERTEX) {
            BRep_Builder builder;
            TopoDS_Compound edges;
            builder.MakeCompound(edges);
            TopTools_MapOfShape seen;
            const auto& node = document_->nodes.at(item.node);
            for (TopExp_Explorer it(node.shape,TopAbs_EDGE); it.More(); it.Next()) {
                const auto& edge = TopoDS::Edge(it.Current());
                if (!seen.Add(edge)) continue;
                if (!TopExp::FirstVertex(edge).IsSame(item.shape) &&
                    !TopExp::LastVertex(edge).IsSame(item.shape)) continue;
                if (node.measurementGeometry && !node.measurementGeometry->Contains(edge)) continue;
                if (segmentMidpoint(edge)) builder.Add(edges,edge);
            }
            if (edges.NbChildren()) {
                Handle(AIS_Shape) adjacent = new AIS_Shape(edges);
                adjacent->Attributes()->SetAutoTriangulation(false);
                adjacent->SetColor(color);
                adjacent->SetWidth(2.);
                adjacent->SetZLayer(Graphic3d_ZLayerId_Top);
                ctx->Display(adjacent,AIS_WireFrame,-1,false);
                adjacent->SetInfiniteState(true);
                scene_->inputs.append(adjacent);
            }
        }
        if (scene_->inputAnchors[index]) return;
        Bnd_Box box;
        BRepBndLib::Add(item.shape,box);
        if (box.IsVoid() || box.IsOpen()) return;
        // A part's selection tag may not be at the distance solver's witness point.
        scene_->inputAnchors[index] = InputAnchor{gp_Pnt((box.CornerMin().XYZ() + box.CornerMax().XYZ()) * .5)};
    };
    show(first, 0);
    show(second, 1);
#ifdef RCV_ENABLE_SLDPRT
    if (document_ && document_->hasSldprtIndex()) scene_->syncSldMark(*document_);
#endif
    if (scene_->detectedInputShape()) {
        // Keep the owner for picking but preserve the A/B colors.
        ctx->MainPrsMgr()->ClearImmediateDraw();
    } else if (wasInput) {
        // Force MoveTo to redisplay the candidate even on the very same face.
        scene_->clearDetected();
        emit hoverChanged();
    }
    schedule();
}

QSet<int> Viewport::selectedNodes() const {
    QSet<int> nodes;
    if (ready() && !previewing()) {
        const auto& ctx = scene_->context;
        for (ctx->InitSelected(); ctx->MoreSelected(); ctx->NextSelected()) {
            auto i = scene_->indices.value(ctx->SelectedInteractive().get(),-1);
            if (i >= 0) nodes.insert(i);
        }
    }
    return nodes;
}

void Viewport::selectNodes(const QSet<int>& nodes) {
    if (!ready() || previewing()) return;
    hoverTimer_.stop();
    auto& ctx = scene_->context;
    scene_->clearDetected();
    ctx->ClearSelected(false);
    const auto type = document_ && document_->hasSldprtIndex() ? TopAbs_SHAPE : pickType_;
    for (int i : nodes) {
        auto obj = scene_->objects.value(i);
        if (obj && ctx->IsDisplayed(obj)) {
            scene_->activate(i, type);
            ctx->AddOrRemoveSelected(obj, false);
        }
    }
    schedule();
    emit selectionChanged();
}

bool Viewport::isDisplayed(int node) const {
    return ready() && !previewing() && scene_->objects.value(node) && scene_->context->IsDisplayed(scene_->objects[node]);
}

double Viewport::transparency(int node) const {
    return ready() && !previewing() && scene_->objects.value(node) ? scene_->objects[node]->Transparency() : 0.;
}

void Viewport::applyDisplay(const QSet<int>& hidden, const QSet<int>& transparent) {
    if (!ready() || previewing()) return;
    hoverTimer_.stop();
    auto& ctx = scene_->context;
    scene_->clearDetected();
    const auto type = document_ && document_->hasSldprtIndex() ? TopAbs_SHAPE : pickType_;
    for (int i = 0; i < scene_->objects.size(); ++i) {
        const auto& obj = scene_->objects.at(i);
        if (!obj) continue;
        if (hidden.contains(i) && ctx->IsDisplayed(obj)) {
            if (scene_->active.testBit(i)) ctx->Deactivate(obj);
            scene_->active.clearBit(i);
            ctx->Erase(obj, false);
        } else if (!hidden.contains(i) && !ctx->IsDisplayed(obj)) {
            ctx->Display(obj, AIS_Shaded, scene_->stats.deferred ? -1 : pickMode(type, scene_->snap), false);
            if (!scene_->stats.deferred) scene_->activate(i,type);
        }
        if (transparent.contains(i) && !obj->IsTransparent()) ctx->SetTransparency(obj, .65, false);
        else if (!transparent.contains(i) && obj->IsTransparent()) ctx->UnsetTransparency(obj, false);
        if (scene_->visibility && (hidden.contains(i) || transparent.contains(i)))
            scene_->visibility->remove(i);
    }
    scene_->updatePartSize();
    schedule();
}

void Viewport::focusNodes(const QSet<int>& nodes) {
    if (!ready() || previewing() || !document_) return;
    finishGesture();
    endNavigation();
    Bnd_Box box;
    for (int i : nodes) {
        if (!isDisplayed(i)) continue;
        auto bounds = PickIndex::bounds(document_->nodes.at(i).bounds);
        if (bounds.IsVoid()) scene_->objects.at(i)->BoundingBox(bounds);
        if (!bounds.IsVoid() && !bounds.IsOpen()) box.Add(bounds);
    }
    if (box.IsVoid()) return;
    if (measuring_) clearHover();
    autoFit_ = false;
    scene_->view->FitAll(box,.12,false);
    scene_->view->ZFitAll();
    schedule();
}

PixelMap Viewport::pixelMap() const {
    PixelMap map{width(), height()};
    if (ready()) scene_->window->Size(map.pixelWidth, map.pixelHeight);
    return map;
}
QString Viewport::diagnostic() const {
    auto m = pixelMap();
    auto b = backingSize(bound_);
    return QStringLiteral("Qt %1×%2  DPR %3  OCCT %4×%5  backing %6×%7")
        .arg(width()).arg(height()).arg(devicePixelRatioF()).arg(m.pixelWidth).arg(m.pixelHeight)
        .arg(b.width()).arg(b.height());
}
CameraFrame Viewport::camera() const {
    if (!ready()) return {};
    const auto& c = scene_->view->Camera();
    const auto d = c->Direction(), u = c->Up();
    return {{-d.X(),-d.Y(),-d.Z()}, {u.X(),u.Y(),u.Z()}};
}
QPointF Viewport::project(const gp_Pnt& p) const {
    if (!ready()) return {};
    int x, y;
    scene_->view->Convert(p.X(), p.Y(), p.Z(), x, y);
    auto [lx, ly] = pixelMap().toLogical(x, y);
    return {lx, ly};
}
QImage Viewport::currentFrame() const {
    auto m = pixelMap();
    if (!m.valid()) return {};
    // Offscreen output always honors the user's full-detail display settings.
    scene_->detail(false, edges_);
    const auto restore = qScopeGuard([this] {
        try {
            updateGizmo(false);
            scene_->detail(navigating_,edges_);
        } catch (...) { /* Retry on the next screen redraw. */ }
    });
    updateGizmo(true);
    scene_->updateOverlay(pickType_);
    Image_PixMap pixels;
    if (!scene_->view->ToPixMap(pixels, m.pixelWidth, m.pixelHeight)) return {};
    QImage image(m.pixelWidth, m.pixelHeight, QImage::Format_RGB888);
    if (image.isNull()) return {};
    if (pixels.Format() == Image_Format_RGB || pixels.Format() == Image_Format_BGR) {
        for (int y = 0; y < m.pixelHeight; ++y)
            std::memcpy(image.scanLine(y), pixels.Row(y), 3 * m.pixelWidth);
        return pixels.Format() == Image_Format_RGB ? image : image.rgbSwapped();
    }
    for (int y = 0; y < m.pixelHeight; ++y)
        for (int x = 0; x < m.pixelWidth; ++x) {
            auto c = pixels.PixelColor(x, y).GetRGB();
            image.setPixelColor(x, y, QColor::fromRgbF(c.Red(), c.Green(), c.Blue()));
        }
    return image;
}
QImage Viewport::captureFrame() {
    if (!ready() || previewing() || !isVisible() || size().isEmpty() || gestureActive()) return {};
    try {
        hoverTimer_.stop();
        scene_->clearDetected();
        emit hoverChanged();
        if (resized_) render();
        if (!ready()) return {};
        schedule();
        return currentFrame();
    } catch (const Standard_Failure&) {
        return {};
    } catch (const std::bad_alloc&) {
        return {};
    }
}
Pick Viewport::hovered() const {
    if (!ready() || previewing() || !document_) return {};
#ifdef RCV_ENABLE_SLDPRT
    if (measuring_ && document_->hasSldprtIndex()) return scene_->sldHover;
#endif
    return scene_->pick(scene_->context->DetectedOwner(), document_->generation);
}
Pick Viewport::selected() const {
    if (!ready() || previewing() || !document_) return {};
    const auto& ctx = scene_->context;
    ctx->InitSelected();
    return ctx->MoreSelected() ? scene_->pick(ctx->SelectedOwner(), document_->generation) : Pick{};
}

void Viewport::detect(QPointF p) {
    if (previewing() || clipped() || !document_) return;
    auto [x,y] = pixelMap().toPixel(p.x(), p.y());
    if (x < 0) return;
    QElapsedTimer timer;
    if (!scene_->stats.firstPickNs) timer.start();
    const auto& ctx = scene_->context;
#ifdef RCV_ENABLE_SLDPRT
    if (measuring_ && document_->hasSldprtIndex()) {
        double px,py,pz;
        const auto& view = scene_->view;
        view->Convert(x,y,px,py,pz);
        const gp_Lin ray(gp_Pnt(px,py,pz),view->Camera()->Direction());
        auto next = sldprt::pickFeature(*document_,scene_->pickIndex,ray,
            std::abs(view->Convert(ctx->PixelTolerance())),pickType_,scene_->snap,scene_->faceUse,
            [&](int i) {
                const auto& obj = scene_->objects.at(i);
                return obj && ctx->IsDisplayed(obj) && !obj->IsTransparent();
            },timer.isValid() ? &scene_->stats.firstCandidates : nullptr);
        if (!sldprt::sameHover(next,scene_->sldHover)) {
            scene_->clearDetected();
            scene_->sldHover = std::move(next);
            scene_->syncSldMark(*document_);
            schedule();
            emit hoverChanged();
        }
        if (timer.isValid()) scene_->stats.firstPickNs = timer.nsecsElapsed();
        return;
    }
#endif
    auto previous = ctx->DetectedOwner();
    scene_->preparePick(*document_, x, y, pickType_, measuring_);
    if (measuring_) scene_->visibility->moveTo(ctx, x, y, scene_->snap, scene_->faceUse);
    else ctx->MoveTo(x, y, scene_->view, false);
    if (timer.isValid()) scene_->stats.firstPickNs = timer.nsecsElapsed();
    if (previous != ctx->DetectedOwner() || (isGuide(scene_->snap) && ctx->HasDetected())) {
        if (scene_->detectedInputShape()) ctx->MainPrsMgr()->ClearImmediateDraw();
        schedule();
        emit hoverChanged();
    }
}
GizmoLayout Viewport::updateGizmo(bool capture) const {
    const auto map = pixelMap();
    if (gizmo_ && !scene_->layerFailed && map.valid()) {
        auto next = gizmoLayout(camera(),size());
        if (next.valid) {
            try {
                scene_->gizmo.update(scene_->context,next,map,devicePixelRatioF(),
                    inside_ && drag_==Drag::None ? next.hit(hoverPosition_) : highlighted_,inside_,capture);
                if (scene_->staticAxis) scene_->view->TriedronErase();
                scene_->staticAxis = false;
                return next;
            } catch (const Standard_Failure&) {
                scene_->layerFailed = true;
            }
        }
    }
    scene_->gizmo.clear(scene_->context);
    if (!scene_->staticAxis) {
        PinLayer::waitForFonts();
        scene_->view->TriedronDisplay(Aspect_TOTP_RIGHT_LOWER, rgb(.15,.19,.25), .14, V3d_ZBUFFER);
        scene_->staticAxis = true;
    }
    return {};
}

void Viewport::enableGizmo(bool enabled) {
    finishGesture();
    gizmo_ = enabled;
    layout_ = {};
    schedule();
}

bool Viewport::gestureActive() const {
    return drag_ == Drag::AxisPress || drag_ == Drag::AxisRotate;
}

void Viewport::setAxisHover(bool inside, int index) {
    if (inside_ == inside && highlighted_ == index) return;
    hint_.stop();
    if (inside_) QToolTip::hideText();
    inside_ = inside;
    highlighted_ = index;
    if (inside) {
        clearHover();
        setCursor(index < 0 ? Qt::OpenHandCursor : Qt::PointingHandCursor);
        hint_.start(400);
    } else unsetCursor();
    schedule();
}

void Viewport::finishGesture() {
    if (gestureActive()) {
        drag_ = Drag::None;
        pressed_ = -1;
        endNavigation();
        unsetCursor();
        schedule();
    }
    setAxisHover(false,-1);
}

bool Viewport::cancelGizmoGesture() {
    if (!gestureActive()) return false;
    if (ready()) {
        applyCamera(originalCamera_);
        autoFit_ = previousFit_;
    }
    finishGesture();
    return true;
}

void Viewport::axisMove(QPointF pos) {
    if (drag_ == Drag::AxisPress) {
        auto delta = pos-start_;
        if (QPointF::dotProduct(delta,delta)<16.) return;
        drag_ = Drag::AxisRotate;
        beginNavigation();
        autoFit_ = false;
        highlighted_ = -1;
        setCursor(Qt::ClosedHandCursor);
    }
    if (pos != last_) {
        applyCamera(orbitCamera(camera(),pos-last_));
        last_ = pos;
        schedule();
    }
}

void Viewport::leaveEvent(QEvent*) {
    if (!gestureActive()) setAxisHover(false,-1);
    clearHover();
}
void Viewport::clearHover() {
    hoverTimer_.stop();
    if (!ready() || !scene_->hasDetected()) return;
    scene_->clearDetected();
    schedule(); // A midpoint also needs its overlay removed.
    emit hoverChanged();
}
void Viewport::beginNavigation(bool kinetic) {
    hoverTimer_.stop();
    if (scene_->hasDetected()) {
        scene_->clearDetected();
        emit hoverChanged();
    }
    if (!scene_->large && !previewing()) return;
    if (kinetic) settleTimer_.start(140, this);
    navigating_ = true;
}
void Viewport::endNavigation() {
    settleTimer_.stop();
    if (std::exchange(navigating_, false)) schedule();
}
void Viewport::mousePressEvent(QMouseEvent* e) {
    if (!ready() || !pixelMap().valid() || gestureActive()) return;
    // A rapid second press may arrive before the queued camera redraw.
    // Resolve it against a displayed frame, never the old front endpoint.
    if (layout_.contains(e->position()) && layout_!=gizmoLayout(camera(),size())) {
        render();
        if (!ready() || !layout_.valid) return;
    }
    if (drag_ != Drag::None && (e->buttons() & ~e->button())) return;
    setAxisHover(false,-1);
    hoverTimer_.stop();
    endNavigation();
    start_ = last_ = e->position();
    drag_ = Drag::None;
    blockMenu_ = layout_.contains(start_);
    if (blockMenu_ && e->button()==Qt::LeftButton && !e->modifiers().testFlag(Qt::AltModifier)) {
        clearHover();
        if (pinching_ || e->modifiers()!=Qt::NoModifier || !visibleModel()) {
            drag_ = Drag::Cancelled;
            if (!visibleModel()) emit failed(tr("全部零件已隐藏，请先显示零件。"));
            return;
        }
        setFocus(Qt::MouseFocusReason);
        originalCamera_ = camera();
        previousFit_ = autoFit_;
        pressedLayout_ = layout_;
        pressed_ = layout_.hit(start_);
        drag_ = Drag::AxisPress;
        setAxisHover(true,pressed_);
        hint_.stop();
        return;
    }
    const bool right = e->button() == Qt::RightButton;
    if (right) {
        drag_ = Drag::RightPress;
    } else if (e->button() == Qt::MiddleButton ||
        (e->button() == Qt::LeftButton && e->modifiers().testFlag(Qt::AltModifier))) {
        drag_ = e->modifiers().testFlag(Qt::ShiftModifier) ? Drag::Pan : Drag::Rotate;
        if (drag_ == Drag::Rotate) {
            auto [x,y] = pixelMap().toPixel(start_.x(), start_.y());
            scene_->view->StartRotation(x,y);
        }
        setCursor(Qt::ClosedHandCursor);
    } else if (e->button() == Qt::LeftButton) {
        drag_ = Drag::Click;
    }
}
void Viewport::mouseMoveEvent(QMouseEvent* e) {
    if (!ready()) return;
    auto pos = e->position();
    if (gestureActive()) {
        if (!e->buttons().testFlag(Qt::LeftButton)) finishGesture();
        else axisMove(pos);
        return;
    }
    if (drag_ == Drag::None) {
        if (layout_.contains(pos)) {
            hoverPosition_=pos;
            setAxisHover(true,layout_.hit(pos));
            return;
        }
        setAxisHover(false,-1);
    }
    if (drag_ == Drag::RightPress) {
        if ((pos - start_).manhattanLength() < QApplication::startDragDistance()) return;
        // Keep the entire drag displacement and never open a menu on return.
        drag_ = Drag::Pan;
        setCursor(Qt::ClosedHandCursor);
    }
    if (drag_ == Drag::None) {
        if (previewing()) return;
        if (!scene_->stats.deferred) detect(pos);
        else if (!clipped() && !hoverTimer_.isActive()) hoverTimer_.start(28, this);
    } else if (drag_ == Drag::Rotate) {
        auto [x,y] = pixelMap().toPixel(pos.x(),pos.y());
        if (x < 0) return;
        beginNavigation();
        autoFit_ = false;
        scene_->view->Rotation(x,y);
        schedule();
    } else if (drag_ == Drag::Pan) {
        beginNavigation();
        pan(pos - last_);
    } else if ((pos - start_).manhattanLength() >= QApplication::startDragDistance()) drag_ = Drag::Cancelled;
    last_ = pos;
}
void Viewport::mouseDoubleClickEvent(QMouseEvent* e) {
    if (layout_.contains(e->position()) && e->button()==Qt::LeftButton) {
        mousePressEvent(e);
        return;
    }
    QWidget::mouseDoubleClickEvent(e);
}
void Viewport::mouseReleaseEvent(QMouseEvent* e) {
    if (gestureActive()) {
        if (e->button() != Qt::LeftButton) return;
        axisMove(e->position());
        const int axis = pressedLayout_.clickTarget(pressed_);
        const bool click = drag_ == Drag::AxisPress && axis >= 0 && layout_==pressedLayout_
            && layout_.hit(e->position()) == pressed_;
        finishGesture();
        if (click) {
            setOrientation(axes[axis]);
            hoverPosition_=e->position();
            setAxisHover(true,gizmoLayout(camera(),size()).hit(hoverPosition_));
        }
        return;
    }
    auto drag = std::exchange(drag_, Drag::None);
    unsetCursor();
    endNavigation();
    if (previewing()) return;
    if (ready() && !blockMenu_ && drag == Drag::RightPress && e->button() == Qt::RightButton &&
        (e->position() - start_).manhattanLength() < QApplication::startDragDistance() &&
        !measuring_ && !clipped() && scene_->context->NbSelected() > 0) {
        emit selectionMenuRequested(e->globalPosition().toPoint());
        return;
    }
    if (!ready() || clipped() || drag != Drag::Click || e->button() != Qt::LeftButton || !pixelMap().valid() ||
        (e->position() - start_).manhattanLength() >= QApplication::startDragDistance()) return;
    if (layout_.contains(e->position())) return;
    detect(e->position());
    if (measuring_) {
        emit measurementPicked();
        return;
    }
    scene_->context->SelectDetected(e->modifiers().testFlag(Qt::ControlModifier)
                                      ? AIS_SelectionScheme_XOR : AIS_SelectionScheme_Replace);
    schedule();
    emit selectionChanged();
}
void Viewport::pan(QPointF delta) {
    const auto m = pixelMap();
    if (!m.valid()) return;
    autoFit_ = false;
    scene_->view->Pan(qRound(delta.x()*m.pixelWidth/m.logicalWidth),
                      qRound(-delta.y()*m.pixelHeight/m.logicalHeight));
    schedule();
}
void Viewport::zoom(double factor) { zoomAt(rect().center(), factor); }
void Viewport::zoomAt(QPointF position, double factor) {
    if (!ready() || !(factor > 0) || !std::isfinite(factor)) return;
    if (measuring_) clearHover();
    const auto& view = scene_->view;
    auto [x,y] = pixelMap().toPixel(position.x(), position.y());
    if (x < 0) return;
    const auto& cam = view->Camera();
    auto world = [&] {
        double a, b, c;
        view->Convert(x,y,a,b,c);
        return gp_Pnt(a,b,c);
    };
    autoFit_ = false;
    const auto anchor = world();
    cam->SetScale(std::clamp(cam->Scale()/factor, 1e-5, 1e12));
    cam->MoveEyeTo(cam->Eye().Translated(gp_Vec(world(),anchor)));
    schedule();
}
void Viewport::wheelEvent(QWheelEvent* e) {
    if (!ready() || pinching_ || gestureActive()) return;
    // Qt Cocoa supplies pixel deltas even for a mechanical wheel. Use the
    // gesture phase on this event, since devices can share a pointing ID.
    const auto pixels = e->pixelDelta();
    const int angle = e->angleDelta().y();
#ifdef Q_OS_WIN
    // Windows sends angle-only WM_MOUSEHWHEEL (including Alt+wheel).
    // Use half a logical pixel per unit, as for a 60 px / 120 unit vertical step.
    if (!angle && pixels.isNull() && e->angleDelta().x()) {
        beginNavigation(true);
        pan({e->angleDelta().x() / 2., 0.});
        e->accept();
        return;
    }
#endif
    const bool gesture = e->phase() != Qt::NoScrollPhase
        && (!pixels.isNull() || e->source() == Qt::MouseEventSynthesizedBySystem);
    if (!scrollZoom_ && (gesture || (!angle && !pixels.y()))) {
        if (!pixels.isNull()) {
            beginNavigation(true);
            pan(pixels);
        }
    } else {
        const double steps = !gesture && angle ? angle / 120. : pixels.y() / 60.;
        if (steps != 0.) {
            beginNavigation(true);
            zoomAt(e->position(), std::pow(1.18,std::clamp(steps,-5.,5.)));
        }
    }
    if (e->phase() == Qt::ScrollEnd) endNavigation();
    e->accept();
}
bool Viewport::event(QEvent* e) {
    try {
        if (gestureActive() && (e->type()==QEvent::ShortcutOverride || e->type()==QEvent::KeyPress)
            && static_cast<QKeyEvent*>(e)->key()==Qt::Key_Escape) {
            e->accept();
            if (e->type()==QEvent::KeyPress) cancelGizmoGesture();
            return true;
        }
        if (e->type() == QEvent::Timer) {
            auto* timer = static_cast<QTimerEvent*>(e);
            if (timer->timerId() == settleTimer_.timerId()) {
                endNavigation();
                return true;
            }
            if (timer->timerId() == hoverTimer_.timerId()) {
                hoverTimer_.stop();
                if (ready() && !inside_ && !navigating_ && !pinching_ && drag_ == Drag::None) detect(last_);
                return true;
            }
        }
        if (e->type() == QEvent::FocusOut || e->type() == QEvent::WindowDeactivate || e->type() == QEvent::Hide
            || e->type() == QEvent::UngrabMouse) {
            finishGesture();
            hoverTimer_.stop();
            pinching_ = false;
            drag_ = Drag::None;
            unsetCursor();
            endNavigation();
        }
        if (e->type() == QEvent::WinIdChange || e->type() == QEvent::DevicePixelRatioChange ||
            e->type() == QEvent::ScreenChangeInternal) {
            finishGesture();
            layout_ = {};
            schedule(true);
        }
        if (e->type() == QEvent::NativeGesture && ready()) {
            if (gestureActive()) return true;
            auto* g = static_cast<QNativeGestureEvent*>(e);
            if (g->gestureType() == Qt::BeginNativeGesture) pinching_ = true;
            if (g->gestureType() == Qt::EndNativeGesture) {
                pinching_ = false;
                endNavigation();
            }
            if (g->gestureType() == Qt::ZoomNativeGesture) {
                beginNavigation(true);
                zoomAt(g->position(), 1. + g->value());
                return true;
            }
        }
        return QWidget::event(e);
    } catch (const Standard_Failure&) {
        finishGesture();
        drag_ = Drag::None;
        endNavigation();
        emit failed(tr("视图操作失败，请尝试适应窗口。"));
        return true;
    }
}
}
