# SPDX-License-Identifier: GPL-2.0-only
# Copyright 2026 Ryan Murray
"""Actual cpuidle driver/registration/selector and tick suspension source replay."""
import re
def function(text, name):
    match=re.search(r'^((?:static\s+)?(?:inline\s+)?(?:__cpuidle\s+|noinstr\s+)?(?:int|void)\s+'+re.escape(name)+r'\([^;{}]*?\))\s*\{',text,re.M)
    if not match: raise ValueError(name)
    start=match.start(); pos=match.end(); depth=1
    while depth:
        if text[pos]=='{': depth+=1
        elif text[pos]=='}': depth-=1
        pos+=1
    return text[start:pos]+'\n'

MOCKS = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>
typedef uint64_t u64; typedef int64_t s64; typedef int64_t ktime_t;
#define CONFIG_SUSPEND 1
#define CPUIDLE_NAME_LEN 16
#define CPUIDLE_DESC_LEN 32
#define CPUIDLE_STATE_MAX 10
#define BIT(n) (1U<<(n))
#define NSEC_PER_USEC 1000
#define __cpuidle
#define noinstr
#define THIS_MODULE NULL
#define SYSTEM_SUSPEND 1
#define SYSTEM_RUNNING 0
#define TPS(x) x
#define instrumentation_begin() ((void)0)
#define instrumentation_end() ((void)0)
#define raw_spin_lock(x) ((void)0)
#define raw_spin_unlock(x) ((void)0)
#define lock_map_acquire_try(x) ((void)0)
#define lock_map_release(x) ((void)0)
#define trace_suspend_resume(...) ((void)0)
#define pr_err(...) ((void)0)
#define for_each_cpu(cpu,mask) for(cpu=0;cpu<(mask)->count;cpu++)
#define per_cpu(v,cpu) v[cpu]
struct device_node;
struct platform_device {struct {struct device_node *of_node;} dev;};
static struct platform_device pdev;
struct module; struct cpumask {int count;};
struct cpuidle_device; struct cpuidle_driver;
struct cpuidle_device {int cpu; ktime_t next_hrtimer; u64 last_residency_ns; bool poll_time_limit; struct cpuidle_state_usage states_usage[10];};
static struct cpumask possible={6}; static const struct cpumask *cpu_possible_mask=&possible;
static struct cpuidle_device cpuidle_dev[6];
static int current, irq[6], warnings, wfi, deep, pm, pm_fail, reg_fail=-1, drv_fail;
static bool warn_on(bool condition)
{
    warnings += condition;
    return condition;
}
#define WARN_ON(x) warn_on(x)
#define WARN_ON_ONCE(x) WARN_ON(x)
static int registered[6], unregistered, rcu[6], frozen, stopped[6], online=6;
static int tick_freeze_depth, tick_freeze_lock, tick_freeze_map, system_state;
static int tk_suspend, tk_resume, local_suspend, local_resume, sched_suspend, sched_resume;
static int fanout, faulty_irq, checks;
static uint64_t clock_ns;
static void check(bool b) {checks++; assert(b);}
static int num_online_cpus(void){return online;}
static void sched_clock_suspend(void){sched_suspend++;}
static void sched_clock_resume(void){sched_resume++;}
static void timekeeping_suspend(void){check(tick_freeze_depth==online);tk_suspend++;frozen=1;}
static void timekeeping_resume(void){check(frozen);tk_resume++;frozen=0;}
static void tick_suspend_local(void){local_suspend++;}
static void tick_resume_local(void){local_resume++;}
static void touch_softlockup_watchdog(void){}
static void ct_cpuidle_enter(void){check(irq[current]);rcu[current]++;}
static void ct_cpuidle_exit(void){check(irq[current]);rcu[current]--;}
static bool irqs_disabled(void){return irq[current];}
static void raw_local_irq_disable(void){irq[current]=1;}
static void local_irq_enable(void){check(!frozen);irq[current]=0;}
static void stop_critical_timings(void){stopped[current]++;}
static void start_critical_timings(void){stopped[current]--;}
static ktime_t local_clock_noinstr(void){return clock_ns+=1000;}
static ktime_t ns_to_ktime(ktime_t t){return t;}
static ktime_t ktime_us_delta(ktime_t a,ktime_t b){return (a-b)/1000;}
static u64 div_u64(u64 a,u64 b){return a/b;}
static u64 mul_u32_u32(unsigned a,unsigned b){return (u64)a*b;}
static const char *machine;
static bool of_machine_compatible_match(const char *const *c){for(;machine&&*c;c++)if(!strcmp(*c,machine))return true;return false;}
static bool of_machine_is_compatible(const char *c){return machine&&(!strcmp(c,"apple,arm-platform")||!strcmp(c,machine));}
static int has_psci, has_of_match, pdev_registered, pdrv_registered;
static int dummy_node;
static struct device_node *of_find_matching_node(struct device_node *f,const void *m){(void)f;(void)m;return has_of_match?(struct device_node *)&dummy_node:NULL;}
static struct device_node *of_find_node_by_path(const char *p){return (has_psci&&!strcmp(p,"/psci"))?(struct device_node *)&dummy_node:NULL;}
static void of_node_put(struct device_node *np){(void)np;}
static int platform_driver_register(void *d){(void)d;pdrv_registered++;return 0;}
static void platform_driver_unregister(void *d){(void)d;pdrv_registered--;}
static struct platform_device *platform_device_register_simple(const char *n,int id,const void *r,unsigned int nr){(void)n;(void)id;(void)r;(void)nr;pdev_registered++;return &pdev;}
#define IS_ERR(p) ((void)(p), false)
#define PTR_ERR(p) ((void)(p), 0)
#define __init
struct of_device_id {const char *compatible;};
struct platform_driver {struct {const char *name; const struct of_device_id *of_match_table;} driver; int (*probe)(struct platform_device *);};
static int cpu_pm_enter(void){pm++;return pm_fail;}
static void cpu_pm_exit(void){pm--;}
static void apple_cpu_deep_wfi(void){deep++;}
static void cpu_do_idle(void);
static int cpuidle_register_driver(struct cpuidle_driver *drv);
static int cpuidle_register_device(struct cpuidle_device *dev){if(dev->cpu==reg_fail)return -5; registered[dev->cpu]=1;return 0;}
static void cpuidle_unregister(struct cpuidle_driver *drv){(void)drv;memset(registered,0,sizeof(registered));unregistered++;}
#define READ_ONCE(x) (x)
#define smp_load_acquire(p) (*(p))
typedef void (*smp_call_func_t)(void *info);
static const struct cpumask *sync_mask; static int sync_calls, sync_wait;
static void on_each_cpu_mask(const struct cpumask *mask, smp_call_func_t func, void *info, bool wait){sync_mask=mask;sync_wait=wait;func(info);sync_calls++;}
struct apple_cpuidle_park_ops {void *(*enter)(unsigned int cpu, ktime_t next_wake, s64 latency_limit_ns); void (*exit)(void *cookie);};
static const struct apple_cpuidle_park_ops *apple_park_ops;
static int park_enter, park_exit, park_cookie, wfi_rcu, wfi_irq;
static bool park_take=true;
static s64 cpuidle_governor_latency_req(unsigned int cpu){(void)cpu;return 123000;}
/* The wait in WFE: each clock read takes 1 us, and wfe() ends one WFE. */
#define USEC_PER_SEC 1000000
#define __read_mostly
#define DEFINE_PER_CPU(type,name) type name
#define raw_cpu_read(v) (v)
#define raw_cpu_write(v,x) ((v)=(x))
#define module_param(name,type,perm)
#define MODULE_PARM_DESC(name,text)
#define FIELD_PREP(mask,v) ((unsigned)(v)*((mask)&-(mask)))
#define clamp(v,lo,hi) ((v)<(lo)?(lo):(v)>(hi)?(hi):(v))
#define strscpy(d,s) ((void)snprintf(d,sizeof(d),"%s",s))
#define ARCH_TIMER_VIRT_EVT_EN (1<<2)
#define ARCH_TIMER_EVT_TRIGGER_MASK (0xF<<4)
#define ARCH_TIMER_EVT_INTERVAL_SCALE (1<<17)
#define _TIF_NEED_RESCHED 1UL
#define TIF_POLLING 2UL
#define CNTKCTL 0x200d2U
typedef uint32_t u32;
static struct thread_info {unsigned long flags;} thread;
static struct {unsigned long irqs_sum;} kstat;
static u32 cntkctl=CNTKCTL;
static int wfes, irq_at, resched_at, wfe_rcu;
static u64 poll_ns;
static struct thread_info *current_thread_info(void){return &thread;}
static int ilog2(u64 v){return 63-__builtin_clzll(v);}
static u32 arch_timer_get_rate(void){return 24000000;}
static u32 arch_timer_get_cntkctl(void){return cntkctl;}
static void arch_timer_set_cntkctl(u32 v){check(irq[current]);cntkctl=v;}
static void raw_local_irq_enable(void){irq[current]=0;}
static bool current_set_polling_and_test(void){thread.flags|=TIF_POLLING;return thread.flags&_TIF_NEED_RESCHED;}
static bool current_clr_polling_and_test(void){thread.flags&=~TIF_POLLING;return thread.flags&_TIF_NEED_RESCHED;}
static u64 cpuidle_poll_time(struct cpuidle_driver *drv,struct cpuidle_device *dev){(void)drv;(void)dev;return poll_ns;}
static void __cmpwait_relaxed(unsigned long *flags,unsigned long val);
'''
MAIN = r'''
/* Interrupts are on, RCU is not watching, other CPUs see the polling flag, and the timer's events end the WFE. */
static void __cmpwait_relaxed(unsigned long *flags,unsigned long val){
    check(!irq[current]&&rcu[current]==wfe_rcu&&*flags==val&&(val&TIF_POLLING)&&!(val&_TIF_NEED_RESCHED));
    check(cntkctl==((CNTKCTL&~(ARCH_TIMER_EVT_TRIGGER_MASK|ARCH_TIMER_EVT_INTERVAL_SCALE))|apple_wfe_events));
    wfes++;
    if(wfes==irq_at)kstat.irqs_sum++;
    if(wfes==resched_at)thread.flags|=_TIF_NEED_RESCHED;
}
static int cpuidle_register_driver(struct cpuidle_driver *drv){if(drv_fail)return -5;__cpuidle_driver_init(drv);return 0;}
static void cpu_do_idle(void){
    check(irq[current]);wfi++;wfi_rcu=rcu[current];wfi_irq=irq[current];
    if(fanout && current<5){int previous=current;current++;irq[current]=1;
        cpuidle_enter_s2idle(&apple_idle_driver,&cpuidle_dev[current],100000);current=previous;}
    if(faulty_irq)irq[current]=0;
}
static struct cpuidle_driver original;
/* The hooks run with RCU watching, and interrupts off from @enter through the WFI to @exit. */
static void *mock_park_enter(unsigned int cpu, ktime_t next_wake, s64 latency){
    check(irq[current]&&rcu[current]==0&&cpu==(unsigned)current&&next_wake==777&&latency==123000);
    park_enter++;return park_take?&park_cookie:NULL;}
