/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Link-time wrapping, no changes to VICE sources or existing build products.
 * Clock conversion follows VICE drivecpu_execute (GPL-2.0-or-later).
 */
#include "vice.h"
#include "drivetypes.h"
#include "interrupt.h"
#include "attach.h"
#include <stdint.h>
#include <stdlib.h>
extern void p1551_backend_step(uint64_t count);
extern void p1551_backend_reset(void);
extern void p1551_backend_attach(const char* path);
extern void p1551_backend_detach(void);
extern void __real_drivecpu_execute(diskunit_context_t*,CLOCK);
extern void __real_drivecpu_reset(diskunit_context_t*);
extern void __real_drivecpu_trigger_reset(unsigned);
extern int __real_file_system_attach_disk(unsigned,unsigned,const char*);
extern void __real_file_system_detach_disk(unsigned,unsigned);
static unsigned selected_index(void){
    const char* value=getenv("P1551_DEVICE_NUMBER");
    return value&&value[0]=='9'&&!value[1]?1u:0u;
}
static int selected(diskunit_context_t* d){return d->mynumber==selected_index()&&d->type==DRIVE_TYPE_1551;}
void __wrap_drivecpu_execute(diskunit_context_t* d,CLOCK target){
    CLOCK cycles,t;
    static diskunit_context_t* native_drive;
    if(getenv("PI1551_TEST_DYNAMIC_DEVICE")) {
        if(selected(d))native_drive=d;
        else if(d->mynumber==(selected_index()^1)) {
            if(!native_drive)return;
            d=native_drive;
        }
    }
    if(!selected(d)){__real_drivecpu_execute(d,target);return;}
    if(d->cpu->int_status->global_pending_int&IK_RESET){
        p1551_backend_reset();d->cpu->int_status->global_pending_int&=~IK_RESET;
    }
    cycles=target>=d->cpu->last_clk?target-d->cpu->last_clk:0;
    while(cycles){
        t=cycles>0x10000?0x10000:cycles;cycles-=t;
        d->cpu->cycle_accum+=d->cpud->sync_factor*t;
        d->cpu->stop_clk+=d->cpu->cycle_accum>>16;d->cpu->cycle_accum&=0xffff;
    }
    if(*d->clk_ptr<d->cpu->stop_clk){p1551_backend_step(d->cpu->stop_clk-*d->clk_ptr);*d->clk_ptr=d->cpu->stop_clk;}
    d->cpu->last_clk=target;
}
void __wrap_drivecpu_reset(diskunit_context_t* d){__real_drivecpu_reset(d);if(selected(d))p1551_backend_reset();}
void __wrap_drivecpu_trigger_reset(unsigned n){__real_drivecpu_trigger_reset(n);if(n==selected_index())p1551_backend_reset();}
int __wrap_file_system_attach_disk(unsigned unit,unsigned drive,const char* path){
    int result=__real_file_system_attach_disk(unit,drive,path);
    if(result==0&&unit==8+selected_index()&&drive==0)p1551_backend_attach(path);
    return result;
}
void __wrap_file_system_detach_disk(unsigned unit,unsigned drive){
    __real_file_system_detach_disk(unit,drive);if(unit==8+selected_index()&&drive==0)p1551_backend_detach();
}
