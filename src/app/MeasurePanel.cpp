#include <QElapsedTimer>
#include "app/MeasurePanel.h"
#include "app/GuideTools.h"
#include "app/MeasureTools.h"
#include "cad/Construction.h"

#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <cmath>
#include <utility>

namespace rcv {
namespace {
using Mode = MeasureMode;

QString annotationPrefix(const Measurement& m) {
    switch (m.mode) {
    case Mode::SurfaceInfo:
        if (m.angular()) return "Half angle  ";
        return std::isfinite(m.majorRadius) ? "Minor R  " : "R  ";
    case Mode::ArcLength: return "Arc  ";
    case Mode::AxisDistance: return "Axis  ";
    case Mode::Minimum: return "Min  ";
    case Mode::EdgeLength: return "L  ";
    case Mode::Diameter: return "Dia  ";
    case Mode::PlaneAngle:
    case Mode::Bounds: return {};
    default: return "D  ";
    }
}

QString shapeName(TopAbs_ShapeEnum type) {
    switch (type) {
    case TopAbs_VERTEX: return "顶点";
    case TopAbs_EDGE: return "边";
    case TopAbs_FACE: return "面";
    case TopAbs_SOLID: return "实体";
    default: return "零件";
    }
}

TopAbs_ShapeEnum inputType(const Entity& e) {
    if (e.shape.IsNull()) return TopAbs_SHAPE;
    if (isGuideLine(e.snap)) return TopAbs_EDGE;
    return e.isPoint() ? TopAbs_VERTEX : e.shape.ShapeType();
}

QString guideTag(const Entity& e) {
    return QString(e.isPoint() ? "P" : isGuideLine(e.snap) ? "L" : "F") + QString::number(e.guideId);
}

// Buttons and the narrow-window combo share one selection and one set of
// icons. Switching layouts must never clear an in-progress measurement.
class ModeTools final : public QWidget {
public:
    explicit ModeTools(QComboBox* combo) : combo_(combo) {
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        auto style = modeButtonStyle();
        style += "QToolButton { padding: 3px 2px; }";
        setStyleSheet(style);
        combo_->setParent(this);
        combo_->setAccessibleName(tr("测量方式"));
        combo_->setIconSize({22,22});
        combo_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        connect(group, &QButtonGroup::idToggled, this, [this](int index, bool checked) {
            if (checked) combo_->setCurrentIndex(index);
        });
        connect(combo_, &QComboBox::currentIndexChanged, this, [this](int index) {
            if (auto* button = group->button(index)) button->setChecked(true);
        });
        configure(false,false);
    }

    bool configure(bool native, bool complete) {
        const bool bounds = !native || complete;
        if (!buttons_.isEmpty() && native == native_ && bounds == bounds_) return false;
        native_ = native;
        bounds_ = bounds;
        const QSignalBlocker block(combo_);
        qDeleteAll(buttons_);
        buttons_.clear();
        combo_->clear();
        const auto add = [&](Mode mode, const QString& name, const QString& tip) {
            const QString help = name + " · " + tip;
            const int index = combo_->count();
            QIcon icon(new MeasureIcon(mode));
            combo_->addItem(icon, name, int(mode));
            combo_->setItemData(index, help, Qt::ToolTipRole);
            auto* button = new QToolButton(this);
            button->setObjectName("measureMode" + QString::number(int(mode)));
            button->setIcon(icon);
            button->setIconSize({20,20});
            button->setText(name);
            button->setAccessibleName(name);
            button->setToolTip(help);
            button->setCheckable(true);
            button->setAutoRaise(true);
            group->addButton(button, index);
            buttons_.append(button);
        };
        add(Mode::VertexDistance, tr("两点距离"), tr("混选顶点、中点、圆心和曲线极点。选圆心显示直径与半径，选两个圆心测中心距"));
        if (native) {
            add(Mode::Diameter, tr("直径"), tr("单击圆边、圆弧、圆柱面或球面，同时显示半径"));
            add(Mode::CenterDistance, tr("圆心距"), tr("选两条圆边或圆弧，测量空间圆心距"));
            add(Mode::AxisDistance, tr("轴线距"), tr("选两个圆柱、圆锥或圆环面，测量两条无限延伸轴线的最短距离"));
            add(Mode::SurfaceInfo, tr("曲面参数"), tr("单击圆柱面或球面看半径，点锥面看半角和顶角，点圆环面看主半径和小半径"));
            add(Mode::PlaneDistance, tr("平面距离"), tr("选两个平行平面，测量法向距离"));
        }
        add(Mode::PointLine, tr("点至直线"), native ? tr("点到无限延伸直边的垂距") : tr("测量点到无限延伸直边、切线、法线或轴线的垂距"));
        add(Mode::PointPlane, tr("点至平面"), native ? tr("点到无限延伸平面的垂距") : tr("测量点到无限延伸平面或切平面的垂距。垂足可在边界外"));
        if (native) add(Mode::Minimum, tr("边间最小距离"), tr("两条有限直边、圆边或圆弧之间的最短距离。不可用于判断实体干涉"));
        else add(Mode::Minimum, tr("最小距离"), tr("选择两条边、两个面、边和面或两个实体，测量最短距离"));
        add(Mode::EdgeLength, tr("直边长度"), tr("选择一条直边，测量两端之间的长度"));
        if (native) add(Mode::ArcLength, tr("弧长"), tr("沿原始圆弧测量长度，选择整圆时计算周长"));
        add(Mode::PlaneAngle, tr("平面夹角"), tr("选择两个平面，测量 0° 至 90° 的小夹角"));
        if (bounds) add(Mode::Bounds, native ? tr("近似包围盒") : tr("世界包围盒"), tr("按模型 X、Y、Z 轴测量跨度。点击视口或左树选件，%1 加选。部分还原时可切换为显示估算").arg(multiSelectKey));
        group->button(combo_->currentIndex())->setChecked(true);
        measureWidths();
        return true;
    }

