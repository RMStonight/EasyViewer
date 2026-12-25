#include "cad/XtBuild.h"
#include "core/ImportBudget.h"

#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <QElapsedTimer>
#include <QScopeGuard>
#include <QSemaphore>
#include <QThreadPool>
#include <QThread>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <numeric>

namespace rcv::xt {
namespace {
struct FaceCost {
    int loops = 0, fins = 0, complex = 0;
};

// Count references once. Never walk a possibly malformed ring for scheduling.
// Geometry::build remains responsible for validating all boundaries.
QHash<int,FaceCost> costs(const Nodes& data, const std::function<bool()>& stop) {
    QHash<int,FaceCost> result;
    int n = 0;
    for (const auto& node : data) {
        if (++n % 4096 == 0 && stop && stop()) throw std::runtime_error("已取消读取。");
        if (node.type == 15) ++result[node.ref(3)].loops;
        if (node.type != 17 || !node.ref(1)) continue;
        const auto& loop = data.constFind(node.ref(1)).value();
        auto& cost = result[loop.ref(3)];
        ++cost.fins;
        int curve = node.ref(6) ? data.constFind(node.ref(6))->ref(6) : 0;
        if (!curve) curve = node.ref(7);
        if (!curve) continue;
        auto basis = data.constFind(curve);
        if (basis->type == 133) basis = data.constFind(basis->ref(7));
        if (basis == data.cend() || (basis->type != 30 && basis->type != 31))
            ++cost.complex;
    }
    return result;
}

struct Slice {
    int definition = 0, weight = 0;
    QVector<int> faces;
    std::unique_ptr<Part> part;
    qint64 ns = 0;
};
struct Task {
    int begin, end; // in the priority order
    quint64 remainingPeak;
};

// Adjacent ranges within a definition always rejoin in transmit order.
// Each face already owns its curves and topology in Geometry::build.
struct Plan {
    std::vector<Slice> slices;
    std::vector<int> order;
    std::vector<Task> tasks;
    std::vector<XtDefinitionTime> profile;

