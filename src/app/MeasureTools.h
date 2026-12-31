#pragma once

#include "cad/Measure.h"
#include <QAction>
#include <QApplication>
#include <QIconEngine>
#include <QPainter>
#include <QToolButton>
#include <algorithm>
#include <optional>

namespace rcv {

// Qt::ControlModifier maps to Command on macOS.
#ifdef Q_OS_WIN
inline constexpr auto multiSelectKey = "Ctrl";
#else
inline constexpr auto multiSelectKey = "⌘";
#endif

// Keep the active mode legible on both the macOS toolbar and the dock.
inline QString modeButtonStyle() {
    return QStringLiteral(
        "QToolButton { border: 1px solid transparent; border-radius: 5px; padding: 3px 6px; }"
        "QToolButton:hover { background: rgba(90,155,222,32); }"
        "QToolButton:checked, QToolButton:pressed { background: rgba(49,147,242,48);"
        " border-color: rgba(49,147,242,180); }"
        "QToolButton:focus { border-color: palette(highlight); }");
}

// Some platform pixmaps start with undefined pixels. Always give the glyph
// a transparent backing at the device's actual scale.
class ToolIcon : public QIconEngine {
public:
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1.);
    }
    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
        QPixmap result(size * scale);
        result.setDevicePixelRatio(scale);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        paint(&painter, QRect(QPoint(), size), mode, state);
        painter.end();
        return result;
    }
};

class SelectionIcon final : public ToolIcon {
public:
    QIconEngine* clone() const override { return new SelectionIcon; }
    void paint(QPainter* p, const QRect& rect, QIcon::Mode, QIcon::State) override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->translate(rect.topLeft());
        p->scale(rect.width()/24., rect.height()/24.);
        p->setPen(QPen(QApplication::palette().buttonText().color(), 1.5, Qt::SolidLine,
                       Qt::RoundCap, Qt::RoundJoin));
        p->setBrush(QColor("#53a2f2"));
        p->drawPolygon(QPolygonF{{5,2},{20,13},{13,14},{16.5,21},{13,22.5},{9.5,15.5},{5,20}});
        p->restore();
    }
};

// Each glyph shows the reference geometry in ink and the measured span in
// orange. Paint at the requested device scale, including in the compact menu.
class MeasureIcon final : public ToolIcon {
public:
    explicit MeasureIcon(std::optional<MeasureMode> tool = {}) : tool_(tool) {}
    QIconEngine* clone() const override { return new MeasureIcon(tool_); }

