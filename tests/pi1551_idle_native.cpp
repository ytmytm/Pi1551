// SPDX-License-Identifier: GPL-3.0-or-later
#include "pi1551_idle_sleep.h"
#include <cassert>
#include <cstdio>
#include <cstring>
int main() {
    using namespace Pi1551IdleSleep;
    u8 ram[0x300]{};memset(ram+CHANNEL_FIRST,255,CHANNEL_LAST-CHANNEL_FIRST+1);
    assert(CanSleep(true,true,ROM_TPI_WAIT_PC,false,false,false,false,false,ram));
    const u32 activity=0xffff0000u;
    assert(!FastActivityExpired(activity,activity));
    assert(!FastActivityExpired(activity+1000000,activity));
    assert(!FastActivityExpired(activity+3000000,activity));
    assert(!FastActivityExpired(activity+4999999,activity));
    assert(FastActivityExpired(activity+5000000,activity));
    // A subsequent transfer restarts the quiet period, including timer wrap.
    const u32 next=activity+FAST_ACTIVITY_HOLDOFF_US-1;
    assert(!FastActivityExpired(next,next));
    assert(!FastActivityExpired(next+1,next));
    assert(FastActivityExpired(next+FAST_ACTIVITY_HOLDOFF_US,next));
    ram[TALK_ACTIVE]=1;
    assert(!CanSleep(true,true,ROM_TPI_WAIT_PC,false,false,false,false,false,ram));
    puts("PASS idle sleep: fast-activity holdoff, repeated activity, timer wrap, active TALK");
}
