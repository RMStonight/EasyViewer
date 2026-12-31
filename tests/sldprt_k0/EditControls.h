#pragma once

// Synthetic re-encoding, not a SolidWorks save. The same dimensioned drawing
// is used in both layouts. All inputs and expected measurements are in mm.
struct Drawing {
    double diameter, height;
    double x = 0., y = 0., z = 0.;
    bool quarterTurn = false;

    gp_Pnt point(double u, double v) const {
        return quarterTurn ? gp_Pnt(x-v, y+u, z) : gp_Pnt(x+u, y+v, z);
    }
    sldtest::mesh_detail::Strip strip(bool dense = false) const {
        auto vertex = [&](double u, double v) {
            const auto p = point(u,v);
            return sldtest::mesh_detail::Point{float(p.X()/1000.), float(p.Y()/1000.), float(p.Z()/1000.)};
        };
        const double radius = diameter/2.;
        sldtest::mesh_detail::Strip strip{vertex(radius,-radius)};
        // Alternate right and left from the lowest point, keeping the
        // exact same two endpoints and straight sides for either mesh.
        if (dense) {
            for (int i = 1; i < 8; ++i) {
                const double a = i*std::numbers::pi/16.;
                const double dx = radius*std::sin(a), y = -radius*std::cos(a);
                strip << vertex(radius+dx,y) << vertex(radius-dx,y);
            }
        }
        strip << vertex(diameter,0.) << vertex(0.,0.) << vertex(0.,height);
        return strip;
    }
    xt::Nodes body(bool modern) const {
        auto g = identifiedBody();
        if (modern) for (int i = 50; i <= 53; ++i) g.remove(i);
        auto position = [&](int id, int offset, double u, double v) {
            const auto p = point(u,v);
            for (int k = 0; k < 3; ++k) g[id].values[offset+k] = p.Coord(k+1)/1000.;
        };
        auto direction = [&](int id, int offset, double u, double v) {
            const auto len = std::hypot(u,v);
            g[id].values[offset] = (quarterTurn ? -v : u)/len;
            g[id].values[offset+1] = (quarterTurn ? u : v)/len;
        };
        position(9,7,0.,0.); direction(9,13,1.,0.); // plane
        position(22,5,0.,0.); position(23,5,diameter,0.); position(24,5,0.,height);
        position(25,8,0.,0.); position(25,11,diameter,0.); // trim ends
        position(28,7,diameter/2.,0.); direction(28,13,1.,0.);
        g[28].values[16] = diameter/2000.;
        position(26,7,diameter,0.); direction(26,10,-diameter,height);
        position(27,7,0.,height); direction(27,10,0.,-1.);
        return g;
    }
};

struct EditAccuracy {
    int measurements = 0;
    double maxError = 0.;

    void verify(double actual, double target) {
        const auto error = std::abs(actual-target);
        check(error < 1.e-8, "edited dimension or position disagrees with drawing");
        maxError = std::max(maxError,error);
    }
};

Entity verifyDrawing(const Document& doc, const Drawing& spec, EditAccuracy& accuracy, int node = 1) {
    const auto& features = doc.sldprt->index->nodes.at(node).at(0).features;
    check(features.size() == 7, "edited face and complete boundary");
    auto select = [&](int id, SnapKind snap = SnapKind::Original) {
        for (int i = 0; i < features.size(); ++i) {
            if (features[i].source != id) continue;
            auto e = sldprt::entity(doc,node,0,i,snap);
            check(sldprt::owns(doc,e), "edited selection binding");
            return e;
        }
        throw std::runtime_error("missing edited source");
    };
    auto verify = [&](MeasureMode mode, double target, const Entity& first, const Entity& second = {}) {
        const auto m = measure(doc,mode,first,second);
        check(m.ok() && m.category == "analytic" && m.generation == doc.generation, "edited analytic measurement");
        accuracy.verify(m.value,target);
        ++accuracy.measurements;
        return m;
    };
    const auto arc = select(10);
    const auto d = spec.diameter, h = spec.height;
    verify(MeasureMode::Diameter,d,arc);
    const auto length = verify(MeasureMode::ArcLength,std::numbers::pi*d/2.,arc);
    check(std::abs(length.sweep-180.) < 1.e-8, "edited sweep");
    accuracy.verify(length.radius,d/2.);
    verify(MeasureMode::EdgeLength,std::hypot(d,h),select(11));
    verify(MeasureMode::EdgeLength,h,select(12));
    verify(MeasureMode::PointLine,d*h/std::hypot(d,h),select(19),select(11));
    const auto pair = verify(MeasureMode::VertexDistance,std::hypot(d/2.,h),
                             select(10,SnapKind::CircleCenter),select(21));
    const gp_Pnt centre(spec.x + (spec.quarterTurn ? 0. : d/2.), spec.y + (spec.quarterTurn ? d/2. : 0.), spec.z);
    const gp_Pnt top(spec.x - (spec.quarterTurn ? h : 0.), spec.y + (spec.quarterTurn ? 0. : h), spec.z);
    accuracy.verify(pair.a.Distance(centre),0.);
    accuracy.verify(pair.b.Distance(top),0.);
    return arc;
}