    QSize sizeHint() const override { return full_; }
    QSize minimumSizeHint() const override { return {combo_->sizeHint().width(), full_.height()}; }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        adapt(event->size().width());
    }
    void changeEvent(QEvent* event) override {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
            measureWidths();
    }
private:
    void measureWidths() {
        if (buttons_.isEmpty()) return;
        iconsWidth_ = spacing * (int(buttons_.size()) - 1);
        full_ = {iconsWidth_, combo_->sizeHint().height()};
        for (auto* button : std::as_const(buttons_)) {
            button->setToolButtonStyle(Qt::ToolButtonIconOnly);
            iconsWidth_ += button->sizeHint().width();
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            full_.rwidth() += button->sizeHint().width();
            full_.rheight() = std::max(full_.height(), button->sizeHint().height());
        }
        setFixedHeight(full_.height());
        adapt(width());
        updateGeometry();
    }
    void adapt(int width) {
        // Position at the polished button sizes. A macOS box layout adds
        // extra platform margins, clipping icons near a breakpoint.
        const bool compact = width < full_.width();
        const bool collapsed = width < iconsWidth_;
        combo_->setVisible(collapsed);
        if (collapsed) combo_->setGeometry(rect());
        int left = 0;
        const int gap = compact && !collapsed ? (width - iconsWidth_) / int(buttons_.size()) : 0;
        for (auto* button : std::as_const(buttons_)) {
            button->setVisible(!collapsed);
            if (collapsed) continue;
            button->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
            const auto size = button->sizeHint();
            button->setGeometry(left + gap / 2, (height()-size.height()) / 2, size.width(), size.height());
            left += size.width() + gap + spacing;
        }
    }
    static constexpr int spacing = 1;
    QButtonGroup* group = new QButtonGroup(this);
    bool native_ = false, bounds_ = true;
    QComboBox* combo_;
    QVector<QToolButton*> buttons_;
    QSize full_;
    int iconsWidth_ = 0;
};

} // namespace

// Keep the two toolbar rows at a stable height, even for long errors or
// dimensions. The details menu retains the full text, including object paths.
class MeasurePanel::SummaryLabel final : public QLabel {
public:
    QString compact;
    SummaryLabel() { setTextFormat(Qt::PlainText); }
    QSize minimumSizeHint() const override { return {0, fontMetrics().height()}; }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setPen(palette().windowText().color());
        const bool shorten = !compact.isEmpty() && width() < fontMetrics().horizontalAdvance(text());
        painter.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter,
                         fontMetrics().elidedText(shorten ? compact : text(), Qt::ElideRight, width()));
    }
};