    void paint(QPainter* p, const QRect& rect, QIcon::Mode mode, QIcon::State) override {
        const auto palette = QApplication::palette();
        const bool selected = mode == QIcon::Selected;
        const bool dark = selected || palette.window().color().lightnessF() < .5;
        const auto ink = palette.color(selected ? QPalette::HighlightedText : QPalette::ButtonText);
        const QColor accent(dark ? "#ffb554" : "#da590c");
        const QColor face(dark ? "#45779f" : "#bedefd");
        const QPen outline(ink, 1.45, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        const QPen measure(accent, 2., Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        const qreal side = std::min(rect.width(), rect.height());
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (mode == QIcon::Disabled) p->setOpacity(.4);
        p->translate(rect.x() + (rect.width()-side)*.5, rect.y() + (rect.height()-side)*.5);
        p->scale(side / 24., side / 24.);
        p->setPen(outline);
        p->setBrush(Qt::NoBrush);
        if (!tool_) {
            p->translate(12,12);
            p->rotate(-45);
            p->setBrush(QColor("#ffbc41"));
            p->setPen(QPen(QColor("#613910"), 1.35));
            p->drawRoundedRect(QRectF(-11.5,-5,23,10), 1.5, 1.5);
            for (int i = -3; i <= 3; ++i)
                p->drawLine(QPointF(i * 3., -4.5), QPointF(i * 3., i % 2 ? -2. : .5));
            p->restore();
            return;
        }

        const auto point = [&](int x, int y, qreal radius) {
            p->setBrush(accent);
            p->drawEllipse(QPointF(x,y), radius, radius);
        };
        const auto plane = [&](int y) {
            p->setBrush(face);
            p->drawPolygon(QPolygonF{{2.,y+3.},{7.,y-3.},{22.,y-3.},{17.,y+3.}});
        };
        switch (*tool_) {
        case MeasureMode::ArcLength:
            p->drawLine(12,19,3,10);
            p->drawLine(12,19,21,10);
            p->setPen(measure);
            p->drawArc(QRectF(-1,6,26,26),45*16,90*16);
            point(3,10,1.2);
            point(21,10,1.2);
            break;
        case MeasureMode::SurfaceInfo:
            p->setBrush(face);
            p->drawPolygon(QPolygonF{{8,4},{16,4},{21,18},{3,18}});
            p->drawEllipse(QRectF(3,15,18,6));
            p->drawEllipse(QRectF(8,2,8,4));
            p->setPen(measure);
            p->drawLine(12,18,21,18);
            point(12,18,1.);
            break;
        case MeasureMode::AxisDistance:
            p->drawLine(5,3,5,21);
            p->drawLine(19,3,19,21);
            p->setPen(measure);
            p->drawLine(5,12,19,12);
            p->drawPolyline(QPolygonF{{8,9},{5,12},{8,15}});
            p->drawPolyline(QPolygonF{{16,9},{19,12},{16,15}});
            break;
        case MeasureMode::Diameter:
            p->drawEllipse(QPointF(12,12),8,8);
            p->setPen(measure);
            p->drawLine(4,20,20,4);
            break;
        case MeasureMode::CenterDistance:
            p->drawEllipse(QPointF(6,15),4,4);
            p->drawEllipse(QPointF(18,9),4,4);
            p->setPen(measure);
            p->drawLine(6,15,18,9);
            point(6,15,1.);
            point(18,9,1.);
            break;
        case MeasureMode::PlaneDistance:
            plane(6);
            plane(18);
            p->setPen(measure);
            p->drawLine(12,6,12,18);
            point(12,6,.75);
            point(12,18,.75);
            break;
        case MeasureMode::VertexDistance:
            p->setPen(measure);
            p->drawLine(4,19,20,5);
            p->setPen(outline);
            point(4,19,2.5);
            point(20,5,2.5);
            break;
        case MeasureMode::EdgeLength:
            p->drawPolyline(QPolygonF{{3,10},{3,19},{21,19},{21,10}});
            p->setPen(measure);
            p->drawLine(3,10,21,10);
            p->drawLine(3,6,3,12);
            p->drawLine(21,6,21,12);
            break;
        case MeasureMode::PointPlane:
            plane(18);
            p->setPen(measure);
            p->drawPolyline(QPolygonF{{12,4},{12,18},{16,18},{16,14},{12,14}});
            p->setPen(outline);
            point(12,4,2.25);
            break;
        case MeasureMode::PointLine:
            p->drawLine(2,18,22,18);
            p->setPen(measure);
            p->drawPolyline(QPolygonF{{10,4},{10,18},{14,18},{14,14},{10,14}});
            p->setPen(outline);
            point(10,4,2.25);
            break;
        case MeasureMode::PlaneAngle:
            p->drawPolyline(QPolygonF{{16,3},{3,20},{22,20}});
            p->setPen(measure);
            p->drawArc(QRectF(-8,9,22,22), 0, 53*16);
            break;
        case MeasureMode::Bounds:
            p->setBrush(face);
            p->drawPolygon(QPolygonF{{3,8},{9,3},{21,3},{21,16},{15,21},{3,21}});
            p->drawPolyline(QPolygonF{{3,8},{15,8},{21,3}});
            p->drawLine(15,8,15,21);
            p->setPen(measure);
            p->drawPolyline(QPolygonF{{3,8},{3,21},{15,21},{21,16}});
            break;
        case MeasureMode::Minimum:
            p->setBrush(face);
            p->drawPolygon(QPolygonF{{2,4},{8,10},{8,20},{2,20}});
            p->drawPolygon(QPolygonF{{22,4},{16,4},{16,14},{22,20}});
            p->setPen(measure);
            p->drawLine(8,12,16,12);
            point(8,12,.75);
            point(16,12,.75);
            break;
        default: break;
        }
        p->restore();
    }
private:
    std::optional<MeasureMode> tool_;
};

inline constexpr QSize modelToolIconSize{22,22};

inline QToolButton* createModeButton(QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setStyleSheet(modeButtonStyle());
    button->setAutoRaise(true);
    button->setIconSize(modelToolIconSize);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    auto font = button->font();
    font.setBold(true);
    button->setFont(font);
    return button;
}
inline QToolButton* createMeasureButton(QAction* action, QWidget* parent) {
    action->setIcon(QIcon(new MeasureIcon));
    auto* button = createModeButton(parent);
    button->setObjectName("measureButton");
    button->setDefaultAction(action);
    button->setAccessibleName(action->text());
    return button;
}
} // namespace rcv