static void mock_park_exit(void *cookie){check(irq[current]&&rcu[current]==0&&cookie==&park_cookie);park_exit++;}
static const struct apple_cpuidle_park_ops mock_park_ops={mock_park_enter,mock_park_exit};
static void reset(const char *m){
    apple_idle_driver=original;machine=m; current=0;
    memset(cpuidle_dev,0,sizeof(cpuidle_dev)); memset(registered,0,sizeof(registered));
    for(int i=0;i<6;i++){irq[i]=1;rcu[i]=stopped[i]=0;}
    wfi=deep=pm=pm_fail=warnings=unregistered=0;reg_fail=-1;drv_fail=0;
    tick_freeze_depth=frozen=tk_suspend=tk_resume=local_suspend=local_resume=sched_suspend=sched_resume=0;
    fanout=faulty_irq=0;
    apple_park_ops=NULL;park_enter=park_exit=wfi_rcu=wfi_irq=0;park_take=true;
    sync_mask=NULL;sync_calls=sync_wait=0;
    apple_wait_ns=0;thread.flags=0;wfes=irq_at=resched_at=0;wfe_rcu=1;
}
/* What every end of a wait leaves behind. */
static void awake_done(void){
    check(irq[0]&&rcu[0]==0&&cntkctl==CNTKCTL&&!(thread.flags&TIF_POLLING));
}
/* M4 and later wait awake before the WFI that power-gates the core. */
static void awake(void){
    static const u64 grow[]={10000,20000,40000,80000,100000,100000}, shrink[]={50000,25000,12500,6250,0,0};
    struct cpuidle_device *dev=&cpuidle_dev[0];
    struct cpuidle_state *s=apple_idle_driver.states;
    int n;
    wait_awake=true;
    reset("apple,t6050");check(!apple_cpuidle_probe(&pdev));
    check(apple_idle_driver.state_count==2);
    /* Bit 6 of a 24 MHz counter rises every 5.3 us. */
    check(apple_wfe_events==(ARCH_TIMER_VIRT_EVT_EN|6<<4));
    check(s[0].enter==apple_enter_wfe&&s[0].flags==CPUIDLE_FLAG_POLLING&&!strcmp(s[0].name,"WFE"));
    check(s[0].exit_latency_ns==0&&s[0].target_residency_ns==0);
    check(s[1].enter==apple_enter_wfi_park&&s[1].enter_s2idle==apple_enter_wfi_rcu);
    check(s[1].flags==CPUIDLE_FLAG_RCU_IDLE&&!strcmp(s[1].name,"WFI"));
    check(s[1].exit_latency_ns==3000&&s[1].target_residency_ns==5000);
    /* Suspend to idle takes index 1 and does not wait. */
    check(cpuidle_enter_s2idle(&apple_idle_driver,dev,2999)==0&&wfi==0);
    check(cpuidle_enter_s2idle(&apple_idle_driver,dev,3000)==1&&wfi==1&&wfes==0);
    check(local_suspend==1&&local_resume==1&&tick_freeze_depth==0&&!frozen&&rcu[0]==0&&cntkctl==CNTKCTL);
    /* The wait grows while idle periods are short. Then the hooks run around the WFI. */
    reset("apple,t6050");apple_cpuidle_probe(&pdev);apple_park_ops=&mock_park_ops;dev->next_hrtimer=777;
    for(int i=0;i<6;i++){
        u64 start=clock_ns;
        n=wfes;dev->last_residency_ns=99999;
        check(s[1].enter(dev,&apple_idle_driver,1)==1);
        check(apple_wait_ns==grow[i]&&clock_ns-start>=grow[i]&&clock_ns-start<=grow[i]+2000&&wfes>n);
        check(wfi==i+1&&park_enter==i+1&&park_exit==i+1&&wfi_rcu==1&&wfi_irq==1);awake_done();
    }
    /* It shrinks to nothing while they are long. */
    for(int i=0;i<6;i++){
        n=wfes;dev->last_residency_ns=100000;
        check(s[1].enter(dev,&apple_idle_driver,1)==1);
        check(apple_wait_ns==shrink[i]&&(wfes>n)==(shrink[i]>0)&&wfi==i+7&&park_exit==i+7);awake_done();
    }
    /*
     * An interrupt, or work from another CPU, ends it: back to the idle loop without the WFI.
     * The core was never gated, so that counts as index 0, and no time limit ended it.
     */
    for(int i=0;i<2;i++){
        reset("apple,t6050");apple_cpuidle_probe(&pdev);apple_park_ops=&mock_park_ops;
        if(i)resched_at=3;else irq_at=3;
        dev->poll_time_limit=true;
        check(s[1].enter(dev,&apple_idle_driver,1)==0&&!dev->poll_time_limit);
        check(wfes==3&&wfi==0&&park_enter==0);awake_done();
    }
    /* Work that was there before the wait. */
    reset("apple,t6050");apple_cpuidle_probe(&pdev);thread.flags=_TIF_NEED_RESCHED;
    dev->poll_time_limit=true;
    check(s[1].enter(dev,&apple_idle_driver,1)==0&&!dev->poll_time_limit&&wfes==0&&wfi==0);awake_done();
    /* Index 0 only waits, and tells the governor whether the time limit ended it. The core leaves RCU for it. */
    reset("apple,t6050");apple_cpuidle_probe(&pdev);wfe_rcu=0;poll_ns=7000;
    check(s[0].enter(dev,&apple_idle_driver,0)==0&&wfes>0&&wfi==0&&dev->poll_time_limit);awake_done();
    irq_at=wfes+1;
    check(s[0].enter(dev,&apple_idle_driver,0)==0&&wfes==irq_at&&wfi==0&&!dev->poll_time_limit);awake_done();
    /* Switched off later: straight to the WFI. */
    reset("apple,t6050");apple_cpuidle_probe(&pdev);wait_awake=false;
    check(s[1].enter(dev,&apple_idle_driver,1)==1&&wfes==0&&wfi==1);awake_done();
}
int main(void){
    original=apple_idle_driver;
    awake();
    /* Everything below is the driver without the wait: the states from before it. */
    wait_awake=false;
    reset("apple,t8140");check(!apple_cpuidle_probe(&pdev));
    check(apple_idle_driver.cpumask==cpu_possible_mask);check(!apple_idle_driver.bctimer);
    for(int i=0;i<6;i++)check(registered[i]&&cpuidle_dev[i].cpu==i);
    int expected=EXPECT_FIXED?1:0;
    check(apple_idle_driver.state_count==(EXPECT_FIXED?2:1));
    check(find_deepest_state(&apple_idle_driver,&cpuidle_dev[0],100000,0,true)==expected);
    check(cpuidle_enter_s2idle(&apple_idle_driver,&cpuidle_dev[0],100000)==expected);
    check(tick_freeze_depth==0&&!frozen&&system_state==SYSTEM_RUNNING);check(deep==0&&pm==0);
    check(local_suspend==expected&&local_resume==expected);
    if(EXPECT_FIXED){
        check(apple_idle_driver.states[1].enter==apple_enter_wfi_park);
        check(apple_idle_driver.states[1].enter_s2idle==apple_enter_wfi_rcu);
        check(apple_idle_driver.states[1].flags==CPUIDLE_FLAG_RCU_IDLE);
        check(apple_idle_driver.states[1].exit_latency==apple_idle_driver.states[0].exit_latency);
        check(apple_idle_driver.states[1].target_residency==apple_idle_driver.states[0].target_residency);
        /* The parking hooks run around the WFI of index 1, never in s2idle. */
        reset("apple,t8140");apple_cpuidle_probe(&pdev);apple_park_ops=&mock_park_ops;
        cpuidle_dev[0].next_hrtimer=777;
        check(apple_idle_driver.states[1].enter(&cpuidle_dev[0],&apple_idle_driver,1)==1);
        check(park_enter==1&&park_exit==1&&wfi==1&&rcu[0]==0);
        check(wfi_rcu==1&&wfi_irq==1);
        park_take=false;
        check(apple_idle_driver.states[1].enter(&cpuidle_dev[0],&apple_idle_driver,1)==1);
        check(park_enter==2&&park_exit==1&&wfi==2);
        check(wfi_rcu==1&&wfi_irq==1);
        apple_park_ops=NULL;
        check(apple_idle_driver.states[1].enter(&cpuidle_dev[0],&apple_idle_driver,1)==1);
        check(park_enter==2&&park_exit==1&&wfi==3&&rcu[0]==0);
        check(wfi_rcu==1);
        /* Waiting for a cluster to leave the hooks interrupts its CPUs alone, and waits. */
        {struct cpumask cluster={2};apple_cpuidle_park_sync(&cluster);
         check(sync_calls==1&&sync_mask==&cluster&&sync_wait==1);}
        apple_park_ops=&mock_park_ops;
        check(apple_idle_driver.states[0].enter(&cpuidle_dev[0],&apple_idle_driver,0)==0);
        check(park_enter==2&&wfi==4);
        check(cpuidle_enter_s2idle(&apple_idle_driver,&cpuidle_dev[0],100000)==1);
        check(park_enter==2&&park_exit==1&&wfi==5&&rcu[0]==0&&tick_freeze_depth==0);
        check(wfi_rcu==1);
        check(apple_idle_driver.states[1].exit_latency_ns==1000);
        check(apple_idle_driver.states[1].target_residency_ns==1000);
        check(apple_idle_driver.states[1].power_usage==apple_idle_driver.states[0].power_usage);
        reset("apple,t8140");apple_cpuidle_probe(&pdev);fanout=1;
        check(cpuidle_enter_s2idle(&apple_idle_driver,&cpuidle_dev[0],100000)==1);
        check(wfi==6&&deep==0&&pm==0);check(tk_suspend==1&&tk_resume==1);
        check(sched_suspend==1&&sched_resume==1&&local_suspend==5&&local_resume==5);
        check(tick_freeze_depth==0&&!frozen);
        for(int i=0;i<6;i++)check(cpuidle_dev[i].states_usage[1].s2idle_usage==1&&rcu[i]==0&&stopped[i]==0);
        reset("apple,t8140");apple_cpuidle_probe(&pdev);fanout=1;cpuidle_dev[5].states_usage[1].disable=1;
        cpuidle_enter_s2idle(&apple_idle_driver,&cpuidle_dev[0],100000);
        check(wfi==5&&tk_suspend==0&&tk_resume==0&&tick_freeze_depth==0);
        reset("apple,t8140");apple_cpuidle_probe(&pdev);cpuidle_dev[0].states_usage[1].disable=1;
        check(cpuidle_enter_s2idle(&apple_idle_driver,&cpuidle_dev[0],100000)==0&&wfi==0);
        cpuidle_dev[0].states_usage[1].disable=0;apple_idle_driver.states[1].enter_s2idle=NULL;
        check(cpuidle_enter_s2idle(&apple_idle_driver,&cpuidle_dev[0],100000)==0&&wfi==0);
        reset("apple,t8140");apple_cpuidle_probe(&pdev);
        check(cpuidle_enter_s2idle(&apple_idle_driver,&cpuidle_dev[0],999)==0);
        check(cpuidle_enter_s2idle(&apple_idle_driver,&cpuidle_dev[0],1000)==1);
        reset("apple,t8140");apple_cpuidle_probe(&pdev);apple_idle_driver.states[1].exit_latency_ns=0;
        check(find_deepest_state(&apple_idle_driver,&cpuidle_dev[0],100000,0,true)==0);
        reset("apple,t8140");apple_cpuidle_probe(&pdev);apple_idle_driver.states[1].flags=CPUIDLE_FLAG_TIMER_STOP;
        check(find_deepest_state(&apple_idle_driver,&cpuidle_dev[0],100000,CPUIDLE_FLAG_TIMER_STOP,false)==0);
        /* The core's leaked-IRQ check, on a state that leaves RCU to the core. */
        reset("apple,t8140");apple_cpuidle_probe(&pdev);faulty_irq=1;
        apple_idle_driver.states[1].enter_s2idle=apple_enter_wfi;apple_idle_driver.states[1].flags=0;
        check(cpuidle_enter_s2idle(&apple_idle_driver,&cpuidle_dev[0],100000)==1);
        check(warnings==1&&tick_freeze_depth==0&&rcu[0]==0&&stopped[0]==0);
    }
    reset("apple,t8140");apple_cpuidle_probe(&pdev);
    for(int i=0;i<apple_idle_driver.state_count;i++)check(apple_idle_driver.states[i].enter(&cpuidle_dev[0],&apple_idle_driver,i)==i);
    check(deep==0&&pm==0);
    /* M1 to M3 keep CPU PD. */
    reset("apple,t8103");apple_cpuidle_probe(&pdev);
    check(apple_idle_driver.state_count==2&&apple_idle_driver.states[1].enter==apple_enter_idle);
    check(apple_idle_driver.states[1].flags==CPUIDLE_FLAG_RCU_IDLE);
    check(find_deepest_state(&apple_idle_driver,&cpuidle_dev[0],100000,0,true)==1);
    check(apple_enter_idle(&cpuidle_dev[0],&apple_idle_driver,1)==1&&deep==1&&pm==0);
    pm_fail=1;check(apple_enter_idle(&cpuidle_dev[0],&apple_idle_driver,1)==-1&&deep==1);pm=0;
    check(cpuidle_enter_s2idle(&apple_idle_driver,&cpuidle_dev[0],100000)==1);
    check(tick_freeze_depth==0&&cpuidle_dev[0].states_usage[1].s2idle_usage==1&&deep==1);pm=0;
    /* A WFI-only M4 part that still probes (it has a cpuidle node): same states as T8140. */
    {
        const char *m="apple,t6041";
        reset(m);check(!apple_cpuidle_probe(&pdev));
        check(apple_idle_driver.state_count==2&&apple_idle_driver.states[1].enter==apple_enter_wfi_park);
        check(apple_idle_driver.states[1].enter_s2idle==apple_enter_wfi_rcu&&apple_idle_driver.states[1].flags==CPUIDLE_FLAG_RCU_IDLE);
        check(find_deepest_state(&apple_idle_driver,&cpuidle_dev[0],100000,0,true)==1);
        check(cpuidle_enter_s2idle(&apple_idle_driver,&cpuidle_dev[0],100000)==1);
        check(local_suspend==1&&local_resume==1&&deep==0&&pm==0&&tick_freeze_depth==0&&!frozen);
    }
    /* T8152 (M6): registers WFI+parking without /psci, yields to cpuidle-psci with /psci. */
    {
        reset("apple,t8152");has_psci=0;has_of_match=0;pdev_registered=0;pdrv_registered=0;
        check(!apple_cpuidle_init());
        check(pdrv_registered==1&&pdev_registered==1);
        check(!apple_cpuidle_probe(&pdev));
        check(apple_idle_driver.state_count==2&&apple_idle_driver.states[1].enter==apple_enter_wfi_park);
        check(apple_idle_driver.states[1].enter_s2idle==apple_enter_wfi_rcu&&apple_idle_driver.states[1].flags==CPUIDLE_FLAG_RCU_IDLE);
        apple_park_ops=&mock_park_ops;cpuidle_dev[0].next_hrtimer=777;
        check(apple_idle_driver.states[1].enter(&cpuidle_dev[0],&apple_idle_driver,1)==1);
        check(park_enter==1&&park_exit==1&&wfi==1);
        check(cpuidle_enter_s2idle(&apple_idle_driver,&cpuidle_dev[0],100000)==1);
        check(local_suspend==1&&local_resume==1&&deep==0&&pm==0&&tick_freeze_depth==0&&!frozen);
        reset("apple,t8152");has_psci=1;has_of_match=0;pdev_registered=0;pdrv_registered=0;
        check(!apple_cpuidle_init());
        check(pdrv_registered==1&&pdev_registered==0);
        has_psci=0;
    }
    reset("apple,t8140");reg_fail=3;check(apple_cpuidle_probe(&pdev)==-5&&unregistered==1);
    for(int i=0;i<6;i++)check(!registered[i]);
    reset("apple,t8140");drv_fail=1;check(apple_cpuidle_probe(&pdev)==-5&&unregistered==0);
    printf("%s: %d assertions passed; actual selector/wrapper/driver/tick bodies, mocked hardware/locks/timekeeping\n",EXPECT_FIXED?"patched":"parent",checks);
    return 0;
}
'''


def s2idle(root):
    apple = (root / 'drivers/cpuidle/cpuidle-apple.c').read_text()
    core = (root / 'drivers/cpuidle/cpuidle.c').read_text()
    driver = (root / 'drivers/cpuidle/driver.c').read_text()
    tick = (root / 'kernel/time/tick-common.c').read_text()
    header = (root / 'include/linux/cpuidle.h').read_text()
    structs = header[header.index('struct cpuidle_state_usage {'):header.index('struct cpuidle_device_kobj;')]
    drvstruct = header[header.index('struct cpuidle_driver {'):header.index('#ifdef CONFIG_CPU_IDLE\n')]
    text = MOCKS.replace('struct cpuidle_device {int cpu;', structs + drvstruct + '\nstruct cpuidle_device {int cpu;')
    text += '\n' + function(driver, '__cpuidle_driver_init') + function(core, 'cpuidle_register')
    text += apple[apple.index('enum idle_state {'):apple.index('asm(')]
    text += function(apple, 'apple_enter_wfi') + function(apple, 'apple_enter_wfi_rcu')
    text += apple[apple.index('#define APPLE_WAIT_MIN_NS'):apple.index('/*\n * Cluster parking hooks')]
    text += function(apple, 'apple_enter_wfi_park') + function(apple, 'apple_enter_idle')
    text += function(apple, 'apple_cpuidle_park_nop') + function(apple, 'apple_cpuidle_park_sync')
    text += apple[apple.index('static struct cpuidle_driver apple_idle_driver ='):apple.index('static int apple_cpuidle_probe')]
    text += function(apple, 'apple_cpuidle_probe')
    text += apple[apple.index('static const struct of_device_id apple_cpuidle_of_match'):apple.index('device_initcall')]
    text += function(tick, 'tick_freeze') + function(tick, 'tick_unfreeze')
    text += function(core, 'find_deepest_state') + function(core, 'enter_s2idle_proper') + function(core, 'cpuidle_enter_s2idle')
    return text + '#define EXPECT_FIXED 1\n' + MAIN