MeasurePanel::MeasurePanel(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(10,3,10,5);
    layout->setSpacing(3);
    auto* tools = new QHBoxLayout;
    tools->setSpacing(6);
    layout->addLayout(tools);
    mode_ = new QComboBox;
    mode_->setObjectName("measureMode");
    modeTools_ = new ModeTools(mode_);
    tools->addWidget(modeTools_);
    snapLabel_ = new QLabel(tr("取点"));
    tools->addWidget(snapLabel_);
    snap_ = new QComboBox;
    snapLabel_->setBuddy(snap_);
    snap_->setObjectName("measureSnap");
    snap_->setAccessibleName(tr("取点方式"));
    snap_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    snap_->addItem(tr("自动"), int(SnapKind::Auto));
    snap_->addItem(tr("顶点 / 中点"), int(SnapKind::Original));
    snap_->addItem(tr("圆心"), int(SnapKind::CircleCenter));
    snap_->addItem(tr("曲线极点"), int(SnapKind::Extremum));
    snap_->setToolTip(tr("自动优先捕捉附近的顶点、中点和极点，点击圆边其他位置取圆心。可在 A、B 之间切换。"
                         "曲线极点取圆或椭圆沿世界 X、Y、Z 方向的极值，需靠近目标点。"));
    snap_->setProperty("fullTip",snap_->toolTip());
    tools->addWidget(snap_);
    target_ = new QComboBox;
    target_->setObjectName("measureTarget");
    target_->setAccessibleName(tr("选取类型"));
    target_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    tools->addWidget(target_);
    scope_ = new QComboBox;
    scope_->setObjectName("measureScope");
    scope_->setAccessibleName(tr("测量范围"));
    scope_->addItems({tr("所选零件（未选时全模型）"), tr("整份模型（含隐藏件）")});
    tools->addWidget(scope_);
    tools->addStretch();
    tools->addWidget(new QLabel(tr("小数位")));
    precision_ = new QSpinBox;
    precision_->setObjectName("measurePrecision");
    precision_->setAccessibleName(tr("测量小数位"));
    precision_->setRange(0, 6);
    precision_->setValue(2);
    precision_->setAlignment(Qt::AlignCenter);
    precision_->setMinimumWidth(52);
    tools->addWidget(precision_);

    auto* controls = new QHBoxLayout;
    controls->setSpacing(6);
    layout->addLayout(controls);
    value_ = new SummaryLabel;
    value_->setObjectName("measureValue");
    auto bold = font();
    bold.setBold(true);
    value_->setFont(bold);
    controls->addWidget(value_);
    step_ = new SummaryLabel;
    step_->setObjectName("measureStep");
    controls->addWidget(step_, 1);
    guideTool_ = new QToolButton;
    guideTool_->setObjectName("measureGuides");
    guideTool_->setCheckable(true);
    guideTool_->setStyleSheet(modeButtonStyle());
    guideTool_->setIconSize({12,12});
    guideTool_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    guideTool_->setArrowType(Qt::RightArrow);
    guideTool_->setToolTip(tr("展开或收起辅助几何工具。可在模型上添加、复用和管理辅助点、线、面。"));
    controls->addWidget(guideTool_);
    guideBar_ = new GuideTools;
    layout->addWidget(guideBar_);
    setupGuideTools();
    const auto command = [&](const char* id, const QString& name, const QString& help) {
        auto* button = new QPushButton(name);
        button->setObjectName(id);
        button->setToolTip(help);
        // Platform push buttons otherwise reserve dialog-sized margins even
        // when the toolbar needs the space for the measurement itself.
        button->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        button->setMinimumWidth(button->fontMetrics().horizontalAdvance(name) + 26);
        controls->addWidget(button);
        return button;
    };
    back_ = command("measureBack", tr("后退"), tr("撤销最后一次选取"));
    swap_ = command("measureSwap", tr("交换 A/B"), tr("交换已选对象，保持同一对测量点"));
    copy_ = command("measureCopy", tr("复制"), tr("复制测量结果、单位和对象路径"));
    pin_ = command("measurePin", tr("固定"), tr("固定本次标注，开始下一轮测量"));
    review_ = new QToolButton;
    review_->setObjectName("measureReview");
    review_->setText(tr("详情与标注"));
    review_->setPopupMode(QToolButton::InstantPopup);
    auto* popup = new QMenu(review_);
    review_->setMenu(popup);
    review_->setMinimumWidth(review_->sizeHint().width() + 14);
    controls->addWidget(review_);
    auto* content = new QWidget;
    content->setFixedWidth(390);
    auto* sheet = new QVBoxLayout(content);
    auto* action = new QWidgetAction(popup);
    action->setDefaultWidget(content);
    connect(popup, &QMenu::aboutToShow, this, [=] {
        // Measure wrapped text at the menu's final width. A default widget
        // action has no usable width during its first sizeHint() pass.
        content->setFixedHeight(sheet->totalHeightForWidth(content->width()));
        action->setData(content->height()); // Invalidate cached menu geometry.
    });
    const auto label = [&](const char* id) {
        auto* text = new QLabel;
        text->setObjectName(id);
        text->setTextFormat(Qt::PlainText);
        text->setWordWrap(true);
        text->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        text->setTextInteractionFlags(Qt::TextSelectableByMouse);
        sheet->addWidget(text);
        return text;
    };
    summary_ = label("measureSummary");
    summary_->setFont(bold);
    details_ = label("measureDetails");
    objects_ = label("measureObjects");
    objects_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    objects_->setMaximumHeight(fontMetrics().lineSpacing() * 5);
    pinGroup_ = new QWidget;
    auto* pinsLayout = new QVBoxLayout(pinGroup_);
    pinsLayout->setContentsMargins(0, 0, 0, 0);
    pinsLayout->addWidget(new QLabel(tr("本次会话的固定标注")));
    pinList_ = new QListWidget;
    pinList_->setObjectName("measurePins");
    pinList_->setWordWrap(true);
    pinList_->setFixedHeight(fontMetrics().lineSpacing() * 6 + 12);
    pinsLayout->addWidget(pinList_);
    auto* edits = new QHBoxLayout;
    removePin_ = new QPushButton(tr("删除选中"));
    removePin_->setObjectName("measureDeletePin");
    auto* clearAll = new QPushButton(tr("清空标注"));
    clearAll->setObjectName("measureClearPins");
    edits->addWidget(removePin_);
    edits->addWidget(clearAll);
    pinsLayout->addLayout(edits);
    sheet->addWidget(pinGroup_);
    pinGroup_->hide();
    popup->addAction(action);

    connect(mode_, &QComboBox::currentIndexChanged, this, &MeasurePanel::changeMode);
    connect(snap_, &QComboBox::currentIndexChanged, this, [this] {
        // Switching the source of B must not discard the already verified A.
        if (result_.ok()) return clear();
        result_ = {};
        refresh();
    });
    connect(target_, &QComboBox::currentIndexChanged, this, [this] {
        // Retain an edge or face A for a mixed edge-to-face minimum.
        if (mode() == Mode::Minimum && first_.node >= 0 && second_.node < 0
            && (first_.shape.ShapeType() == TopAbs_EDGE || first_.shape.ShapeType() == TopAbs_FACE)
            && pickType() != TopAbs_SOLID) {
            result_ = {};
            refresh();
        } else clear();
    });
    connect(scope_, &QComboBox::currentIndexChanged, this, &MeasurePanel::updateBounds);
    connect(swap_, &QPushButton::clicked, this, &MeasurePanel::swapInputs);
    connect(back_, &QPushButton::clicked, this, &MeasurePanel::back);
    connect(precision_, &QSpinBox::valueChanged, this, [this] {
        render();
        emit inputsChanged();
        if (!pins_.isEmpty()) refreshPins();
        else if (result_.ok()) emit annotationsChanged();
    });
    connect(pin_, &QPushButton::clicked, this, &MeasurePanel::pinCurrent);
    connect(pinList_, &QListWidget::currentRowChanged, this, [this](int row) {
        removePin_->setEnabled(row >= 0);
    });
    connect(removePin_, &QPushButton::clicked, this, [this] {
        const int row = pinList_->currentRow();
        if (row < 0) return;
        pins_.removeAt(row);
        delete pinList_->takeItem(row);
        refreshPins();
    });
    connect(clearAll, &QPushButton::clicked, this, &MeasurePanel::clearPins);
    connect(copy_, &QPushButton::clicked, this, [this] {
        if (!result_.ok()) return;
        QApplication::clipboard()->setText(resultText());
        emit hint(tr("已复制测量结果。"));
    });
    changeMode();
}

MeasureMode MeasurePanel::mode() const { return Mode(mode_->currentData().toInt()); }
int MeasurePanel::precision() const { return precision_->value(); }

void MeasurePanel::setDocument(DocumentPtr doc) {
    const bool native = doc && doc->hasSldprtIndex();
    const bool adopting = native && document_ && document_->sldprt && !document_->hasSldprtIndex()
        && document_->generation == doc->generation;
    document_ = std::move(doc);
    if (static_cast<ModeTools*>(modeTools_)->configure(native,document_ && document_->complete)) {
        const QSignalBlocker block(snap_);
        snap_->setToolTip(native ? tr("自动捕捉顶点、直边中点或圆心。选「曲线极点」后靠近圆边沿 X、Y、Z 的极值点。") : snap_->property("fullTip").toString());
        cadMode_.reset();
        requested_.reset();
        if (adopting && active_ && document_->complete) mode_->setCurrentIndex(mode_->findData(int(Mode::Bounds)));
        changeMode();
    }
    if (adopting) {
        modeTools_->setEnabled(!clipped_);
        modeTools_->setToolTip({});
        return;
    }
    firstExactNs_ = 0;
    lastExactBounds_.reset();
    hidden_.clear();
    selection_.clear();
    requested_.reset();
    building_ = SnapKind::Original;
    guides_.clear();
    guideTool_->setChecked(false);
    const QSignalBlocker blockGuideFilter(guideBar_->current);
    guideBar_->current->setChecked(false);
    updateGuideList();
    nextGuideId_ = 1;
    nextId_ = 1;
    clearPins();
    clear();
    setClipped(false);
    if (document_ && document_->meshOnly() && !native) {
        if (!cadMode_) cadMode_ = mode_->currentIndex();
        mode_->setCurrentIndex(mode_->findData(int(Mode::Bounds)));
    } else if (cadMode_) {
        mode_->setCurrentIndex(*cadMode_);
        cadMode_.reset();
    }
    modeTools_->setEnabled(!cadMode_);
    modeTools_->setToolTip(cadMode_ ? tr("网格只支持近似包围盒。") : QString());
    const bool local = document_ && !document_->complete && document_->canMeasure();
    {
        const QSignalBlocker block(scope_);
        scope_->setCurrentIndex(0);
        scope_->setEnabled(document_ && document_->canMeasure());
        scope_->setItemText(0, local ? tr("仅所选完整零件") : tr("所选零件（未选时全模型）"));
        scope_->setItemText(1, local ? tr("显示估算（所选或可见）") : tr("整份模型（含隐藏件）"));
        scope_->setToolTip(local ? tr("显示估算仅使用可见零件的三角网格。有选择时只估算所选件。")
                                : tr("未选时包含隐藏件。可在视口或左树点选，%1 加选。").arg(multiSelectKey));
    }
    updateBounds();
}

