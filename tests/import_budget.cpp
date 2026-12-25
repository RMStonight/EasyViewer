#include "core/ImportBudget.h"

#ifdef Q_OS_WIN
#include "platform/windows/ImportSamples.h"
#include <QCoreApplication>
#include <QProcess>
#include <windows.h>
#include <chrono>
#include <thread>
#include <vector>
#endif

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace rcv;
constexpr quint64 MiB = 1024 * 1024;
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

#ifdef Q_OS_WIN
void windowsSamples() {
    using namespace rcv::win;
    require(fullGroup(1, 4, 15, 15, 15) && fullGroup(1, 64, ~0ULL, ~0ULL, ~0ULL),
            "single processor group");
    require(!fullGroup(0, 0, 0, 0, 0) && !fullGroup(2, 4, 15, 15, 15) &&
            !fullGroup(1, 4, 15, 7, 7) && !fullGroup(1, 4, 15, 15, 3) &&
            !fullGroup(1, 8, 15, 15, 15), "unverified CPU coverage");
    constexpr auto max = std::numeric_limits<quint64>::max();
    constexpr auto high = 100000ULL << 32;
    const auto cpu = cpuSample(8,high+100000,2*high+200000,500000,high+20,60);
    require(cpu.logical == 8 && cpu.busy == 6 && cpu.idle == 1 &&
            cpu.processUs == high/10+8, "normalize before narrowing FILETIME");
    require(!cpuSample(8,3,2,4,0,0).logical && !cpuSample(8,0,max,1,0,0).logical &&
            !cpuSample(8,0,2,4,max,1).logical, "invalid time counters");
    require(commitRoom(8,5,4096) == 12288 && commitRoom(8,8,4096) == 0 &&
            !commitRoom(7,8,4096) && !commitRoom(8,5,0) && !commitRoom(max,5,4096),
            "commit arithmetic");

    PressureWindow pressure;
    const MemorySample normal{16*1024*MiB, 4096*MiB, 1024*MiB};
    require(pressure.observe(normal,false,0) == Pressure::Normal, "healthy start");
    auto limited = normal;
    limited.available = 2*memoryReserve(limited.physical);
    require(pressure.observe(limited,false,1) == Pressure::Warning, "reserve approached");
    limited.available /= 2;
    require(pressure.observe(limited,false,2) == Pressure::Critical &&
            pressure.observe(normal,true,3) == Pressure::Critical, "commit or low notification");
    require(pressure.observe({},false,4) == Pressure::Unknown &&
            pressure.observe({4096,8192,0},false,4) == Pressure::Unknown &&
            pressure.observe(normal,std::nullopt,5) == Pressure::Unknown, "missing pressure");
    require(pressure.observe(normal,false,6) == Pressure::Warning &&
            pressure.observe(normal,false,7) == Pressure::Warning &&
            pressure.observe(normal,false,106) == Pressure::Warning &&
            pressure.observe(normal,false,206) == Pressure::Normal, "spaced recovery");
    for (const quint64 gib : {4, 16, 64}) {
        const auto reserve = (gib == 4 ? 256 : gib == 16 ? 512 : 1024)*MiB;
        const auto ram = gib << 30;
        PressureWindow boundary;
        require(boundary.observe({ram,2*reserve+1},false,0) == Pressure::Normal &&
                boundary.observe({ram,2*reserve},false,1) == Pressure::Warning &&
                boundary.observe({ram,reserve},false,2) == Pressure::Critical &&
                boundary.observe({ram,ram,ram-ram/4},false,3) == Pressure::Critical,
                "physical reserve or process cap");
    }
}

// Opt-in diagnostic. A separate process makes the competing CPU time
// external; the normal CTest run neither launches it nor changes affinity.
void competition(const QString& mode) {
    using namespace std::chrono_literals;
    const int logical = systemImportCpu().logical;
    require(logical >= 3, "requires an unrestricted single group");
    if (mode == "--cpu-load") {
        std::vector<std::jthread> load;
        for (int i=1; i<logical; ++i) {
            load.emplace_back([] {
                const auto until = std::chrono::steady_clock::now() + 1800ms;
                while (std::chrono::steady_clock::now() < until) {}
            });
        }
        return;
    }
    require(mode == "--competition", "expected --competition");
    primeImportCpu();
    const auto sample = [](const char* stage) {
        std::this_thread::sleep_for(120ms);
        const int cpus = importCpuCapacity();
        const int limit = xtThreadBudget(256, 64*MiB);
        std::cout << stage << " capacity=" << cpus << " XT=" << limit << '\n';
    };
    for (int i=0; i<5; ++i) sample("idle");
    QProcess child;
    child.start(QCoreApplication::applicationFilePath(), {"--cpu-load"});
    require(child.waitForStarted(), "launch competition");
    while (child.state() != QProcess::NotRunning && !child.waitForFinished(1)) sample("busy");
    require(child.exitStatus()==QProcess::NormalExit && child.exitCode()==0, "load failed");
    for (int i=0; i<logical+5; ++i) sample("recover");
}
#endif
}

