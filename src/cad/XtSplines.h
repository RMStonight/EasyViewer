#pragma once

#include "cad/XtReader.h"
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom2d_BSplineCurve.hxx>

namespace rcv::xt {
Handle(Geom_BSplineSurface) splineSurface(const Nodes& nodes, const Node& nurbs, double mmPerUnit);
Handle(Geom_BSplineCurve) splineCurve(const Nodes& nodes, const Node& nurbs, double mmPerUnit);
Handle(Geom2d_BSplineCurve) parameterCurve(const Nodes& nodes, const Node& nurbs);
double trimDeviation(const Handle(Geom_Curve)& curve, const Handle(Geom2d_Curve)& uv,
                     const Handle(Geom_Surface)& surface, double first, double last);
bool tracesAgree(const Handle(Geom_Curve)& space, const Handle(Geom2d_Curve)& side,
                 const Handle(Geom_Surface)& carrier, const Handle(Geom2d_Curve)& source,
                 const Handle(Geom_Surface)& original, double first, double last, double tolerance);
Handle(Geom2d_BSplineCurve) sideTrim(const Handle(Geom_Curve)& curve,
                                   const Handle(Geom_Surface)& surface,
                                   double first, double last, double tolerance);
}
