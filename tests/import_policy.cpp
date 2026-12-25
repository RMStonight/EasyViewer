#include "core/ImportPolicy.h"
#include <stdexcept>
#include <QTemporaryFile>
#include <limits>
using namespace rcv;
void require(bool ok) { if (!ok) throw std::runtime_error("memory policy"); }
int main() {
    constexpr quint64 M = 1 << 20;
    MemorySample m{16384*M,3072*M,1024*M};
    require(memoryRoom(m) == 2560*M);
    require(!checkImportBudget(m,"step",200*M).isEmpty());
    require(StepProfile{1800000,40000,10000}.forecast(200*M) <= memoryRoom(m));
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    require(StepProfile{3300000,82000,61000}.forecast(330*M) > 2300*M);
    require(StepProfile{3300000,82000,61000}.forecast(330*M) < 3300*M);
    require(StepProfile{1,1,0}.forecast(1024*M) == (256 + 7*1024)*M);
    require(!StepProfile{1,1,0}.forecast(1024*M+1));
    require(!StepProfile{std::numeric_limits<quint64>::max(),1,0}.forecast(1024*M));
#else
    require(!StepProfile{1800000,40000,10000}.forecast(321*M));
    require(!StepProfile{4000000,40000,10000}.forecast(200*M));
#endif
    require(!StepProfile{}.forecast(200*M));
    m.available = 724*M;
    require(checkDisplayBudget(m,1048576,32768,256).isEmpty());
    --m.available;
    require(!checkDisplayBudget(m,1048576,32768,256).isEmpty());
    int ticks = 0, reports = 0;
    bool cancelled = false;
    ImportPolicy policy([&]{return m;},[&]{return ticks++ ? Pressure::Normal : Pressure::Warning;},
                        [&]{return cancelled;},[&](QString){++reports;});
    require(policy.checkpoint("test",64*M) && ticks == 5 && reports == 2);
    bool abortWait=false;
    ImportPolicy waiting([&]{return m;},[]{return Pressure::Warning;},[&]{return abortWait;},
                         [&](QString){abortWait=true;});
    require(!waiting.checkpoint("wait",64*M) && abortWait && !waiting.stopped());
    int samples=0;
    ImportPolicy escalate([&]{return m;},[&]{return ++samples==1?Pressure::Warning:Pressure::Critical;},
                          []{return false;},[](QString){});
    require(!escalate.checkpoint("wait",64*M) && escalate.stopped() && samples==2);
    require(escalate.waitedMs >= 200 && escalate.error().contains("累计等待"));
    const auto target = policy.batchTarget();
    const auto initial = policy.meshEstimate(100);
    policy.observeBatch(100,300000,0);
    require(policy.batchTarget() < target && policy.meshEstimate(100) > initial);
    m.available = 4096*M;
    require(policy.checkpoint("normal",64*M));
    const auto meshLimit = [&] { return policy.threadLimit(StepOperation::Mesh, 512, 8, 4); };
    require(policy.threadLimit(StepOperation::Mesh, 12, 8, 4) == 1);
    require(meshLimit() == 1 && meshLimit() == 2 && meshLimit() == 3 && meshLimit() == 4);
    require(policy.threadLimit(StepOperation::Mesh, 512, 8, 12) == 5);
    require(policy.threadLimit(StepOperation::Mesh, 512, 8, 12) == 6);
    require(policy.threadLimit(StepOperation::Mesh, 512, 8, 12) == 7);
    require(policy.threadLimit(StepOperation::Mesh, 512, 4, 12) == 3);
    m.available = 960*M;
    require(policy.checkpoint("lower",64*M));
    require(meshLimit() == 1);
    policy.beginDefinition();
    require(meshLimit() == 2);
    policy.observeBatch(64,0,std::numeric_limits<quint64>::max());
    require(policy.meshEstimate(512) == std::numeric_limits<quint64>::max() && meshLimit() == 1);
    policy.beginDefinition();
    require(policy.threadLimit(StepOperation::Check, 512, 8, 4) == 2);
    cancelled = true;
    require(!policy.checkpoint("test",64*M) && !policy.stopped() && meshLimit() == 1);
    cancelled = false;
    m.available = 0;
    require(!policy.checkpoint("test",64*M) && policy.stopped());
    m.available = 8192*M;
    ImportPolicy critical([&]{return m;},[]{return Pressure::Critical;},[]{return false;},[](QString){});
    require(!critical.checkpoint("test",1) && critical.stopped());
    ImportPolicy unknown([&]{return m;},[]{return Pressure::Unknown;},[]{return false;},[](QString){});
    require(!unknown.checkpoint("test",1) && unknown.stopped());
    // Exercise the streaming preflight across a buffer boundary with no CAD file.
    QTemporaryFile input;
    require(input.open());
#ifdef Q_OS_MACOS
    {
        // A persistent warning is compatible with a bounded source read,
        // conversion, batch and display. The cushion must be charged once.
        std::atomic<Pressure> level = Pressure::Warning;
        std::atomic<quint64> used = 1024*M;
        ImportPolicy reduced([&] { return MemorySample{8192*M,4096*M,used.load()}; },
                             [&] {return level.load();},[]{return false;},[](QString){});
        require(reduced.admit(input.fileName(),false) && reduced.reduced());
        require(reduced.room() == (4096-256-256)*M && reduced.waitedMs == 0);
        require(!reduced.allowPreview() && reduced.batchTarget() <= 256);
        reduced.setTransferring(true);
        used += 512*M;
        require(reduced.checkpoint("transfer",1024*M) && reduced.pauseIfNeeded());
        reduced.setTransferring(false);
        require(reduced.checkpoint("mesh",128*M) && !reduced.stopped());
        require(reduced.threadLimit(StepOperation::Mesh,512,8,4) == 1);
        level = Pressure::Normal;
        require(reduced.checkpoint("resume",64*M) && reduced.allowPreview());
        require(reduced.threadLimit(StepOperation::Mesh,512,8,4) == 1);
        require(reduced.threadLimit(StepOperation::Mesh,512,8,4) == 2);
        level = Pressure::Critical;
        require(!reduced.checkpoint("end",0) && reduced.stopped());
    }
    {
        MemorySample exact{16384*M,(724+256)*M,1024*M};
        require(checkDisplayBudget(exact,1048576,32768,256,Pressure::Warning).isEmpty());
        require(!checkDisplayBudget(exact,1,1,1,Pressure::Critical).isEmpty());
        require(!checkDisplayBudget(exact,1,1,1,Pressure::Unknown).isEmpty());
        --exact.available;
        require(!checkDisplayBudget(exact,1048576,32768,256,Pressure::Warning).isEmpty());
        require(checkDisplayBudget(exact,1048576,32768,256,Pressure::Normal).isEmpty());
    }
#else
    {
        // A warning can otherwise pin an entire STEP session until timeout.
        // Only a serial transfer already in flight has bounded headroom.
        std::atomic<Pressure> level = Pressure::Normal;
        std::atomic<quint64> used = 1024*M;
        ImportPolicy limited([&] { return MemorySample{16384*M,4096*M,used.load()}; },
                             [&] {return level.load();},[]{return false;},[](QString){});
        require(limited.admit(input.fileName(),false) && limited.preflightNs > 0);
        limited.setTransferring(true);
        level = Pressure::Warning;
        require(limited.checkpoint("convert",0) && limited.limitedTransfer());
        require(limited.waitedMs >= 900 && limited.threadLimit(StepOperation::Mesh,1024,8,4)==1);
        used += 384*M;
        require(!limited.checkpoint("convert",0) && limited.stopped());
    }
    {
        std::atomic<Pressure> level = Pressure::Normal;
        ImportPolicy limited([&] { return MemorySample{16384*M,1600*M,1024*M}; },
                             [&] {return level.load();},[]{return false;},
                             [&](QString){ level = Pressure::Critical; });
        require(limited.admit(input.fileName(),false));
        limited.setTransferring(true);
        level = Pressure::Warning;
        require(!limited.checkpoint("convert",0) && !limited.limitedTransfer() && limited.stopped());
    }
#endif
    {
        // Reclaimed pages must not inflate the amount left under the
        // original process ceiling. The sampler shares this same limit.
        std::atomic<bool> changed = false;
        ImportPolicy bounded([&] {
            return changed ? MemorySample{16384*M, 8192*M, 1724*M}
                           : MemorySample{16384*M, 1536*M, 1024*M};
        }, [] {return Pressure::Normal;}, [] {return false;}, [](QString){});
        require(bounded.admit(input.fileName(),false) && !bounded.admit(input.fileName(),false));
        require(bounded.threadLimit(StepOperation::Mesh, 256, 8, 4) == 4);
        changed = true;
        require(bounded.checkpoint("bound",64*M));
        require(bounded.room() == 324*M && bounded.threadLimit(StepOperation::Mesh, 256, 8, 4) == 1);
    }
    QByteArray block(256 * 1024,' ');
    block.replace(0, 4, "/* '");
    block.replace(block.size()-9,9,"*/ADVANCE");
    require(input.write(block)==block.size());
    const QByteArray record("D_FACE('a;''b',#1);");
    require(input.write(record)==record.size());
    block.fill(' ');
    block[0] = ';';
    for (int i=0;i<255;++i) require(input.write(block)==block.size());
    require(input.flush());
    m = {16384*M, 1460*M, 150*M};
    auto scan = [&]{
        ImportPolicy policy([&]{return m;},[]{return Pressure::Normal;},[]{return false;},[](QString){});
        return policy.admit(input.fileName(),true);
    };
    require(!checkImportBudget(m,"step",input.size()).isEmpty() && scan());
    m.physical = 8192*M;
#ifdef Q_OS_MACOS
    require(scan());
#else
    require(!scan());
#endif
    m.physical = 16384*M;
    require(input.write("'",1)==1 && input.flush() && !scan());
#ifdef Q_OS_WIN
    // Neither the source length nor record count should reject an otherwise
    // affordable structural estimate. Exercise the real streaming gate.
    require(input.resize(0) && input.seek(0));
    const auto line = QByteArray("ADVANCED_FACE();");
    require(input.write(line)==line.size());
    block = QByteArray("CARTESIAN_POINT('',(0.,0.,0.));\n").repeated(10000);
    for (int i=0; i<321; ++i) require(input.write(block)==block.size());
    block.fill(' ', M);
    block[0] = ';';
    while (input.size() <= 320*M) require(input.write(block)==block.size());
    require(input.flush());
    m.available = 3584*M;
    ImportPolicy large([&]{return m;},[]{return Pressure::Normal;},[]{return false;},[](QString){});
    require(importEstimate("step",input.size()) > memoryRoom(m));
    require(large.admit(input.fileName(),false));
    require(large.sourceEstimate == 256*M + quint64(input.size())*7);
#endif
}
