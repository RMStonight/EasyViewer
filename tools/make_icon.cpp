// Draw the application glyph directly at every macOS icon size. No GUI session.
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QPainter>
#include <QPainterPath>

namespace {
QImage icon(int n) {
    QImage result(n,n,QImage::Format_ARGB32_Premultiplied);
    result.fill(Qt::transparent);
    QPainter p(&result);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(n / 1024., n / 1024.);
    auto gradient = [](int x,int y,int u,int v,const char* start,const char* end) {
        QLinearGradient g(x,y,u,v);
        g.setColorAt(0,QColor(start));
        g.setColorAt(1,QColor(end));
        return g;
    };
    const QRectF tile(89,87,846,846);
    p.setPen(Qt::NoPen);
    for (int i=1; i<=8; ++i) {
        p.setBrush(QColor(0,16,35,10));
        p.drawRoundedRect(tile.adjusted(-2*i,14-2*i,2*i,14+2*i),194,194);
    }
    p.setPen(QPen(QColor("#395770"),5));
    p.setBrush(gradient(400,90,690,898,"#20486A","#071B32"));
    p.drawRoundedRect(tile,190,190);
    if (n >= 96) {
        p.setPen(QPen(QColor(156,214,247,34),2));
        for (double x=265; x<810; x+=89) {
            p.drawLine(QLineF(x,193,x,831));
            p.drawLine(QLineF(193,x,831,x));
        }
    }

    // An isometric bracket with a bored mounting hole and a recessed slot.
    const QPointF a(184,399), b(512,225), c(840,399), d(512,573);
    const QPointF depth(0,221);
    auto face = [&](QPolygonF poly,const QBrush& brush) {
        p.setPen(Qt::NoPen);
        p.setBrush(brush);
        p.drawPolygon(poly);
    };
    face({a,d,d+depth,a+depth},gradient(200,412,430,819,"#37E4DB","#058DA7"));
    face({d,c,c+depth,d+depth},gradient(496,686,874,435,"#096290","#128EAA"));
    if (n >= 48) {
        const QPointF slit(0,32), rise(0,102);
        face({a+rise,d+rise,d+rise+slit,a+rise+slit},QColor("#086884"));
        face({d+rise,c+rise,c+rise+slit,d+rise+slit},QColor("#023C65"));
    }
    face({a,b,c,d},gradient(450,216,626,592,"#FAFFFF","#8FF7F5"));
    p.setPen(QPen(QColor(240,255,255,192),6));
    p.drawPolyline(QPolygonF{a,d,c});
    p.setBrush(gradient(491,312,536,469,"#05253F","#167F9E"));
    p.drawEllipse(QPointF(512,399),140,75);
    if (n>=48) {
        p.setPen(QPen(QColor("#B5F8FF"),4));
        p.drawArc(QRectF(399,419,226,80),32*16,116*16);
        p.setPen(QPen(QColor("#FFBC56"),10,Qt::SolidLine,Qt::RoundCap));
        p.drawLine(QLineF(230,707,456,827));
        p.drawLine(QLineF(220,727,240,687));
        p.drawLine(QLineF(446,847,466,807));
    }
    return result;
}
}

int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    if (argc!=2) return 2;
    const QDir dir(app.arguments().at(1));
    if (!dir.mkpath(".")) return 1;
    for (const auto side : {16,32,128,256,512}) {
        for (const auto scale : {1,2}) {
            const auto file = QString("icon_%1x%1%2.png").arg(side).arg(scale == 2 ? "@2x" : "");
            if (!icon(side * scale).save(dir.filePath(file))) return 1;
        }
    }
    return 0;
}
