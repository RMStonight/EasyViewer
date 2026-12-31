#pragma once

#include "cad/Pinned.h"
#include <QSet>
#include <QWidget>
#include <optional>
#include <tuple>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSpinBox;
class QToolButton;

namespace rcv {

class GuideTools;

class MeasurePanel final : public QWidget {
    Q_OBJECT
public:
    explicit MeasurePanel(QWidget* parent = nullptr);
    void setDocument(DocumentPtr document);
    void activate();
    void deactivate();
    bool escape();
    void acceptPick(const Entity& entity);
    void onHidden(const QSet<int>& hidden);
    void setSelection(const QSet<int>& nodeIndices);
    const QSet<int>& selection() const { return selection_; }
    void setClipped(bool clipped);

    bool active() const { return active_; }
    MeasureMode mode() const;
    TopAbs_ShapeEnum pickType() const;
    SnapKind pointSource() const;
    FaceUse faceSource() const {
        if (isGuide(building_)) return FaceUse::Bounded;
        if (mode()==MeasureMode::Diameter || mode()==MeasureMode::CenterDistance ||
            mode()==MeasureMode::ArcLength) return FaceUse::Cylinder;
        if (mode()==MeasureMode::Minimum && document_ && document_->hasSldprtIndex()) return FaceUse::FiniteEdge;
        return pickType() == TopAbs_FACE ? faceUse(mode()) : FaceUse::Bounded;
    }
    const QVector<Entity>& guides() const { return guides_; }
    QVector<Entity> visibleGuides() const;
    bool previewingGuide() const { return isGuide(building_); }
    int precision() const;
    static QString guideName(SnapKind kind);
    qint64 firstExactNs() const { return firstExactNs_; }
    const Measurement& result() const { return result_; }
    Entity first() const { return first_; }
    Entity second() const { return second_; }
    QString resultText() const;
    const QVector<Pinned>& pins() const { return pins_; }
    QVector<Pinned> annotations() const;

signals:
    void pickTypeRequested(TopAbs_ShapeEnum type);
    void inputsChanged();
    void pinsChanged();
    void annotationsChanged();
    void hint(QString text);

private:
    class SummaryLabel;
    QWidget* modeTools_;
    QComboBox *mode_, *target_, *scope_, *snap_;
    QLabel* snapLabel_;
    QSpinBox* precision_;
    SummaryLabel* value_;
    QLabel *step_, *objects_, *details_, *summary_;
    QPushButton *swap_, *back_, *copy_, *pin_, *removePin_;
    QToolButton *review_, *guideTool_;
    GuideTools* guideBar_;
    QWidget* pinGroup_;
    QListWidget* pinList_;
    DocumentPtr document_;
    Entity first_, second_;
    Measurement result_;
    qint64 firstExactNs_ = 0;
    // Bound to the current immutable document. Never populated by display estimates.
    std::optional<std::pair<QSet<int>,Measurement>> lastExactBounds_;
    QSet<int> selection_, hidden_;
    bool active_ = false;
    bool clipped_ = false;
    std::optional<int> cadMode_;
    int nextId_ = 1;
    QVector<Pinned> pins_;
    QVector<Entity> guides_;
    SnapKind building_ = SnapKind::Original;
    int nextGuideId_ = 1;
    std::optional<std::tuple<TopAbs_ShapeEnum, SnapKind, FaceUse>> requested_;

    void changeMode();
    void setupGuideTools();
    void updateGuideList(int preferred = 0);
    void updateGuideActions();
    void addGuide(Entity guide);
    void useGuide(Entity guide);
    void removeGuides(int id);
    void clear();
    void refresh();
    void render();
    void updateBounds();
    bool displayEstimate() const;
    QSet<int> boundsLeaves() const;
    void pinCurrent();
    void refreshPins();
    void clearPins();
    void reject(const QString& reason);
    void swapInputs();
    void back();
    QString pickName() const;
    QString path(int node) const;
    QString number(double value) const;
    QString mainValue(const Measurement& m) const;
    QString extraValue(const Measurement& m) const;
    std::array<QString, 3> components(const Measurement& m) const;
    QString details(const Measurement& m, bool reverseFoot) const;
    bool reverseFoot() const;
};

} // namespace rcv
