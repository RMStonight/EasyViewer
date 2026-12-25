#include "cad/StepParallel.h"
#include "core/ImportPolicy.h"

#include <BRepCheck_Analyzer.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <OSD_Parallel.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using namespace rcv;
using namespace std::chrono_literals;
void require(bool ok) {
    if (!ok) throw std::runtime_error("STEP parallel budget");
}

void checkLimit(int upper) {
    qputenv("EASYVIEWER_STEP_THREADS", QByteArray::number(upper));
    ImportPolicy policy([] { return MemorySample{16ull << 30, 8ull << 30, 1ull << 30}; },
                        [] { return Pressure::Normal; }, [] { return false; }, [](QString){});
    BRep_Builder builder;
    TopoDS_Compound shape;
    builder.MakeCompound(shape);
    constexpr int boxes = 48;
    constexpr int faces = boxes * 6;
    for (int i = 0; i < boxes; ++i)
        builder.Add(shape, BRepPrimAPI_MakeBox(gp_Pnt(i*10.,0.,0.), 3.,4.,5.).Shape());
    require(policy.checkpoint("check", stepBatchEstimate(StepOperation::Check, faces)));
    std::atomic<int> active = 0, peak = 0;
    const int limit = runStepBatch(&policy, faces, StepOperation::Check, [&](bool parallel) {
        // Exercise OCCT's own loop, including its actual choice of backend.
        OSD_Parallel::For(0, 64, [&](int) {
            const int current = ++active;
            int prior = peak;
            while (prior < current && !peak.compare_exchange_weak(prior, current)) {}
            std::this_thread::sleep_for(1ms);
            --active;
        }, !parallel);
        require(BRepCheck_Analyzer(shape, false, parallel).IsValid());
    });
    require(limit >= 1 && limit <= upper && active == 0 && peak >= 1 && peak <= limit);
#ifdef Q_OS_MACOS
    require(!performanceCpuCount() || limit <= performanceCpuCount());
#endif
    std::cout << "cap " << upper << " effective " << limit << " observed " << peak << '\n';
    require(policy.checkpoint("mesh", policy.meshEstimate(faces)));
    const int meshLimit = runStepBatch(&policy, faces, StepOperation::Mesh, [&](bool parallel) {
        BRepMesh_IncrementalMesh mesh(shape, .08, false, .4, parallel);
        require(mesh.IsDone());
    });
    require(meshLimit >= 1 && meshLimit <= upper);
    std::cout << "mesh ceiling " << meshLimit << '\n';
    int triangles = 0;
    for (TopExp_Explorer it(shape, TopAbs_FACE); it.More(); it.Next()) {
        TopLoc_Location loc;
        const auto& tri = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), loc);
        require(!tri.IsNull());
        triangles += tri->NbTriangles();
    }
    require(triangles == faces * 2);
    struct Cancelled {};
    int calls = 0;
    try {
        runStepBatch(&policy, faces, StepOperation::Mesh, [&](bool) { ++calls; throw Cancelled{}; });
        require(false);
    } catch (const Cancelled&) {}
    require(calls == 1);
}
}

int main() {
    primeImportCpu();
    for (int limit : {1, 2, 3, 4, 5, 7}) {
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
        const auto before = systemImportCpu();
#endif
#ifdef Q_OS_WIN
        const auto nextSample = std::chrono::steady_clock::now() + 80ms;
#endif
        checkLimit(limit);
#ifdef Q_OS_WIN
        // Short parallel batches can complete within one host timer tick.
        std::this_thread::sleep_until(nextSample);
#endif
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
        const auto after = systemImportCpu();
#ifdef Q_OS_WIN
        if (!before.logical || !after.logical) {
            require(!before.logical && !after.logical);
            std::cout << "restricted CPU sampler, serial fallback\n";
            continue;
        }
#endif
        require(after.logical > 0 && after.processUs >= before.processUs);
        require(after.busy != before.busy || after.idle != before.idle);
#endif
    }
    bool cancelled = false;
    ImportPolicy policy([] { return MemorySample{16ull << 30, 8ull << 30, 1ull << 30}; },
                        [] { return Pressure::Normal; }, [&] { return cancelled; }, [](QString){});
    require(policy.checkpoint("mesh", policy.meshEstimate(256)));
    cancelled = true;
    for (int faces : {12, 256})
        require(runStepBatch(&policy, faces, StepOperation::Mesh, [](bool) { require(false); }) == 0);
}