    Plan(const Nodes& data, const std::vector<Definition>& defs, const std::function<bool()>& stop) {
        const auto count = costs(data, stop);
        for (const auto& def : defs) {
            if (stop && stop()) throw std::runtime_error("已取消读取。");
            const int index = int(profile.size());
            auto& p = profile.emplace_back();
            p.ordinal = index + 1;
            p.faces = def.faces.size();
            for (int id : def.faces) {
                const auto c = count.value(id);
                const auto surface = data.constFind(data.constFind(id)->ref(7));
                const int type = surface == data.cend() ? 0 : surface->type;
                p.loops += c.loops;
                p.fins += c.fins;
                p.complexTrims += c.complex;
                p.blends += type == 56;
                // Relative scheduling hints only. Isolate difficult trims and
                // blends, keeping ordinary neighbouring faces in small ranges.
                const int weight = 4 + 2*c.loops + c.fins + 8*c.complex +
                    (type == 56 ? 128 : type == 124 || type == 60 ? 24 : 0);
                if (slices.empty() || slices.back().definition != index ||
                    slices.back().weight + weight > 128)
                    slices.push_back({index, 0, {}, {}, 0});
                auto& range = slices.back();
                range.faces.append(id);
                range.weight += weight;
            }
        }
        order.resize(slices.size());
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(),order.end(),[&](int a,int b){ return slices[a].weight > slices[b].weight; });
        for (int i = 0; i < int(order.size());) {
            const int begin = i;
            int weight = 0, faces = 0;
            do {
                const auto& s = slices[order[i++]];
                weight += s.weight;
                faces += s.faces.size();
            } while (i < int(order.size()) && weight + slices[order[i]].weight <= 48);
            tasks.push_back({begin,i,stepBatchEstimate(StepOperation::Mesh, faces)
                                     + quint64(weight) * 16384});
        }
        for (int i=int(tasks.size())-2; i>=0; --i)
            tasks[i].remainingPeak = std::max(tasks[i].remainingPeak,tasks[i+1].remainingPeak);
    }
};

// Only this coordinator calls user callbacks or consults the live budget.
// Each worker owns distinct output slots and never touches the document.
void run(Plan& plan, const Nodes& data, double scale, const QHash<int,Quantity_Color>& colors,
         const std::vector<Definition>& defs, XtTimings& stats,
         const std::function<bool()>& stop, const std::function<void(QString)>& report) {
    const int jobs = int(plan.tasks.size());
    stats.tasks = jobs;
    if (!jobs) return;
    if (report) report(QStringLiteral("正在还原 X_T 曲面… 共 %1 批").arg(jobs));
    if (stop && stop()) throw std::runtime_error("已取消读取。");
    std::atomic<bool> abort{false};
    std::atomic<int> running{0}, peak{0};
    std::atomic<qint64> triangles{0}, surfaces{0};
    const auto execute = [&](int index, const std::function<bool()>& interrupted) {
        const Geometry geometry(data, scale, interrupted);
        const auto job = plan.tasks[index];
        for (int i = job.begin; i < job.end; ++i) {
            if (interrupted && interrupted()) return;
            auto& s = plan.slices[plan.order[i]];
            QElapsedTimer timer;
            timer.start();
            s.part = std::make_unique<Part>(geometry.build(s.faces, colors));
            s.ns = timer.nsecsElapsed();
            const qint64 count = defs[s.definition].instances;
            const auto nt = count * s.part->triangles, nf = count * s.part->surfaces;
            if (triangles.fetch_add(nt) + nt > 20'000'000 || surfaces.fetch_add(nf) + nf > 500'000)
                throw BuildLimit{};
        }
    };
    if (jobs == 1) {
        if (!xtThreadBudget(1, plan.tasks.front().remainingPeak)) throw BuildLimit{};
        ++stats.limits[1];
        stats.peakWorkers = 1;
        execute(0, stop);
        return;
    }
    QSemaphore done;
    std::mutex errorMutex;
    std::exception_ptr error;
    const std::function<bool()> interrupted = [&]{ return abort.load(); };
    QThreadPool pool;
#ifdef Q_OS_MACOS
    pool.setServiceLevel(QThread::QualityOfService::High);
#endif
    // On any early exit, stop taking new faces and drain this private pool
    // before destroying its inputs. Never terminate an OCCT operation.
    const auto drain = qScopeGuard([&] { abort = true; pool.waitForDone(); });
    int next = 0, finished = 0, limit = 0;
    QElapsedTimer timer;
    timer.start();
    qint64 sampleAt = 0, progressAt = 250, tailAt = 0;
    while (finished < jobs) {
        if (stop && stop()) throw std::runtime_error("已取消读取。");
        if (abort.load()) {
            std::lock_guard lock(errorMutex);
            std::rethrow_exception(error);
        }
        const auto now = timer.elapsed();
        if (next < jobs && (now >= sampleAt || (!limit && finished == next))) {
            limit = xtThreadBudget(jobs - finished, plan.tasks[next].remainingPeak, next - finished);
            ++stats.limits[limit];
            if (!limit && finished == next) throw BuildLimit{};
            pool.setMaxThreadCount(std::max(1,limit));
            sampleAt = now + 100;
        }
        while (next < jobs && next - finished < limit && !abort.load()) {
            pool.start([&, index = next++] {
                const int live = ++running;
                int seen = peak.load();
                while (seen < live && !peak.compare_exchange_weak(seen,live)) {}
                try {
                    execute(index,interrupted);
                } catch (...) {
                    std::lock_guard lock(errorMutex);
                    if (!error) error = std::current_exception();
                    abort = true;
                }
                --running;
                done.release();
            });
        }
        if (next == jobs && !tailAt) tailAt = timer.nsecsElapsed();
        if (report && now >= progressAt) {
            report(QStringLiteral("正在还原 X_T 曲面… 完成 %1 / %2 批，正在处理 %3 批")
                   .arg(finished).arg(jobs).arg(next - finished));
            progressAt = now + 250;
        }
        if (done.tryAcquire(1, 25)) {
            ++finished;
            const int ready = done.available();
            done.acquire(ready);
            finished += ready;
        }
    }
    pool.waitForDone();
    if (error) std::rethrow_exception(error);
    stats.peakWorkers = peak.load();
    stats.tailNs = timer.nsecsElapsed() - tailAt;
}

void append(Part& part, TopoDS_Compound& compound, const Part& piece) {
    BRep_Builder builder;
    if (!piece.shape.IsNull()) {
        for (TopoDS_Iterator it(piece.shape); it.More(); it.Next()) builder.Add(compound,it.Value());
    }
    for (TopTools_MapOfShape::Iterator it(piece.original); it.More(); it.Next())
        part.original.Add(it.Key());
    for (TopTools_MapOfShape::Iterator it(piece.analyticSupports); it.More(); it.Next())
        part.analyticSupports.Add(it.Key());
    part.colors.append(piece.colors);
    part.surfaces += piece.surfaces;
    part.approximate += piece.approximate;
    part.omitted += piece.omitted;
    part.triangles += piece.triangles;
}
} // namespace

void buildDefinitions(const Nodes& data, double scale, const QHash<int,Quantity_Color>& colors,
                      std::vector<Definition>& defs, XtTimings& t,
                      const std::function<bool()>& stop, const std::function<void(QString)>& report) {
    QElapsedTimer timer;
    timer.start();
    Plan plan(data,defs,stop);
    t.indexNs += timer.nsecsElapsed();
    timer.start();
    run(plan,data,scale,colors,defs,t,stop,report);
    t.definitions = int(defs.size());
    size_t i = 0;
    for (int d = 0; d < t.definitions; ++d) {
        if (stop && stop()) throw std::runtime_error("已取消读取。");
        auto& def = defs[d];
        t.instances += def.instances;
        const bool single = i < plan.slices.size() && plan.slices[i].definition == d &&
            (i+1 == plan.slices.size() || plan.slices[i+1].definition != d);
        TopoDS_Compound compound;
        if (!single) {
            def.result = std::make_unique<Part>();
            BRep_Builder().MakeCompound(compound);
        }
        while (i < plan.slices.size() && plan.slices[i].definition == d) {
            auto& s = plan.slices[i++];
            if (!s.part) throw std::runtime_error("已取消读取。");
            const auto& p = s.part->stats;
            t.firstNs += p.firstNs;
            t.retryNs += p.retryNs;
            t.boundaryNs += p.boundaryNs;
            t.validationNs += p.validationNs;
            t.meshNs += p.meshNs;
            t.retries += p.retries;
            t.recovered += p.recovered;
            plan.profile[d].retries += p.retries;
            plan.profile[d].totalNs += s.ns;
            if (single) def.result = std::move(s.part);
            else {
                append(*def.result,compound,*s.part);
                s.part.reset();
            }
        }
        if (!single && compound.NbChildren()) def.result->shape = compound;
        t.omitted += def.result->omitted;
        t.approximate += def.result->approximate;
        t.supports += def.result->analyticSupports.Extent();
        t.exact += def.faces.size() - def.result->omitted - def.result->approximate;
    }
    auto& times = plan.profile;
    std::stable_sort(times.begin(),times.end(),[](const auto& a,const auto& b){return a.totalNs > b.totalNs;});
    if (!times.empty()) t.p95Ns = times[times.size()/20].totalNs;
    for (int j=0; j<std::min(t.definitions,10); ++j) t.slowest.append(times[j]);
    t.buildNs = timer.nsecsElapsed();
}
} // namespace rcv::xt
