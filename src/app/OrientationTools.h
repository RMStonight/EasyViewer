#pragma once

#include "view/Viewport.h"
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QHBoxLayout>
#include <QIconEngine>
#include <QMenu>
#include <QPainter>
#include <QResizeEvent>
#include <QToolButton>
#include <algorithm>
#include <array>
#include <cmath>

namespace rcv {

// Draw with the current palette, including when a menu requests a different
// icon size or the window moves between screens with different pixel ratios.
class OrientationIcon final : public QIconEngine {
public:
    explicit OrientationIcon(Orientation direction) : direction_(direction) {}
    QIconEngine* clone() const override { return new OrientationIcon(direction_); }

    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
        QPixmap result(size * scale);
        result.setDevicePixelRatio(scale);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        paint(&painter, QRect(QPoint(), size), mode, state);
        painter.end();
        return result;
    }

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State) override {
        const auto palette = QApplication::palette();
        const bool dark = palette.window().color().lightnessF() < .5;
        auto ink = palette.color(mode == QIcon::Selected ? QPalette::HighlightedText : QPalette::ButtonText);
        ink.setAlpha(185);
        const QColor x(dark ? "#ff8980" : "#e75b50");
        const QColor y(dark ? "#64dba1" : "#16ad72");
        const QColor z(dark ? "#71baff" : "#398cec");
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        if (mode == QIcon::Disabled) painter->setOpacity(.4);
        const qreal side = std::min(rect.width(), rect.height());
        painter->translate(rect.x() + (rect.width()-side)*.5, rect.y() + (rect.height()-side)*.5);
        painter->scale(side/24., side/24.);
        const QPen edge(ink, 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter->setPen(edge);
        if (direction_ == Orientation::Iso) {
            const QPointF t(12,1.5), l(2.7,6.75), r(21.3,6.75), m(12,12);
            const QPointF bl(2.7,17.25), br(21.3,17.25), b(12,22.5);
            painter->setBrush(y);
            painter->drawPolygon(QPolygonF{l,t,r,m});
            painter->setBrush(z);
            painter->drawPolygon(QPolygonF{l,m,b,bl});
            painter->setBrush(x);
            painter->drawPolygon(QPolygonF{r,m,b,br});
        } else {
            // Keep one fixed oblique view. Dashed edges reveal a selected
            // rear, left or bottom face through the transparent front faces.
            const QPointF a(2,8.5), b(15.5,8.5), c(15.5,22), d(2,22);
            const QPointF e(8.5,2), f(22,2), g(22,15.5), h(8.5,15.5);
            QPolygonF face, hidden;
            QColor accent;
            switch (direction_) {
            case Orientation::Front:  face = {a,b,c,d}; accent = z; break;
            case Orientation::Back:   face = {e,f,g,h}; accent = z; hidden = {e,h,g}; break;
            case Orientation::Left:   face = {a,e,h,d}; accent = x; hidden = {e,h,d}; break;
            case Orientation::Right:  face = {b,f,g,c}; accent = x; break;
            case Orientation::Top:    face = {a,e,f,b}; accent = y; break;
            case Orientation::Bottom: face = {d,c,g,h}; accent = y; hidden = {d,h,g}; break;
            case Orientation::Iso:    break;
            }
            painter->setPen(Qt::NoPen);
            painter->setBrush(accent);
            painter->drawPolygon(face);
            painter->setBrush(Qt::NoBrush);
            if (!hidden.isEmpty()) {
                painter->setPen(QPen(ink, 1.2, Qt::DashLine));
                painter->drawPolyline(hidden);
            }
            painter->setPen(edge);
            painter->drawPolygon(QPolygonF{a,e,f,g,c,d});
            painter->drawPolyline(QPolygonF{a,b,c});
            painter->drawLine(b,f);
        }
        painter->restore();
    }
private:
    Orientation direction_;
};

