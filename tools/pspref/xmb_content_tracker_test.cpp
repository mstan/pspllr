// SPDX-License-Identifier: MIT
// Authored host-only cases: no firmware, renderer or guest memory.
#include "ContentTracker.h"
#include <vector>
int main() {
    constexpr size_t stride=512*3;
    std::vector<uint8_t> rgb(stride*272,0);
    NativeXmbContent::Tracker tracker;
    uint64_t a=0,b=0;
    if (tracker.Compare(rgb.data(),stride,a)!=-1) return 1;
    if (tracker.Compare(rgb.data(),stride,b)!=0 || a!=b) return 2;
    // Last displayed pixel participates; padding after it must not participate.
    rgb[271*stride+479*3+2]=255;
    if (tracker.Compare(rgb.data(),stride,b)!=1 || a==b) return 3;
    a=b; rgb[271*stride+480*3]=127;
    if (tracker.Compare(rgb.data(),stride,b)!=0 || a!=b) return 4;
    rgb[0]=1; rgb[1]=2; rgb[2]=3; rgb[123*stride+121*3]=4;
    if (tracker.Compare(rgb.data(),stride,b)!=2) return 5;
    tracker.Missing();
    if (tracker.Compare(rgb.data(),stride,b)!=-1) return 6;
    if (tracker.Compare(rgb.data(),stride,b)!=0) return 7;
    return 0;
}
