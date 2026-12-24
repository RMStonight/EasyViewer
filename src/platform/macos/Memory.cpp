#include "core/ImportBudget.h"

#include <mach/mach.h>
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
    return {machine.max_mem, available, task.phys_footprint};
}
}