class OrientationTools final : public QWidget {
public:
    OrientationTools(QMenu* menu, Viewport* viewport, QWidget* parent)
        : QWidget(parent), popup_(new QToolButton(this)) {
        setObjectName("orientationTools");
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        menu->setObjectName("orientationMenu");
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(0,0,0,0);
        row->setSpacing(2);
        row->setSizeConstraint(QLayout::SetNoConstraint);
        auto* group = new QActionGroup(menu);
        struct View { Orientation direction; const char* name; QString title, axis; };
        const std::array<View,7> views{{
            {Orientation::Front,  "Front",  tr("前视"), "+Z"},
            {Orientation::Back,   "Back",   tr("后视"), "−Z"},
            {Orientation::Left,   "Left",   tr("左视"), "−X"},
            {Orientation::Right,  "Right",  tr("右视"), "+X"},
            {Orientation::Top,    "Top",    tr("俯视"), "+Y"},
            {Orientation::Bottom, "Bottom", tr("底视"), "−Y"},
            {Orientation::Iso,    "Iso",    tr("等轴测"), "+X +Y +Z"}
        }};
        for (int i = 0; i < int(views.size()); ++i) {
            const auto& [direction, name, title, axis] = views[i];
            auto* action = menu->addAction(QIcon(new OrientationIcon(direction)), title + "  " + axis,
                QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_1 + i)), viewport,
                [viewport, direction]{ viewport->setOrientation(direction); });
            action->setObjectName("orientation" + QString::fromLatin1(name));
            action->setIconText(title);
            action->setIconVisibleInMenu(true);
            action->setCheckable(true);
            group->addAction(action);
            action->setData(int(direction));
            action->setToolTip(tr("%1 · 从 %2 看向模型  %3").arg(title, axis,
                action->shortcut().toString(QKeySequence::NativeText)));
            action->setStatusTip(action->toolTip());
            auto* button = buttons_[i] = new QToolButton(this);
            button->setObjectName(action->objectName() + "Button");
            button->setDefaultAction(action);
            button->setAccessibleName(action->text());
            button->setAutoRaise(true);
            button->setIconSize({22,22});
            row->addWidget(button);
        }
        popup_->setObjectName("orientationPopup");
        popup_->setPopupMode(QToolButton::InstantPopup);
        popup_->setMenu(menu);
        popup_->setText(tr("视图方向"));
        popup_->setToolTip(tr("选择标准视图"));
        popup_->setAutoRaise(true);
        popup_->setIcon(buttons_.back()->icon());
        popup_->setIconSize({22,22});
        popup_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        row->addWidget(popup_);
        measureButtons();
        connect(viewport, &Viewport::frameDrawn, this, [this, viewport] {
            const auto camera = viewport->camera();
            for (auto* button : buttons_) {
                auto* action = button->defaultAction();
                const auto target = frame(Orientation(action->data().toInt()));
                bool aligned = true;
                for (int i = 0; i < 3; ++i)
                    aligned &= std::abs(camera.eye[i]-target.eye[i]) < 1e-6 &&
                               std::abs(camera.up[i]-target.up[i]) < 1e-6;
                action->setChecked(aligned);
            }
        });
    }

    QSize sizeHint() const override { return full_; }
    QSize minimumSizeHint() const override { return popup_->sizeHint(); }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        adapt(event->size().width());
    }
    void changeEvent(QEvent* event) override {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
            measureButtons();
    }

private:
    void measureButtons() {
        iconsWidth_ = layout()->spacing() * (int(buttons_.size()) - 1);
        full_ = {iconsWidth_, popup_->sizeHint().height()};
        for (auto* button : buttons_) {
            button->setToolButtonStyle(Qt::ToolButtonIconOnly);
            iconsWidth_ += button->sizeHint().width();
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            full_.rwidth() += button->sizeHint().width();
            full_.rheight() = std::max(full_.height(), button->sizeHint().height());
        }
        adapt(width());
        updateGeometry();
    }
    void adapt(int width) {
        // Keep size hints independent of the current display mode so the
        // toolbar can grow back to full captions after shrinking.
        const bool collapsed = width < iconsWidth_;
        popup_->setVisible(collapsed);
        for (auto* button : buttons_) {
            button->setVisible(!collapsed);
            button->setToolButtonStyle(width >= full_.width()
                ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
        }
        // The resize pass laid out the previous controls. Give the new ones
        // their full geometry before the toolbar can paint this frame.
        layout()->activate();
    }

    std::array<QToolButton*,7> buttons_{};
    QToolButton* popup_;
    QSize full_;
    int iconsWidth_ = 0;
};
} // namespace rcv