void MeasurePanel::setClipped(bool clipped) {
    if (clipped_ == clipped) return;
    clipped_ = clipped;
    building_ = SnapKind::Original;
    if (clipped) guideTool_->setChecked(false);
    modeTools_->setEnabled(!clipped && !cadMode_);
    target_->setEnabled(!clipped);
    scope_->setEnabled(!clipped && document_ && document_->canMeasure());
    requested_.reset();
    refresh();
    if (!clipped && !result_.ok()) updateBounds();
}

void MeasurePanel::activate() {
    if (active_) return;
    // Set the tool before requesting a pick so re-entry never briefly
    // activates the previous tool's topology on a large assembly.
    const auto initial = cadMode_ ? Mode::Bounds : Mode::VertexDistance;
    snap_->setCurrentIndex(0);
    mode_->setCurrentIndex(mode_->findData(int(initial)));
    active_ = true;
    refresh();
    updateBounds();
}

void MeasurePanel::deactivate() {
    active_ = false;
    building_ = SnapKind::Original;
    requested_.reset();
    clear();
}

void MeasurePanel::changeMode() {
    building_ = SnapKind::Original;
    const QSignalBlocker block(target_);
    const QSignalBlocker blockSnap(snap_);
    snap_->setCurrentIndex(0);
    const bool withPoints = mode() == Mode::VertexDistance || pointProjection(mode());
    snapLabel_->setVisible(withPoints);
    snap_->setVisible(withPoints);
    target_->clear();
    if (mode() == Mode::Minimum && !(document_ && document_->hasSldprtIndex())) {
        for (auto type : {TopAbs_EDGE, TopAbs_FACE, TopAbs_SOLID})
            target_->addItem(shapeName(type), int(type));
    }
    target_->setVisible(target_->count() > 0);
    scope_->setVisible(mode() == Mode::Bounds);
    clear();
    updateBounds();
}

TopAbs_ShapeEnum MeasurePanel::pickType() const {
    if (isGuide(building_)) return building_==SnapKind::TangentLine ? TopAbs_EDGE : TopAbs_FACE;
    switch (mode()) {
    case Mode::VertexDistance: return TopAbs_VERTEX;
    case Mode::PointPlane:
    case Mode::PointLine:
        return first_.node >= 0 && second_.node < 0 && inputType(first_) == TopAbs_VERTEX
            ? (mode()==Mode::PointLine ? TopAbs_EDGE : TopAbs_FACE) : TopAbs_VERTEX;
    case Mode::SurfaceInfo:
    case Mode::AxisDistance:
    case Mode::PlaneDistance:
    case Mode::PlaneAngle: return TopAbs_FACE;
    case Mode::ArcLength:
    case Mode::CenterDistance:
    case Mode::EdgeLength: return TopAbs_EDGE;
    case Mode::Minimum: return document_ && document_->hasSldprtIndex()
            ? TopAbs_EDGE : TopAbs_ShapeEnum(target_->currentData().toInt());
    default: return TopAbs_SHAPE;
    }
}

SnapKind MeasurePanel::pointSource() const {
    if (isGuide(building_)) return building_;
    return pickType() == TopAbs_VERTEX ? SnapKind(snap_->currentData().toInt()) : SnapKind::Original;
}

QString MeasurePanel::pickName() const {
    if (mode() == Mode::Diameter) return tr("圆边、圆弧、圆柱面或球面");
    if (mode() == Mode::CenterDistance || mode() == Mode::ArcLength) return tr("圆边或圆弧");
    if (mode() == Mode::SurfaceInfo) return tr("圆柱面、圆锥面、球面或圆环面");
    if (mode() == Mode::AxisDistance) return tr("圆柱面、圆锥面或圆环面");
    if (mode() == Mode::EdgeLength) return tr("直线边");
    if (document_ && document_->hasSldprtIndex()) {
        if (mode() == Mode::Minimum) return tr("有限直边、圆边或圆弧");
        if (pointSource() == SnapKind::Extremum) return tr("靠近圆边或圆弧的轴向极点");
        if (pointSource() == SnapKind::Auto) return tr("自动捕捉顶点、中点或圆心");
        if (mode() == Mode::PointLine && pickType() == TopAbs_EDGE) return tr("直线边");
    }
    if (pointSource() == SnapKind::Auto) return tr("自动捕捉顶点、中点、极点或圆心");
    if (pointSource() == SnapKind::CircleCenter) return tr("点圆边或圆弧取圆心");
    if (pointSource() == SnapKind::Extremum) return tr("靠近圆弧或椭圆的轴向极点");
    if (pickType() == TopAbs_VERTEX) return tr("顶点或线段中点");
    if (mode()==Mode::PointLine) return tr("直线边或辅助线");
    if (pickType() == TopAbs_FACE && mode() != Mode::Minimum) return tr("平面");
    return shapeName(pickType());
}

void MeasurePanel::clear() {
    first_ = second_ = {};
    result_ = {};
    refresh();
}

bool MeasurePanel::escape() {
    if (isGuide(building_)) {
        building_ = SnapKind::Original;
        refresh();
        return true;
    }
    if (first_.node < 0 && !result_.ok() && result_.error.isEmpty()) return false;
    clear();
    return true;
}

void MeasurePanel::back() {
    if (isGuide(building_)) { escape(); return; }
    if (second_.node < 0) return clear();
    second_ = {};
    result_ = {};
    refresh();
}

void MeasurePanel::swapInputs() {
    if (second_.node < 0 || !result_.swapInputs()) return;
    std::swap(first_, second_);
    refresh();
}

