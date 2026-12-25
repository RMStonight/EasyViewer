#pragma once

#include <QString>
#include <QVector>
#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

namespace rcv {

// All geometry is detached from XDE/AIS. UI receives cumulative immutable
// snapshots so it may skip intermediate batches under load.
struct PreviewMesh {
    QVector<std::array<double, 3>> positions; // definition coordinates in mm
    QVector<std::array<int, 3>> triangles;    // zero based, oriented
    QVector<std::array<int, 2>> lines;        // outline before XDE transfer
    bool partial = false; // still filling faces or known display loss
};
struct PreviewNode {
    QString id, name;
    int parent = -1, definition = -1; // preorder, -1 for assemblies
    std::array<double, 12> world{1,0,0,0, 0,1,0,0, 0,0,1,0}; // row major 3x4
    std::optional<std::array<float, 3>> color;
};
struct PreviewTree {
    QVector<PreviewNode> nodes;
    std::optional<std::array<double, 6>> bounds; // xmin ymin zmin xmax ymax zmax
};
struct StepPreview {
    enum class Stage { Outline, Mesh, Cache };
    Stage stage = Stage::Mesh;
    quint64 generation = 0;
    std::shared_ptr<const PreviewTree> tree;
    QVector<std::shared_ptr<const PreviewMesh>> meshes; // null until available
    int ready = 0; // definitions represented by geometry
    // True only after the last definition's final display filtering. A frame
    // can already cover every definition during a long per-face retry.
    bool finalized = false;
};
using StepPreviewPtr = std::shared_ptr<const StepPreview>;
struct StepPreviewSink {
    std::function<void(StepPreviewPtr)> publish;
    // Only indices in the current mesh tree are valid. Consume on the worker.
    mutable std::atomic<int> priority{-1};
    // A synchronous observer may retain the final mesh for disk persistence.
    // Consume requests from the original mailbox even between publications.
    const StepPreviewSink* upstream = nullptr;
    int takePriority() const { return (upstream ? upstream : this)->priority.exchange(-1); }
};
}
