#include "app/ClipPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <numeric>

namespace rcv {
ClipPanel::ClipPanel(QWidget* parent) : QDockWidget(tr("剖切"),parent) {
    setObjectName("clipDock");
    setAllowedAreas(Qt::RightDockWidgetArea);
    setFeatures(QDockWidget::DockWidgetClosable);
    auto* panel = new QWidget;
    auto* layout = new QGridLayout(panel);
    plane_ = new QComboBox;
    plane_->setObjectName("clipPlane");
    plane_->addItem("XY",2);
    plane_->addItem("YZ",0);
    plane_->addItem("XZ",1);
    position_ = new QDoubleSpinBox;
    position_->setObjectName("clipPosition");
    position_->setDecimals(4);
    position_->setSuffix(" mm");
    position_->setKeyboardTracking(false);
    slider_ = new QSlider(Qt::Horizontal);
    slider_->setObjectName("clipSlider");
    slider_->setRange(0,1000);
    flip_ = new QCheckBox(tr("翻转"));
    flip_->setObjectName("clipFlip");
    auto* resetButton = new QPushButton(tr("重置到中点"));
    resetButton->setObjectName("clipReset");
    side_ = new QLabel;
    auto* hint = new QLabel(tr("剖切时暂停拾取，以免选中已裁掉的几何。按 S 关闭剖切后可继续测量。"));
    hint->setWordWrap(true);
    layout->addWidget(plane_,0,0);
    layout->addWidget(position_,0,1);
    layout->addWidget(slider_,1,0,1,2);
    layout->addWidget(flip_,2,0);
    layout->addWidget(resetButton,2,1);
    layout->addWidget(side_,3,0,1,2);
    layout->addWidget(hint,4,0,1,2);
    layout->setRowStretch(5,1);
    setWidget(panel);
    connect(resetButton,&QPushButton::clicked,this,&ClipPanel::reset);
    connect(plane_,&QComboBox::currentIndexChanged,this,&ClipPanel::reset);
    connect(flip_,&QCheckBox::toggled,this,&ClipPanel::apply);
    connect(position_,&QDoubleSpinBox::valueChanged,this,&ClipPanel::apply);
    connect(slider_,&QSlider::valueChanged,this,[this](int step){
        const int a = axis();
        position_->setValue(std::lerp(bounds_.min[a],bounds_.max[a],step / 1000.));
    });
    connect(this,&QDockWidget::visibilityChanged,this,[this]{
        if (!window()->isMinimized()) apply();
    });
}

int ClipPanel::axis() const { return plane_->currentData().toInt(); }
void ClipPanel::setBounds(const Bounds& bounds) {
    hide();
    bounds_ = bounds;
    const QSignalBlocker guard(plane_);
    plane_->setCurrentIndex(0);
    reset();
}
void ClipPanel::reset() {
    const QSignalBlocker pos(position_), dir(flip_);
    const auto i = axis();
    const double lo = bounds_.min[i], hi = bounds_.max[i];
    position_->setRange(lo,hi);
    position_->setValue(std::midpoint(lo,hi));
    position_->setSingleStep(std::max(.0001,(hi-lo) / 100.));
    flip_->setChecked(false);
    apply();
}
void ClipPanel::apply() {
    const int a = axis();
    const double p = position_->value();
    const bool flipped = flip_->isChecked();
    const QSignalBlocker guard(slider_);
    const auto span = bounds_.span(a);
    slider_->setEnabled(span > 0.);
    slider_->setValue(span > 0. ? qRound((p-bounds_.min[a])/span * 1000.) : 500);
    side_->setText(tr("保留 %1 %2 %3 mm 一侧").arg(QStringLiteral("XYZ").at(a))
        .arg(flipped ? "≤" : "≥").arg(p,0,'f',4));
    emit planeChanged(isVisible() ? a : -1,p,flipped);
}
}
