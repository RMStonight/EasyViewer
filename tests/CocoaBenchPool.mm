#import <AppKit/AppKit.h>
#include "CocoaBenchPool.h"

CocoaBenchPool::CocoaBenchPool() : pool_([[NSAutoreleasePool alloc] init]) {}
CocoaBenchPool::~CocoaBenchPool() { [static_cast<NSAutoreleasePool*>(pool_) drain]; }
int CocoaBenchPool::thermalState() { return int(NSProcessInfo.processInfo.thermalState); }
bool CocoaBenchPool::occluded() { return !(NSApp.occlusionState & NSApplicationOcclusionStateVisible); }