void editControls(const QString& path, const QByteArray& history, const sldprt::GeometryStreams& cfg) {
    const bool modern = cfg.layoutVersion == 18000;
    auto save = [&](const Drawing& display, const Drawing& local, bool dense = false) {
        auto members = planeMembers(history,cfg,display.strip(dense));
        members.last().plain = le(1) + entry('A',section(encodeBody(local.body(modern),modern)),modern);
        // Defeat metadata-only change detection. The content digest must
        // reject late geometry for the preceding display at this path.
        const auto padding = 8192 - sldtest::fixture::pack(members).size();
        check(padding >= 0, "edit control padding");
        const auto data = sldtest::fixture::pack(members,QByteArray(padding,'\0'));
        QFile file(path);
        check(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size()
              && file.flush() && file.setFileTime(QDateTime::fromSecsSinceEpoch(1700000000),QFile::FileModificationTime),
              "save edited control");
        file.close();
        auto result = importSldprt(path,101);
        check(result.document && result.document->sldprt && !result.document->hasSldprtIndex(), "reopen edited preview");
        return result.document;
    };
    const Drawing initial{30.,40.}, resized{46.271839,23.587193};
    // Both dimensions round to the very same float in the display. Only
    // the original doubles in LocalBodies distinguish these diameters.
    const Drawing refined{resized.diameter+5.e-7,resized.height};
    check(refined.strip() == resized.strip(), "refined diameter must not change the display");
    const Drawing moved{refined.diameter,refined.height,-204.1291,87.0132,51.6789,true};
    DocumentPtr previous;
    Entity oldArc;
    EditAccuracy accuracy;
    auto verifyState = [&](const Drawing& spec, bool dense = false) {
        const auto preview = save(spec,spec,dense);
        check(preview->displayTriangleCount == (dense ? 16 : 2), "edited mesh density");
        if (previous) {
            const auto& before = previous->sldprt->source;
            const auto& after = preview->sldprt->source;
            check(before.bytes == after.bytes && before.modifiedMs == after.modifiedMs && before.digest != after.digest,
                  "edited file identity");
            const auto stale = publish(path,*previous);
            check(!stale.document && stale.code == ImportError::InvalidInput, "changed source after display read");
        }
        const auto indexed = publish(path,*preview);
        check(indexed.document && indexed.document->hasSldprtIndex() && !preview->hasSldprtIndex(),
              "edited source publication");
        const auto& doc = *indexed.document;
        const auto arc = verifyDrawing(doc,spec,accuracy);
        // Even an identical generation number and source ID cannot make a
        // selection from a replaced document valid in the new index.
        if (previous)
            check(!sldprt::owns(doc,oldArc) && !sldprt::sameSource(oldArc,arc)
                  && !measure(doc,MeasureMode::Diameter,oldArc).ok()
                  && !measure(doc,MeasureMode::CenterDistance,arc,oldArc).ok(), "stale edited selection accepted");
        previous = preview;
        oldArc = arc;
    };
    for (const auto& spec : {initial, resized, refined, moved}) verifyState(spec);
    verifyState(moved,true);
    check(accuracy.measurements == 30, "missing dimension checks");
    const auto mismatch = publish(path,*save(resized,initial));
    check(mismatch.document && mismatch.document->hasSldprtIndex(), "unaltered plane after resize");
    const auto& features = mismatch.document->sldprt->index->nodes.at(1).at(0).features;
    check(features.size() == 2 && features[0].source == 7 && features[1].source == 19,
          "mismatched display exposed an edited edge or vertex");
    const auto shifted = publish(path,*save(resized,moved));
    check(!shifted.document && shifted.code == ImportError::UnsupportedGeometry, "mismatched plane published");
    std::printf("Synthetic layout %d, %d analytic measurements, maximum dimension or position error %.9g mm\n",
                cfg.layoutVersion,accuracy.measurements,accuracy.maxError);
}
