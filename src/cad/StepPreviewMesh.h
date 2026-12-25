#pragma once

#include "cad/StepPreview.h"

#include <Bnd_Box.hxx>
#include <TDF_Label.hxx>
#include <TopoDS_Shape.hxx>
#include <QElapsedTimer>
#include <QHash>

namespace rcv {

struct Occurrence;

// Worker-only. XDE and topology handles stay here and never reach the sink.
class StepPreviewPlan {
public:
    struct Job {
        QString id;
        TDF_Label label;
        TopoDS_Shape shape;
        Bnd_Box bounds;
        int faces = 0, instances = 0;
    };
    StepPreviewPlan(const StepPreviewSink&, quint64 generation, std::function<void()> check);
    int append(const Occurrence&, const TDF_Label&, const TopoDS_Shape&, bool assembly);
    void start();
    const Job* next();
    int ordinal() const { return current_ + 1; }
    using IncludeFace = std::function<bool(const TopoDS_Shape&)>;
    void update(const TopoDS_Shape&, bool partial, const IncludeFace& include = {});
    void flush();

private:
    void prioritize(int row);
    void inspect(Job&, int index);
    const StepPreviewSink& sink_;
    std::function<void()> check_;
    std::shared_ptr<PreviewTree> tree_ = std::make_shared<PreviewTree>();
    Bnd_Box bounds_;
    QHash<QString,int> definitions_;
    QHash<const TopoDS_TShape*,int> owners_;
    QVector<Job> jobs_;
    QVector<int> order_;
    int cursor_ = 0, current_ = -1, pendingInstances_ = 0;
    qint64 characters_ = 0, meshBytes_ = 0, triangles_ = 0;
    bool reorder_ = true, changed_ = false;
    StepPreview snapshot_;
    QElapsedTimer scan_, sincePublish_;
};

} // namespace rcv
