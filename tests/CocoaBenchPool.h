#pragma once

// The synchronous QtTest harness does not return to NSApplication's outer
// event loop between windows. Bound the lifetime of temporary Cocoa objects
// to one iteration, as in the running application.
class CocoaBenchPool {
public:
    CocoaBenchPool();
    static int thermalState();
    static bool occluded();
    ~CocoaBenchPool();
    CocoaBenchPool(const CocoaBenchPool&) = delete;
    CocoaBenchPool& operator=(const CocoaBenchPool&) = delete;
private:
    void* pool_;
};
