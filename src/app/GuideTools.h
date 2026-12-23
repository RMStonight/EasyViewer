#pragma once

#include "app/MeasureTools.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QResizeEvent>
#include <utility>

namespace rcv {

// A curved support in ink, a construction in the colour of its viewport marker.
class GuideIcon final : public ToolIcon {
public:
    explicit GuideIcon(SnapKind kind) : kind_(kind) {}
    QIconEngine* clone() const override { return new GuideIcon(kind_); }
    void paint(QPainter* p, const QRect& rect, QIcon::Mode mode, QIcon::State) override {
        const auto palette = QApplication::palette();
        const QColor accent(palette.window().color().lightnessF() < .5 ? "#c39fff" : "#7040bf");
        const QPen outline(palette.buttonText().color(), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        const QPen guide(accent, 2., Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (mode == QIcon::Disabled) p->setOpacity(.4);
        p->translate(rect.topLeft());
        p->scale(rect.width()/24.,rect.height()/24.);
        p->setPen(outline);
        if (kind_ == SnapKind::AxisLine) {
            p->drawEllipse(QRectF(5,5,14,5));
            p->drawLine(5,8,5,17);
            p->drawLine(19,8,19,17);
            p->drawArc(QRectF(5,14,14,6),180*16,180*16);
            p->setPen(guide);
            p->drawLine(12,2,12,6);
            p->drawLine(12,10,12,14);
            p->drawLine(12,18,12,22);
        } else {
            p->drawArc(QRectF(3,12,18,18),0,180*16);
            p->setPen(guide);
            if (kind_ == SnapKind::TangentPlane) {
                p->setBrush(QColor(accent.red(),accent.green(),accent.blue(),65));
                p->drawPolygon(QPolygonF{{2,15},{7,9},{22,9},{17,15}});
            } else if (kind_ == SnapKind::TangentLine) {
                p->drawLine(2,12,22,12);
            } else if (kind_ == SnapKind::NormalLine) {
                p->drawLine(12,2,12,12);
                p->drawPolyline(QPolygonF{{9,5},{12,2},{15,5}});
            }
            p->setBrush(accent);
            p->drawEllipse(QPointF(12,12),1.9,1.9);
        }
        p->restore();
    }
private:
    SnapKind kind_;
};

// Keep the palette docked so it cannot cover the model or grab mouse input.
// Wrap whole groups at their polished widths. Creating a guide, switching the
// selected object or cancelling must not shift the viewport under the pointer.
class GuideTools final : public QWidget {
public:
    GuideTools() {
        setObjectName("guideTools");
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
        auto* add = section();
        add->addWidget(new QLabel(tr("新建")));
        const auto create = [&](SnapKind kind, const QString& name, const QString& tip) {
            auto* b = button(add, "addGuide"+QString::number(int(kind)), name, tip);
            b->setIcon(QIcon(new GuideIcon(kind)));
            b->setIconSize({18,18});
            b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            b->setCheckable(true);
            builders.append({kind,b});
        };
        create(SnapKind::SurfacePoint,tr("曲面点"),tr("在面上取一个接触点，可用于测量或建立切平面、法线"));
        create(SnapKind::TangentPlane,tr("切平面"),tr("在曲面接触位置建立切平面"));
        create(SnapKind::NormalLine,tr("法线"),tr("在曲面接触位置建立法线"));
        create(SnapKind::TangentLine,tr("切线"),tr("点选曲边建立切线，靠近极点时自动吸附"));
        create(SnapKind::AxisLine,tr("轴线"),tr("点选圆柱面或圆锥面建立中心轴线"));
        cancel = button(add, "cancelGuide", tr("取消"), tr("取消本次添加，保留上次测量结果  Esc"));

        auto* reuse = section();
        reuse->addWidget(new QLabel(tr("已有")));
        items = new QComboBox;
        items->setObjectName("guideList");
        items->setAccessibleName(tr("已有辅助几何"));
        items->setPlaceholderText(tr("尚未添加"));
        items->setFixedWidth(fontMetrics().horizontalAdvance(tr("L99  曲面法线   已隐藏"))+34);
        reuse->addWidget(items);
        use = button(reuse, "useGuide", tr("用于测量"), tr("将选中的辅助几何用作测量对象"));
        plane = button(reuse, "guidePointPlane", tr("过点建切平面"), tr("用选中的曲面点建立切平面"));
        normal = button(reuse, "guidePointNormal", tr("过点建法线"), tr("用选中的曲面点建立法线"));

        auto* edit = section();
        current = new QCheckBox(tr("仅显示本次"));
        current->setObjectName("currentGuidesOnly");
        current->setToolTip(tr("仅显示本次测量用到的辅助几何"));
        edit->addWidget(current);
        edit->addSpacing(9);
        remove = button(edit, "deleteGuide", tr("删除所选"), tr("删除编号框中的辅助几何"));
        clear = button(edit, "clearGuides", tr("清空全部"), tr("清空此窗口的辅助几何，保留固定标注"));
    }

    QVector<std::pair<SnapKind,QToolButton*>> builders;
    QToolButton *cancel, *use, *plane, *normal, *remove, *clear;
    QComboBox* items;
    QCheckBox* current;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        auto separator = palette().windowText().color();
        separator.setAlpha(50);
        p.setPen(separator);
        for (auto* group : std::as_const(groups_)) {
            if (!group->x()) continue;
            const int x = group->x()-10;
            p.drawLine(x,group->y()+4,x,group->geometry().bottom()-4);
        }
    }

    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        int x = 0, y = 0, row = 0;
        for (auto* group : std::as_const(groups_)) {
            const auto size = group->sizeHint();
            if (x && x + size.width() > width()) {
                x = 0;
                y += row + 3;
                row = 0;
            }
            group->setGeometry(x,y,size.width(),size.height());
            x += size.width()+20;
            row = std::max(row,size.height());
        }
        if (minimumHeight() != y+row) setFixedHeight(y+row);
    }

private:
    QVector<QWidget*> groups_;
    QHBoxLayout* section() {
        auto* group = new QWidget(this);
        group->setStyleSheet(modeButtonStyle()+"QToolButton { padding: 3px 4px; }");
        groups_.append(group);
        auto* row = new QHBoxLayout(group);
        row->setContentsMargins(0,0,0,0);
        row->setSpacing(2);
        return row;
    }
    static QToolButton* button(QHBoxLayout* row, const QString& id, const QString& text, const QString& tip) {
        auto* result = new QToolButton;
        result->setObjectName(id);
        result->setText(text);
        result->setAccessibleName(text);
        result->setToolTip(tip);
        row->addWidget(result);
        return result;
    }
};

} // namespace rcv