void MeasurePanel::reject(const QString& reason) {
    result_ = {};
    result_.mode = mode();
    result_.generation = document_ ? document_->generation : 0;
    result_.error = reason;
    refresh();
    emit hint(reason);
}

QString MeasurePanel::guideName(SnapKind kind) {
    switch (kind) {
    case SnapKind::SurfacePoint: return tr("曲面点");
    case SnapKind::TangentLine: return tr("曲边切线");
    case SnapKind::NormalLine: return tr("曲面法线");
    case SnapKind::AxisLine: return tr("圆柱 / 圆锥轴线");
    case SnapKind::TangentPlane: return tr("切平面");
    default: return {};
    }
}

void MeasurePanel::setupGuideTools() {
    guideBar_->hide();
    connect(guideTool_, &QToolButton::toggled, this, [this](bool opened) {
        guideTool_->setArrowType(opened ? Qt::DownArrow : Qt::RightArrow);
        guideBar_->setVisible(opened);
        if (!opened && isGuide(building_)) escape();
    });
    for (const auto& [kind, button] : std::as_const(guideBar_->builders)) {
        button->setAccessibleName(guideName(kind));
        connect(button, &QToolButton::toggled, this, [this,kind](bool checked) {
            if (!checked) {
                if (building_ == kind) escape();
                return;
            }
            building_ = kind;
            if (!result_.ok()) result_ = {};
            refresh();
        });
    }
    connect(guideBar_->cancel, &QToolButton::clicked, this, [this] { escape(); });
    connect(guideBar_->items, &QComboBox::currentIndexChanged, this, &MeasurePanel::updateGuideActions);
    connect(guideBar_->use, &QToolButton::clicked, this, [this] {
        useGuide(guides_.value(guideBar_->items->currentIndex()));
    });
    const auto derive = [this](SnapKind kind) {
        auto guide = guides_.value(guideBar_->items->currentIndex());
        if (guide.snap != SnapKind::SurfacePoint) return;
        guide.snap = kind;
        addGuide(guide);
    };
    connect(guideBar_->plane, &QToolButton::clicked, this, [derive] { derive(SnapKind::TangentPlane); });
    connect(guideBar_->normal, &QToolButton::clicked, this, [derive] { derive(SnapKind::NormalLine); });
    connect(guideBar_->current, &QCheckBox::toggled, this, &MeasurePanel::inputsChanged);
    connect(guideBar_->remove, &QToolButton::clicked, this, [this] {
        const int id = guideBar_->items->currentData().toInt();
        if (id) removeGuides(id);
    });
    connect(guideBar_->clear, &QToolButton::clicked, this, [this] { removeGuides(0); });
    updateGuideList();
}

void MeasurePanel::updateGuideList(int preferred) {
    auto* items = guideBar_->items;
    const QSignalBlocker block(items);
    const int oldRow = items->currentIndex();
    const int id = preferred ? preferred : items->currentData().toInt();
    items->clear();
    for (const auto& guide : std::as_const(guides_)) {
        const auto title = guideTag(guide) + "  " + (guide.snap == SnapKind::AxisLine
                                                        ? tr("轴线") : guideName(guide.snap));
        items->addItem(hidden_.contains(guide.node) ? title + tr("   已隐藏") : title, guide.guideId);
        items->setItemData(items->count()-1, path(guide.node).toHtmlEscaped(), Qt::ToolTipRole);
    }
    const int row = items->findData(id);
    if (!guides_.isEmpty()) items->setCurrentIndex(row >= 0 ? row : std::clamp(oldRow,0,items->count()-1));
    updateGuideActions();
}

void MeasurePanel::updateGuideActions() {
    const auto selected = guides_.value(guideBar_->items->currentIndex());
    const bool visible = selected.valid() && !hidden_.contains(selected.node);
    const bool point = visible && selected.snap == SnapKind::SurfacePoint;
    guideBar_->items->setEnabled(!guides_.isEmpty());
    guideBar_->items->setToolTip(!selected.valid() ? tr("请先选择新建工具，在模型上添加辅助几何")
        : !visible ? tr("请先在结构树恢复关联零件的显示") : path(selected.node).toHtmlEscaped());
    guideBar_->use->setEnabled(visible);
    guideBar_->plane->setEnabled(point);
    guideBar_->normal->setEnabled(point);
    guideBar_->remove->setEnabled(selected.valid());
    guideBar_->clear->setEnabled(!guides_.isEmpty());
}

QVector<Entity> MeasurePanel::visibleGuides() const {
    QVector<Entity> visible;
    if (!active_ || clipped_) return visible;
    for (const auto& guide : guides_) {
        const bool input = guide.guideId==first_.guideId || guide.guideId==second_.guideId;
        if (hidden_.contains(guide.node) || (guideBar_->current->isChecked() && !input)) continue;
        if (isGuide(building_) && (!input || result_.ok())) continue;
        visible.append(guide);
    }
    return visible;
}

void MeasurePanel::addGuide(Entity guide) {
    if (!active_ || clipped_ || !document_ || hidden_.contains(guide.node)) return;
    const auto error = validateGuide(*document_,guide);
    if (!error.isEmpty()) { emit hint(error); return; }
    // Replacing A by a plane or normal through A should prompt for the
    // other point, not immediately measure A against itself and return zero.
    if (guide.guideId && guide.guideId == first_.guideId && !second_.valid()) first_ = {};
    guide.guideId = nextGuideId_++;
    guides_.append(guide);
    updateGuideList(guide.guideId);
    useGuide(guide);
}

void MeasurePanel::removeGuides(int id) {
    const auto removing = [id](const Entity& e) { return e.guideId && (!id || e.guideId==id); };
    guides_.removeIf(removing);
    updateGuideList();
    building_ = SnapKind::Original;
    if (removing(first_) || removing(second_)) clear();
    else refresh();
}

