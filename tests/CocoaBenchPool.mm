#import <Foundation/Foundation.h>
#include "CocoaBenchPool.h"

CocoaBenchPool::CocoaBenchPool() : pool_([[NSAutoreleasePool alloc] init]) {}
CocoaBenchPool::~CocoaBenchPool() { [static_cast<NSAutoreleasePool*>(pool_) drain]; }
