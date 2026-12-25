#include "core/ImportBudget.h"

#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <sys/resource.h>
#include <sys/sysctl.h>
#include <dispatch/dispatch.h>

rcv::Pressure rcv::systemPressure() {
    int v = 0;
    size_t size = sizeof(v);
    if (sysctlbyname("kern.memorystatus_vm_pressure_level", &v, &size, nullptr, 0))
        return Pressure::Unknown;
    switch (v) {
    case DISPATCH_MEMORYPRESSURE_NORMAL: return Pressure::Normal;
    case DISPATCH_MEMORYPRESSURE_WARN: return Pressure::Warning;
    case DISPATCH_MEMORYPRESSURE_CRITICAL: return Pressure::Critical;
    default: return Pressure::Unknown;
    }
}

namespace rcv {
int performanceCpuCount() {
    // Hardware topology is stable over a launch. Availability and external
    // CPU load are sampled separately at each scheduling checkpoint.
    static const int preferred = [] {
        int levels = 0, cpus = 0;
        size_t size = sizeof(levels);
        if (sysctlbyname("hw.nperflevels",&levels,&size,nullptr,0) || levels < 2) return 0;
        size = sizeof(cpus);
        if (sysctlbyname("hw.perflevel0.logicalcpu",&cpus,&size,nullptr,0) || cpus <= 0) return 0;
        return cpus;
    }();
    return preferred;
}

ImportCpuSample systemImportCpu() {
    const auto host = mach_host_self();
    host_basic_info_data_t machine{};
    auto count = mach_msg_type_number_t(HOST_BASIC_INFO_COUNT);
    const auto info = host_info(host, HOST_BASIC_INFO, reinterpret_cast<host_info_t>(&machine), &count);
    // HOST_CPU_LOAD_INFO can return the same cached counters for multiple
    // successive batches. Read and aggregate the per-processor tick arrays.
    natural_t processors = 0;
    processor_info_array_t ticks = nullptr;
    count = 0;
    const auto stats = host_processor_info(host, PROCESSOR_CPU_LOAD_INFO, &processors, &ticks, &count);
    mach_port_deallocate(mach_task_self(), host);
    if (stats != KERN_SUCCESS || !ticks) return {};
    const bool valid = info == KERN_SUCCESS && machine.logical_cpu > 0 &&
                       natural_t(machine.logical_cpu) <= processors &&
                       processors <= count / PROCESSOR_CPU_LOAD_INFO_COUNT;
    quint32 busy = 0, idle = 0;
    if (valid) {
        const auto* loads = reinterpret_cast<const processor_cpu_load_info_data_t*>(ticks);
        for (natural_t i = 0; i < processors; ++i) {
            const auto& cpu = loads[i].cpu_ticks;
            busy += cpu[CPU_STATE_USER] + cpu[CPU_STATE_SYSTEM] + cpu[CPU_STATE_NICE];
            idle += cpu[CPU_STATE_IDLE];
        }
    }
    mach_vm_deallocate(mach_task_self(), reinterpret_cast<mach_vm_address_t>(ticks),
                       count * sizeof(*ticks));
    rusage usage{};
    if (!valid || getrusage(RUSAGE_SELF, &usage) != 0) return {};
    const auto micros = [](const timeval& tv) { return quint64(tv.tv_sec) * 1000000 + tv.tv_usec; };
    return {machine.logical_cpu, busy, idle, micros(usage.ru_utime) + micros(usage.ru_stime)};
}

MemorySample systemMemory() {
    const auto host = mach_host_self();
    host_basic_info_data_t machine{};
    auto count = mach_msg_type_number_t(HOST_BASIC_INFO_COUNT);
    const auto info = host_info(host, HOST_BASIC_INFO, reinterpret_cast<host_info_t>(&machine), &count);
    vm_statistics64_data_t pages{};
    count = HOST_VM_INFO64_COUNT;
    const auto stats = host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&pages), &count);
    mach_port_deallocate(mach_task_self(), host);
    task_vm_info_data_t task{};
    count = TASK_VM_INFO_COUNT;
    if (info != KERN_SUCCESS || stats != KERN_SUCCESS ||
        task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&task), &count) != KERN_SUCCESS)
        return {};

    // Approximate reclaimable pages. Free already includes speculative pages.
    // Do not add purgeable or file-backed counts again, or count swap as RAM.
    const auto available = (quint64(pages.free_count) + pages.inactive_count) * vm_kernel_page_size;
    const auto peak = task.ledger_phys_footprint_peak;
    return {machine.max_mem, available, task.phys_footprint,
            peak > 0 ? quint64(peak) : 0, task.resident_size_peak};
}
}