int main(int argc, char** argv) try {
#ifdef Q_OS_WIN
    QCoreApplication app(argc,argv);
    if (argc > 1) {
        competition(app.arguments().at(1));
        return 0;
    }
    windowsSamples();
#else
    Q_UNUSED(argc)
    Q_UNUSED(argv)
#endif
    const MemorySample free{16*1024*MiB, 4096*MiB, 1024*MiB};
    const MemorySample loaded{free.physical, 800*MiB, free.footprint};
    require(checkImportBudget(free, "STP", 150*MiB).isEmpty(), "normal STEP");
    require(!checkImportBudget(loaded, "iges", 20*MiB).isEmpty(), "low memory IGES");
    require(checkImportBudget(loaded, "STL", 20*MiB).isEmpty(), "smaller mesh estimate");
    require(!checkImportBudget(loaded, "glb", 20*MiB).isEmpty(), "GLB reserve");
    require(!checkImportBudget({free.physical, free.available, free.physical}, "stp", 12).isEmpty(),
            "high process footprint");
    require(!checkImportBudget({}, "stp", 12).isEmpty(), "unknown memory");
    require(!checkImportBudget({free.physical, 0, free.footprint}, "stp", 1).isEmpty(),
            "no available RAM or commit");
    require(!checkDisplayBudget({}, 1, 1, 1).isEmpty(), "lost memory sample before display");
    require(!checkImportBudget(free, "step", std::numeric_limits<qint64>::max()).isEmpty(), "huge input");
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    require(checkImportBudget(free,"X_T",500*MiB).isEmpty(), "X_T bounded reader estimate");
    require(!checkImportBudget(free,"X_T",std::numeric_limits<qint64>::max()).isEmpty(), "X_T overflow");
    require(importEstimate("x_t",16*MiB) == (96+24*16)*MiB, "small X_T estimate");
    require(importEstimate("x_t",500*MiB) == (96+768+500)*MiB, "large X_T estimate");
#endif
#ifdef Q_OS_MACOS
    require(xtThreadBudget(2, 64*MiB, 0, {8192*MiB,576*MiB}, Pressure::Warning, 4, 4) == 1 &&
            xtThreadBudget(2, 64*MiB, 0, {8192*MiB,576*MiB-1}, Pressure::Warning, 4, 4) == 0,
            "X_T warning headroom");
#endif
    require(checkDisplayBudget(free, 4000000, 70000, 600).isEmpty(), "normal display");
    require(!checkDisplayBudget(loaded, 4000000, 70000, 600).isEmpty(), "expanded assembly");
    require(!checkDisplayBudget(free, 5, std::numeric_limits<qint64>::max(), 1).isEmpty(), "huge expansion");
    constexpr auto maxBytes = std::numeric_limits<quint64>::max();
    require(stepBatchEstimate(StepOperation::Mesh, 128, maxBytes) == maxBytes, "saturated estimate");
    require(stepBatchEstimate(StepOperation::Check, -1) == maxBytes, "invalid batch");
    require(stepBatchEstimate(StepOperation::Check, 128) == 65*MiB, "topology budget");
    const auto base = stepBatchEstimate(StepOperation::Mesh, 256);
    require(base == 96*MiB, "mesh budget");
    require(stepThreadBudget(256, maxBytes, 100*MiB, 8, 4) == 1, "no wraparound");
    require(stepThreadBudget(256, base, base + 256*MiB - 1, 8, 4) == 1, "serial headroom");
    require(stepThreadBudget(256, base, base + 256*MiB, 8, 4) == 2, "two threads fit");
    require(stepThreadBudget(256, base, base + 512*MiB - 1, 8, 4) == 3, "four too large");
    require(stepThreadBudget(256, base, base + 512*MiB, 8, 4) == 4, "four threads fit");
    require(stepThreadBudget(256, base, free.available, 8, 2) == 2, "configured ceiling");
    require(stepThreadBudget(256, base, free.available, 4, 4) == 3, "reserve CPU for UI");
    require(stepThreadBudget(256, base, free.available, -1, 4) == 1, "unknown CPU count");
    require(stepThreadBudget(63, base, free.available, 8, 4) == 1, "small operation");
    require(stepThreadBudget(64, base, free.available, 8, 4) == 2, "medium operation");
    require(stepThreadBudget(96, base, free.available, 8, 7) == 3, "three workers for 96 faces");
    require(stepThreadBudget(1024, base, free.available, 8, 100) == 7, "no fixed four-thread cap");
    require(stepThreadBudget(1024, base, free.available, 18, 5) == 5, "odd ceiling");
    require(stepThreadBudget(1024, base, free.available, 2, 99) == 1, "two logical cores");

    ImportCpuWindow cpu;
    require(cpu.observe(0, {8,0,0,0}) == 1, "first CPU sample has no delta");
    require(cpu.observe(100000, {8,70,10,600000}) == 7, "six own cores and one external");
    require(cpu.observe(150000, {}) == 7, "early dispatch reuses prior CPU result");
    require(cpu.observe(200000, {8,150,10,700000}) == 1, "CPU competition slows immediately");
    require(cpu.observe(300000, {8,160,80,800000}) == 2, "gradual recovery");
    require(cpu.observe(400000, {8,170,150,900000}) == 3, "continuous CPU capacities");
    require(cpu.observe(500000, {8,170,150,900000}) == 1, "stalled host counter");
    require(cpu.observe(600000, {6,180,200,1000000}) == 1, "processor count changed");
    require(cpu.observe(700000, {6,230,210,1500000}) == 6, "new count, only our own CPU");
    require(cpu.observe(800000, {6,280,220,0}) == 1, "invalid process CPU delta");
    require(cpu.observe(900000, {}) == 1, "missing CPU sample");
    const quint32 last = std::numeric_limits<quint32>::max();
    require(cpu.observe(1000000, {8,last-39,last-19,0}) == 1 &&
            cpu.observe(1100000, {8,10,10,200000}) == 5, "unsigned host counter rollover");
    require(cpu.observe(900000, {8,20,30,210000}) == 1, "reset after clock discontinuity");
    require(cpu.observe(1000000, {8,100,30,1010000}) == 8, "all cores busy in this process");

    auto xt = [&](int jobs, quint64 bytes, int active = 0, Pressure pressure = Pressure::Normal) {
        return xtThreadBudget(jobs, bytes, active, free, pressure, 12, 13);
    };
    require(xt(0, base) == 0 && xt(2, base) == 2, "remaining XT jobs");
    require(xt(50, base) == 11 && xt(50, base, 3) == 4, "XT initial dispatch and gradual growth");
    require(xt(50, 512*MiB, 9) == 7, "XT memory drop limits subsequent dispatch");
    require(xt(50, 3584*MiB) == 1 && xt(50, 3584*MiB+1) == 0, "XT serial memory gate");
    require(xt(50, maxBytes) == 0 && xt(50, 0) == 1, "XT invalid estimates");
    require(xt(50, base, 0, Pressure::Warning) == 1 &&
            xt(50, base, 0, Pressure::Unknown) == 1 &&
            xt(50, base, 0, Pressure::Critical) == 0, "XT pressure");
    require(xtThreadBudget(50, base, 0, {}, Pressure::Normal, 12, 13) == 1, "XT memory unknown");
    require(xtThreadBudget(50, base, 0, loaded, Pressure::Normal, 12, 13) == 3, "XT memory tight");
    require(xtThreadBudget(50, base, 0, free, Pressure::Normal, 12, 5) == 5, "XT ceiling");
    require(xtThreadBudget(50, base, 0, free, Pressure::Normal, 0, 5) == 1, "XT CPU unknown");
    constexpr auto setting = "EASYVIEWER_XT_THREADS";
    qunsetenv(setting);
    require(importThreadCeiling(setting) == std::numeric_limits<int>::max(), "automatic ceiling");
    qputenv(setting, "5");
    require(importThreadCeiling(setting) == 5, "integer ceiling");
    for (const auto value : {"0", "-2", "2147483648", "3.5", "abc"}) {
        qputenv(setting, value);
        require(importThreadCeiling(setting) == 1, "unsafe ceiling");
    }
    qputenv(setting, "1");
    primeImportCpu();
    require(xtThreadBudget(32, 64*MiB) <= 1, "XT runtime ceiling");
#ifdef Q_OS_MACOS
    require(systemImportCpu().logical > 0, "CPU sampling failed");
#endif
    const auto actual = systemMemory();
#ifdef Q_OS_WIN
    const auto detected = systemImportCpu();
    require(detected.logical == win::usableProcessors(), "CPU sampling inconsistent with affinity");
    if (GetActiveProcessorGroupCount() != 1)
        require(!detected.logical, "do not scale one group to the whole machine");
    else if (detected.logical)
        require(unsigned(detected.logical)==GetActiveProcessorCount(0), "wrong group size");
    std::cout << "Windows logical=" << detected.logical << " pressure=" << int(systemPressure()) << '\n';
    require(actual.rss && actual.rssPeak >= actual.rss &&
            actual.footprintPeak >= actual.footprint, "working set or private commit peak");
#endif
    require(actual.physical && actual.available <= actual.physical && actual.footprint,
            "system memory sampling failed");
    std::cout << "memory (MiB) physical " << actual.physical/MiB << " available "
              << actual.available/MiB << " footprint " << actual.footprint/MiB << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
