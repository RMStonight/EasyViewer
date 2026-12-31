#pragma once
#include "core/NavigationGizmo.h"
#include "cad/Measure.h"
#include "core/ImportResult.h"
#include <QBasicTimer>
#include <QElapsedTimer>
#include <QTimer>
#include <QSet>
#include <QWidget>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>

class QNativeGestureEvent;
namespace rcv {
struct Pinned;
struct StepPreview;
using Pick = Entity;

class Viewport final : public QWidget {
    Q_OBJECT
public:
    // Per successful scene submission. Interaction counters belong to the
    // view, not the immutable (and potentially shared) source document.
    struct Stats {
        int objects = 0, indexed = 0, activations = 0, firstCandidates = 0;
        bool deferred = false;
        qint64 presentationNs = 0, displayNs = 0, indexNs = 0, firstDrawNs = 0;
        qint64 activationNs = 0, firstPickNs = 0;
    };
    Stats stats() const;
    explicit Viewport(QWidget* parent = nullptr);
    ~Viewport() override;
    void shutdown();
    bool setDocument(DocumentPtr doc);
#ifdef RCV_ENABLE_SLDPRT
    void adoptSldprtIndex(DocumentPtr doc);
#endif
    bool showPreview(const StepPreview&);
    void setPreviewHidden(const QSet<int>& rows);
    void clearPreview();
    bool previewing() const;
    DocumentPtr document() const { return document_; }
    bool ready() const;
    static int liveContexts();
    static int liveDrivers();
    void enableGizmo(bool enabled);
    bool cancelGizmoGesture();
    bool gestureActive() const;
    const GizmoLayout& navigationLayout() const { return layout_; }
    int navigationHover() const { return highlighted_; }
    void setOrientation(Orientation orientation);
    void fit();
    void zoom(double factor);
    void setEdges(bool enabled);
    void setScrollZoom(bool enabled) { scrollZoom_ = enabled; }
    void showInputs(const Entity& first, const Entity& second, const QVector<Entity>& guides = {},
                    int precision = 2);
    void setPins(const QVector<Pinned>& pins);
    void setClip(int axis = -1, double position = 0., bool flip = false);
    bool clipped() const;
    void captureMeasurements(bool active);
    void setPickType(TopAbs_ShapeEnum type, SnapKind snap = SnapKind::Original, FaceUse use = FaceUse::Bounded);
    TopAbs_ShapeEnum pickType() const { return pickType_; }
    void clearSelection();
    QSet<int> selectedNodes() const;
    void selectNodes(const QSet<int>& nodes);
    void applyDisplay(const QSet<int>& hidden, const QSet<int>& transparent);
    void focusNodes(const QSet<int>& nodes);
    bool isDisplayed(int node) const;
    double transparency(int node) const;
    Pick hovered() const;
    Pick selected() const;
    QPointF project(const gp_Pnt& p) const;
    PixelMap pixelMap() const;
    QString diagnostic() const;
    CameraFrame camera() const;
    QImage currentFrame() const;
    QImage captureFrame();

signals:
    void initialized();
    void frameDrawn();
    void previewFrameDrawn(quint64 generation);
    void previewFailed(quint64 generation);
    void sceneSubmitted(qint64 nanoseconds);
    void measurementPicked();
    void failed(QString detail);
    void selectionChanged();
    void selectionMenuRequested(QPoint globalPosition);
    void hoverChanged();

protected:
    QPaintEngine* paintEngine() const override { return nullptr; }
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void showEvent(QShowEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void leaveEvent(QEvent*) override;
    bool event(QEvent*) override;
    bool eventFilter(QObject*, QEvent*) override;

private:
    struct Scene;
    std::unique_ptr<Scene> scene_;
    DocumentPtr document_;
    QTimer redraw_;
    QBasicTimer hoverTimer_, settleTimer_;
    QElapsedTimer lastFrame_;
    WId bound_ = 0;
    enum class Drag { None, Click, RightPress, Rotate, Pan, Cancelled, AxisPress, AxisRotate };
    Drag drag_ = Drag::None;
    GizmoLayout layout_, pressedLayout_;
    QPointF hoverPosition_;
    CameraFrame originalCamera_;
    bool gizmo_ = true, inside_ = false, previousFit_ = false, blockMenu_ = false;
    int highlighted_ = -1, pressed_ = -1;
    QTimer hint_;
    void setAxisHover(bool inside, int index);
    void axisMove(QPointF position);
    void finishGesture();
    bool visibleModel() const;
    void applyCamera(const CameraFrame&);
    GizmoLayout updateGizmo(bool capture) const;
    QPointF start_, last_;
    TopAbs_ShapeEnum pickType_ = TopAbs_SHAPE;
    bool edges_ = true, scrollZoom_ = false, pinching_ = false;
    bool measuring_ = false, navigating_ = false;
    bool autoFit_ = true;
    bool stopped_ = false, resized_ = false;
    void schedule(bool resized = false);
    void render();
    void unbind();
    void resetPreviewInput();
    void failPreview();
    void fitVisible();
    void zoomAt(QPointF position, double factor);
    void detect(QPointF position);
    void clearHover();
    void beginNavigation(bool kinetic = false);
    void endNavigation();
    void pan(QPointF delta);
};
}