void MeasurePanel::useGuide(Entity guide) {
    if (!active_ || clipped_ || !document_ || hidden_.contains(guide.node)
        || guide.generation!=document_->generation) return;
    building_ = SnapKind::Original;
    // Creating a reference can start the measurement in reverse order.
    // Preserve a point already picked before requesting a tangent or axis.
    const auto previous = first_.valid() && !second_.valid() ? first_ : Entity{};
    auto next = mode();
    if (isGuideLine(guide.snap)) next = Mode::PointLine;
    else if (guide.snap==SnapKind::TangentPlane) {
        if (next!=Mode::PlaneAngle)
            next = previous.snap==SnapKind::TangentPlane ? Mode::PlaneAngle : Mode::PointPlane;
    } else if (!pointProjection(next) || previous.isPoint()) next = Mode::VertexDistance;
    mode_->setCurrentIndex(mode_->findData(int(next)));
    first_ = second_ = {};
    result_ = {};
    if (previous.valid()) {
        const bool pair = next==Mode::VertexDistance ? previous.isPoint() && guide.isPoint()
            : pointProjection(next) ? previous.isPoint()!=guide.isPoint() &&
                (previous.isPoint() || (next==Mode::PointLine && isGuideLine(previous.snap)) ||
                 (next==Mode::PointPlane && previous.snap==SnapKind::TangentPlane))
            : inputType(previous)==TopAbs_FACE && !previous.isPoint();
        if (pair) first_ = previous;
    }
    if (first_.valid()) acceptPick(guide);
    else {
        first_ = guide;
        refresh();
    }
}

void MeasurePanel::acceptPick(const Entity& entity) {
    if (!active_ || !document_) return;
    if (clipped_) {
        emit hint(tr("剖切期间已暂停拾取，请关闭剖切后继续。"));
        return;
    }
    if (isGuide(building_)) {
        if (entity.snap!=building_ || hidden_.contains(entity.node)) {
            emit hint(tr("请在可见的原始几何上添加辅助对象。"));
            return;
        }
        return addGuide(entity);
    }
    if (result_.ok()) first_ = second_ = {};
    if (entity.generation != document_->generation || hidden_.contains(entity.node))
        return reject(tr("选择已失效，请重新选择可见对象。"));
    if (mode() == Mode::Bounds) {
        const auto error = validateInput(*document_, mode(), entity, false);
        if (!error.isEmpty()) return reject(error);
        if (!selection_.contains(entity.node)) selection_ = {entity.node};
        return updateBounds();
    }
    const auto kind = inputType(entity);
    if (kind == TopAbs_VERTEX && pickType() == TopAbs_VERTEX && !isGuide(entity.snap)
        && pointSource()!=SnapKind::Auto &&
        (entity.isMidpoint() ? SnapKind::Original : entity.snap) != pointSource())
        return reject(tr("当前取点方式为%1，请重新选取。").arg(snap_->currentText()));
    // A tree selection may wrap a solid. The service rejects ambiguous compounds.
    const bool wrapped = pickType() == TopAbs_SOLID && (kind == TopAbs_COMPSOLID || kind == TopAbs_COMPOUND);
    const bool diameter = mode() == Mode::Diameter && (kind == TopAbs_EDGE || kind == TopAbs_FACE);
    if (kind != pickType() && !wrapped && !diameter)
        return reject(tr("请在模型上选取%1。").arg(pickName()));
    const bool single = singleInput(mode());
    if (!single && first_.node < 0) {
        const auto error = validateInput(*document_, mode(), entity, false);
        if (!error.isEmpty()) return reject(error);
        first_ = entity;
        result_ = {};
    } else {
        QElapsedTimer timer;
        timer.start();
        auto measured = single ? measure(*document_, mode(), entity)
                               : measure(*document_, mode(), first_, entity);
        if (!measured.ok()) return reject(measured.error);
        if (!firstExactNs_ && (!document_->meshOnly() || document_->hasSldprtIndex())) firstExactNs_ = timer.nsecsElapsed();
        if (single) first_ = entity;
        else second_ = entity;
        result_ = std::move(measured);
    }
    refresh();
}

void MeasurePanel::setSelection(const QSet<int>& nodes) {
    if (clipped_) return;
    const auto selected = nodes - hidden_;
    // Selecting the same leaf can start the next round after a pin or Escape.
    if (selected == selection_ && (mode() != Mode::Bounds || result_.ok())) return;
    selection_ = selected;
    updateBounds();
}

void MeasurePanel::onHidden(const QSet<int>& hidden) {
    if (hidden == hidden_) return;
    hidden_ = hidden;
    if (!guides_.isEmpty()) updateGuideList();
    if (active_ && !guides_.isEmpty()) emit inputsChanged();
    if (!pins_.isEmpty()) refreshPins();
    if (hidden.contains(first_.node) || hidden.contains(second_.node)) {
        clear();
        emit hint(tr("测量对象已隐藏，请重新选择。"));
    }
    if (selection_.intersects(hidden) || displayEstimate()) {
        selection_.subtract(hidden);
        if (clipped_ && mode() == Mode::Bounds) clear();
        else updateBounds();
    }
}

bool MeasurePanel::displayEstimate() const {
    return document_ && !document_->complete && scope_->currentIndex() == 1;
}

QSet<int> MeasurePanel::boundsLeaves() const {
    QSet<int> nodes;
    const bool displayed = displayEstimate();
    const bool all = (!displayed && scope_->currentIndex() == 1) || selection_.isEmpty();
    auto selected = selection_;
    for (int i = 0; i < document_->nodes.size(); ++i) {
        const auto& node = document_->nodes[i];
        if (displayed && hidden_.contains(i)) continue;
        if (!all && !selected.contains(i) && !selected.contains(node.parent)) continue;
        if (node.shape.IsNull()) selected.insert(i);
        else nodes.insert(i);
    }
    return nodes;
}

void MeasurePanel::updateBounds() {
    if (!active_ || clipped_ || !document_ || mode() != Mode::Bounds) return;
    QElapsedTimer timer;
    timer.start();
    if (displayEstimate()) {
        result_ = estimateDisplayBounds(*document_, boundsLeaves());
    } else {
        const auto scope = scope_->currentIndex() == 0 ? selection_ : QSet<int>{};
        if (lastExactBounds_ && lastExactBounds_->first == scope) {
            result_ = lastExactBounds_->second;
        } else {
            result_ = measureBounds(*document_, scope);
            if (result_.ok() && !document_->meshOnly()) {
                if (!firstExactNs_) firstExactNs_ = timer.nsecsElapsed();
                if (document_->sourceFormat == "X_T") lastExactBounds_.emplace(scope,result_);
            }
        }
    }
    refresh();
}

