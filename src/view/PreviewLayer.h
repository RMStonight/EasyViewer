#pragma once

#include "cad/StepPreview.h"
#include <Bnd_Box.hxx>
#include <QBitArray>
#include <QSet>

class AIS_InteractiveContext;

namespace rcv {
// GUI-thread presentations only. No Shape, selector owner, or Document is
// created for a provisional occurrence.
class PreviewLayer {
public:
    bool update(const Handle(AIS_InteractiveContext)&, const StepPreview&);
    void setHidden(const Handle(AIS_InteractiveContext)&, const QSet<int>& rows);
    void clear(const Handle(AIS_InteractiveContext)&);
    bool visible() const { return !visibleBounds_.IsVoid(); }
    Bnd_Box bounds() const;

private:
    class Instance;
    void releaseOutline(const Handle(AIS_InteractiveContext)&);
    std::shared_ptr<const PreviewTree> tree_;
    StepPreview::Stage stage_ = StepPreview::Stage::Mesh;
    QVector<std::weak_ptr<const PreviewMesh>> sources_;
    QVector<Handle(Instance)> objects_, outline_;
    QBitArray hidden_;
    Bnd_Box visibleBounds_, outlineBounds_;
};
}