void MeasurePanel::pinCurrent() {
    if (!document_ || !result_.ok() || result_.generation != document_->generation) return;
    QSet<int> nodes;
    if (mode() == Mode::Bounds) {
        // Retain the contributing leaves even for a whole-model or subtree box.
        nodes = boundsLeaves();
    } else {
        nodes.insert(first_.node);
        if (second_.node >= 0) nodes.insert(second_.node);
    }
    pins_.append(Pinned{nextId_++, result_, std::move(nodes), {}, true});
    auto* item = new QListWidgetItem(pinList_);
    item->setData(Qt::UserRole, objects_->text());
    item->setData(Qt::UserRole + 1, reverseFoot());
    clear();
    refreshPins();
    pinList_->setCurrentItem(item);
    pinList_->scrollToItem(item);
}

void MeasurePanel::clearPins() {
    if (pins_.isEmpty()) return;
    pins_.clear();
    pinList_->clear();
    refreshPins();
}

void MeasurePanel::refreshPins() {
    for (int i = 0; i < pins_.size(); ++i) {
        auto& pin = pins_[i];
        pin.visible = !hidden_.intersects(pin.nodes);
        const auto id = "#" + QString::number(pin.id) + "  ";
        const auto value = mainValue(pin.result);
        const bool local = document_->recovery && pin.result.category != "display_approx";
        // OCCT's default annotation font may lack Chinese and degree symbols.
        pin.label = id + (local ? "Local  " : "") + (document_->hasSldprtIndex() ? annotationPrefix(pin.result) : QString{}) +
                    QString(value).replace("°", " deg").replace(" × ", "x").replace("≈", "~");
        pin.axisLabels = components(pin.result);
        auto* item = pinList_->item(i);
        const auto title = mode_->itemText(mode_->findData(int(pin.result.mode)));
        QString text = id + (local ? tr("局部测量 · ") : QString{}) + title + "   " + value;
        if (!pin.visible) text += tr("\n关联零件已隐藏，标注暂停显示");
        item->setText(text);
        const auto info = text + "\n" + details(pin.result, item->data(Qt::UserRole + 1).toBool())
            + "\n" + item->data(Qt::UserRole).toString();
        item->setToolTip("<p>" + info.toHtmlEscaped().replace("\n", "<br>") + "</p>");
    }
    review_->setText(pins_.isEmpty() ? tr("详情与标注") : tr("详情与标注 (%1)").arg(pins_.size()));
    review_->setMinimumWidth(review_->sizeHint().width() + 14);
    pinGroup_->setVisible(!pins_.isEmpty());
    if (pins_.isEmpty()) review_->menu()->close();
    emit pinsChanged();
    emit annotationsChanged();
}

void MeasurePanel::refresh() {
    guideTool_->setEnabled(!clipped_ && document_ && document_->canMeasure() && !document_->meshOnly());
    guideTool_->setText(guides_.isEmpty() ? tr("辅助几何") : tr("辅助几何 (%1)").arg(guides_.size()));
    guideBar_->setEnabled(guideTool_->isEnabled());
    guideBar_->cancel->setEnabled(isGuide(building_));
    for (const auto& [kind, button] : std::as_const(guideBar_->builders)) {
        const QSignalBlocker block(button);
        button->setChecked(building_ == kind);
    }
    snap_->setEnabled(!clipped_ && pickType() == TopAbs_VERTEX);
    const auto next = std::tuple{pickType(), pointSource(), faceSource()};
    if (active_ && !clipped_ && requested_ != next) {
        requested_ = next;
        emit pickTypeRequested(pickType());
    }
    render();
    emit inputsChanged();
    emit annotationsChanged();
}

QString MeasurePanel::path(int node) const {
    QStringList names;
    for (int i = node; i >= 0; i = document_->nodes.at(i).parent)
        names.prepend(document_->nodes[i].name);
    return names.join(" / ") + tr("  #%1").arg(node + 1);
}

QString MeasurePanel::number(double value) const {
    auto text = QString::number(value, 'f', precision_->value());
    if (text.toDouble() == 0) return QString::number(0., 'f', precision_->value());
    return text;
}

QString MeasurePanel::mainValue(const Measurement& m) const {
    if (!m.ok()) return {};
    if (m.mode == Mode::Bounds) {
        const auto& b = m.bounds;
        const auto value = tr("%1 × %2 × %3 mm").arg(number(b.span(0)), number(b.span(1)), number(b.span(2)));
        return m.category.endsWith("_approx") ? "≈ " + value : value;
    }
    return number(m.value) + (m.angular() ? "°" : " mm");
}

std::array<QString, 3> MeasurePanel::components(const Measurement& m) const {
    // Display lengths along each axis. Keep signed world coordinates and B - A
    // in Measurement so exchanging anchors still moves the projection lines.
    if (!m.ok() || (m.mode != Mode::VertexDistance && m.mode != Mode::CenterDistance
                    && m.mode != Mode::Minimum && !pointProjection(m.mode)))
        return {};
    return {tr("ΔX  %1 mm").arg(number(std::abs(m.delta[0]))),
            tr("ΔY  %1 mm").arg(number(std::abs(m.delta[1]))),
            tr("ΔZ  %1 mm").arg(number(std::abs(m.delta[2])))};
}

QVector<Pinned> MeasurePanel::annotations() const {
    auto shown = pins_;
    if (active_ && !isGuide(building_) && document_ && result_.ok() && result_.generation == document_->generation) {
        const auto prefix = annotationPrefix(result_);
        const auto local = document_->recovery && result_.category != "display_approx" ? QStringLiteral("Local  ") : QString{};
        const auto label = local + prefix + mainValue(result_).replace("°", " deg").replace(" × ", "x").replace("≈", "~");
        shown.prepend(Pinned{0, result_, {}, label, true, components(result_)});
    }
    return shown;
}

bool MeasurePanel::reverseFoot() const {
    return pointProjection(mode()) && first_.valid() && !first_.isPoint();
}

QString MeasurePanel::extraValue(const Measurement& m) const {
    if (m.mode == Mode::SurfaceInfo) {
        if (m.angular()) return tr("圆锥半角 %1°    顶角 %2°").arg(number(m.semiAngle),number(2.*m.semiAngle));
        if (std::isfinite(m.majorRadius)) return tr("小半径 %1 mm    主半径 %2 mm").arg(number(m.radius),number(m.majorRadius));
        return tr("R %1 mm    Ø %2 mm").arg(number(m.radius),number(2.*m.radius));
    }
    if (m.mode == Mode::ArcLength)
        return tr("R %1 mm    圆心角 %2°").arg(number(m.radius),number(m.sweep));
    QStringList circles;
    const auto add = [&](QString letter, double diameter) {
        if (std::isfinite(diameter))
            circles << tr("%1 Ø%2  R%3 mm").arg(letter,number(diameter),number(.5*diameter));
    };
    add("A",m.diameterA);
    add("B",m.diameterB);
    return circles.join("    ");
}

QString MeasurePanel::details(const Measurement& m, bool reverseFoot) const {
    if (!m.ok()) return {};
    const auto point = [&](const gp_Pnt& p) {
        return tr("(%1, %2, %3) mm").arg(number(p.X()), number(p.Y()), number(p.Z()));
    };
    QStringList lines;
    const auto extra = extraValue(m);
    if (!extra.isEmpty()) lines << extra;
    for (const auto& label : components(m))
        if (!label.isEmpty()) lines << label;
    if (pointProjection(m.mode)) {
        lines << tr("测量点   %1").arg(point(reverseFoot ? m.b : m.a))
              << tr("垂足   %1").arg(point(reverseFoot ? m.a : m.b));
    } else if (m.mode == Mode::VertexDistance || m.mode == Mode::CenterDistance) {
        lines << tr("A   %1\nB   %2").arg(point(m.a), point(m.b));
    } else if (m.mode == Mode::Bounds) {
        lines << tr("最小点   %1\n最大点   %2").arg(point(m.a), point(m.b));
    } else if (m.mode == Mode::Minimum || m.mode == Mode::AxisDistance) {
        lines << tr("见证点 A   %1\n见证点 B   %2").arg(point(m.a), point(m.b));
    }
    const auto source = m.category == "analytic" ? tr("解析几何")
                      : m.category == "display_approx" ? tr("显示估算")
                      : m.category == "mesh_approx" ? tr("网格近似") : tr("B-Rep 计算");
    lines << m.note << document_->sourceFormat + "  ·  " + source;
    return lines.join('\n');
}

QString MeasurePanel::resultText() const {
    if (!result_.ok()) return {};
    return mode_->currentText() + "   " + mainValue(result_) + "\n"
        + details(result_, reverseFoot()) + "\n" + objects_->text();
}

void MeasurePanel::render() {
    const bool building = isGuide(building_);
    back_->setVisible(mode() != Mode::Bounds || building);
    swap_->setVisible(mode() != Mode::Bounds && !singleInput(mode()));
    back_->setEnabled(!clipped_ && (first_.node >= 0 || building));
    swap_->setEnabled(!clipped_ && !building && second_.node >= 0 && result_.ok());
    pin_->setEnabled(result_.ok() && !building);
    copy_->setEnabled(result_.ok() && !building);
    QStringList objects;
    QString prompt;
    if (mode() == Mode::Bounds) {
        const bool all = (!displayEstimate() && scope_->currentIndex() == 1) || selection_.isEmpty();
        prompt = all && displayEstimate() ? tr("全部可见零件，忽略缺面")
            : all && document_ && !document_->complete ? tr("点击视口或左树，%1 加选").arg(multiSelectKey)
            : all ? tr("整份模型，包含隐藏件") : tr("所选 %1 件").arg(selection_.size());
        if (!all && selection_.size() == 1 && result_.ok()) objects << path(*selection_.begin());
        else objects << prompt;
        prompt = displayEstimate() ? tr("显示估算 · X × Y × Z · 忽略缺面")
               : cadMode_ ? tr("网格近似 · X × Y × Z") : tr("世界轴 X × Y × Z");
    } else {
        auto describe = [&](const QString& prefix, const Entity& e) {
            if (e.node < 0) return;
            const auto name = isGuide(e.snap) ? guideTag(e)+" "+guideName(e.snap)
                : e.isMidpoint() ? tr("线段中点")
                : e.snap == SnapKind::CircleCenter ? tr("圆心")
                : e.snap == SnapKind::Extremum ? tr("曲线极点") : shapeName(e.shape.ShapeType());
            objects << prefix + name + "   " + path(e.node);
        };
        describe("A   ", first_);
        describe("B   ", second_);
        prompt = singleInput(mode()) ? tr("选取%1").arg(pickName())
                                     : tr("选取 %1 · %2").arg(first_.node < 0 ? "A" : "B", pickName());
        if (first_.valid() && !result_.ok()) {
            if (first_.snap==SnapKind::CircleCenter) {
                if (const auto r = circleRadius(first_.shape))
                    prompt = tr("A Ø%1  R%2 mm    ").arg(number(2. * *r),number(*r)) + prompt;
            } else if (isGuide(first_.snap)) prompt = guideTag(first_)+" "+guideName(first_.snap)+"    "+prompt;
        }
        if (result_.ok()) {
            const auto extra = extraValue(result_);
            prompt = extra.isEmpty() ? result_.note : extra;
            if (!extra.isEmpty() && (!document_->complete || mode()==Mode::SurfaceInfo || mode()==Mode::ArcLength))
                prompt += "    " + result_.note;
        }
    }
    if (building) {
        prompt = building_ == SnapKind::TangentLine ? tr("点曲边 · 靠近极点自动吸附")
            : building_ == SnapKind::AxisLine ? tr("点圆柱面或圆锥面")
            : tr("移动预览，单击取曲面接触点 · Esc 取消");
    }
    if (document_ && !document_->complete && document_->canMeasure() && !result_.ok())
        prompt += tr("    局部测量 · 仅限有效几何");
    if (clipped_) prompt = tr("剖切期间已暂停拾取，请关闭剖切后继续。");
    step_->setText(result_.error.isEmpty() ? prompt : result_.error + "    " + prompt);
    step_->setToolTip(step_->text());
    objects_->setText(objects.join('\n'));
    objects_->setToolTip(objects_->text().toHtmlEscaped());
    objects_->setVisible(!objects.isEmpty());
    value_->compact = mainValue(result_);
    const auto title = building ? tr("添加%1").arg(guideName(building_))
        : mode_->currentText();
    if (building) value_->compact.clear();
    value_->setText(title + (result_.ok() && !building ? "    " + value_->compact : QString()));
    value_->setMinimumWidth(std::min(value_->fontMetrics().horizontalAdvance(value_->text()), 190));
    step_->setMinimumWidth(result_.ok() && !building ? 0 : 84);
    value_->setToolTip(value_->text());
    summary_->setText(value_->text() + (result_.ok() ? QString() : "\n" + step_->text()));
    details_->setText(details(result_, reverseFoot()));
    details_->setVisible(result_.ok());
}

} // namespace rcv
