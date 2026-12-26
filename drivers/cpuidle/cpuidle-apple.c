// SPDX-License-Identifier: GPL-2.0-only OR MIT
/*
 * Copyright The Asahi Linux Contributors
 *
 * CPU idle support for Apple SoCs
 */

#include <linux/bitfield.h>
#include <linux/init.h>
#include <linux/cpuidle.h>
#include <linux/cpu_pm.h>
#include <linux/kernel_stat.h>
#include <linux/log2.h>
#include <linux/math64.h>
#include <linux/minmax.h>
#include <linux/moduleparam.h>
#include <linux/mutex.h>
#include <linux/percpu.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/sched/clock.h>
#include <linux/sched/idle.h>
#include <linux/smp.h>
#include <linux/soc/apple/cpuidle.h>
#include <linux/string.h>
#include <linux/tick.h>
#include <asm/arch_timer.h>
#include <asm/cmpxchg.h>
#include <asm/cpuidle.h>

enum idle_state {
	STATE_WFI,
	STATE_PWRDOWN,
	STATE_COUNT
};

asm(
	".pushsection .cpuidle.text, \"ax\"\n"
	".type apple_cpu_deep_wfi, @function\n"
	"apple_cpu_deep_wfi:\n"
		"str x30, [sp, #-16]!\n"
		"stp x28, x29, [sp, #-16]!\n"
		"stp x26, x27, [sp, #-16]!\n"
		"stp x24, x25, [sp, #-16]!\n"
		"stp x22, x23, [sp, #-16]!\n"
		"stp x20, x21, [sp, #-16]!\n"
		"stp x18, x19, [sp, #-16]!\n"

		"mrs x0, s3_5_c15_c5_0\n"
		"orr x0, x0, #(3L << 24)\n"
		"msr s3_5_c15_c5_0, x0\n"

	"1:\n"
		"dsb sy\n"
		"wfi\n"

		"mrs x0, ISR_EL1\n"
		"cbz x0, 1b\n"

		"mrs x0, s3_5_c15_c5_0\n"
		"bic x0, x0, #(1L << 24)\n"
		"msr s3_5_c15_c5_0, x0\n"

		"ldp x18, x19, [sp], #16\n"
		"ldp x20, x21, [sp], #16\n"
		"ldp x22, x23, [sp], #16\n"
		"ldp x24, x25, [sp], #16\n"
		"ldp x26, x27, [sp], #16\n"
		"ldp x28, x29, [sp], #16\n"
		"ldr x30, [sp], #16\n"

		"ret\n"
	".popsection\n"
);

void apple_cpu_deep_wfi(void);

static __cpuidle int apple_enter_wfi(struct cpuidle_device *dev, struct cpuidle_driver *drv, int index)
{
	cpu_do_idle();
	return index;
}

/* WFI in a state with CPUIDLE_FLAG_RCU_IDLE. */
static __cpuidle int apple_enter_wfi_rcu(struct cpuidle_device *dev,
					 struct cpuidle_driver *drv, int index)
{
	ct_cpuidle_enter();
	cpu_do_idle();
	ct_cpuidle_exit();
	return index;
}

/*
 * From M4 on WFI power-gates the core, and waking it takes 2.4 to 3.5 us on
 * T6050. Many idle periods end sooner than gating is worth, so the CPU first
 * waits awake: for up to 100 us while its idle periods are shorter than that,
 * and for less, down to not at all, while they are longer. The limit covers a
 * read from the internal SSD.
 */
#define APPLE_WAIT_MIN_NS	(10 * NSEC_PER_USEC)
#define APPLE_WAIT_MAX_NS	(100 * NSEC_PER_USEC)

static DEFINE_PER_CPU(u64, apple_wait_ns);

/*
 * Off at boot, idle CPUs have the two WFI states from before the wait. Turned
 * off later, only the wait before the WFI ends: the states are set at boot.
 */
static bool wait_awake = true;
module_param(wait_awake, bool, 0644);
MODULE_PARM_DESC(wait_awake,
		 "M4 and later: wait awake for up to 100 us before power-gating a core (default: on)");

/*
 * Timer events that end each WFE of such a wait, in the form CNTKCTL_EL1 takes
 * them. The usual ones are 100 us apart, and WFET can lose registers from M4 on.
 */
#define APPLE_WFE_MAX_US	8

static u32 apple_wfe_events __read_mostly;

static void apple_init_wfe_events(void)
{
	u64 cycles = div_u64((u64)arch_timer_get_rate() * APPLE_WFE_MAX_US,
			     USEC_PER_SEC);

	/* Bit n of the counter rises once in 2^(n + 1) cycles. */
	apple_wfe_events = ARCH_TIMER_VIRT_EVT_EN |
			   FIELD_PREP(ARCH_TIMER_EVT_TRIGGER_MASK,
				      clamp(ilog2(cycles) - 1, 0, 15));
}

/*
 * Wait in WFE, with interrupts on, for up to @limit_ns. The core stays powered,
 * and a CPU with work for this one sets TIF_NEED_RESCHED, which ends the WFE,
 * instead of sending an interrupt.
 *
 * An interrupt ends the wait too, even one that leaves no work: it may have
 * queued a timer, and only the idle loop reprograms the tick for that.
 *
 * Return: true if the CPU has to go back to the idle loop.
 */
static __cpuidle bool apple_wait_awake(u64 limit_ns)
{
	unsigned long *flags = &current_thread_info()->flags;
	unsigned long irqs = raw_cpu_read(kstat.irqs_sum);
	u64 start = local_clock_noinstr();
	u32 cntkctl = arch_timer_get_cntkctl();
	unsigned long val;

	arch_timer_set_cntkctl((cntkctl & ~(ARCH_TIMER_EVT_TRIGGER_MASK |
					    ARCH_TIMER_EVT_INTERVAL_SCALE)) |
			       apple_wfe_events);

	raw_local_irq_enable();
	if (!current_set_polling_and_test()) {
		while (raw_cpu_read(kstat.irqs_sum) == irqs &&
		       local_clock_noinstr() - start < limit_ns) {
			val = READ_ONCE(*flags);
			if (val & _TIF_NEED_RESCHED)
				break;
			__cmpwait_relaxed(flags, val);
		}
	}
	raw_local_irq_disable();

	arch_timer_set_cntkctl(cntkctl);

	/*
	 * Whoever saw the polling flag has sent no interrupt, so look for work
	 * again now that the flag is clear.
	 */
	return current_clr_polling_and_test() ||
	       raw_cpu_read(kstat.irqs_sum) != irqs;
}

/* Wait awake and never power-gate the core. */
static __cpuidle int apple_enter_wfe(struct cpuidle_device *dev,
				     struct cpuidle_driver *drv, int index)
{
	dev->poll_time_limit = !apple_wait_awake(cpuidle_poll_time(drv, dev));
	return index;
}

/*
 * The wait before a WFI in a state with CPUIDLE_FLAG_RCU_IDLE.
 *
 * Return: true if the CPU has to go back to the idle loop instead of the WFI.
 */
static __cpuidle bool apple_wait_first(struct cpuidle_device *dev)
{
	u64 wait = raw_cpu_read(apple_wait_ns);
	bool done;

	if (dev->last_residency_ns < APPLE_WAIT_MAX_NS)
		wait = clamp(2 * wait, APPLE_WAIT_MIN_NS, APPLE_WAIT_MAX_NS);
	else
		wait = wait > APPLE_WAIT_MIN_NS ? wait / 2 : 0;
	raw_cpu_write(apple_wait_ns, wait);

	if (!wait)
		return false;

	ct_cpuidle_enter();
	done = apple_wait_awake(wait);
	ct_cpuidle_exit();

	return done;
}

/*
 * Cluster parking hooks, see <linux/soc/apple/cpuidle.h>. They belong to the
 * cpufreq driver, which may be a module. A CPU runs @enter, its WFI and @exit
 * with interrupts off from start to end, so a CPU that takes an interrupt is
 * outside the hooks, and reads anything stored before it was sent the next
 * time it idles: apple_cpuidle_park_sync() waits for that.
 */
static const struct apple_cpuidle_park_ops *apple_park_ops;
static DEFINE_MUTEX(apple_park_lock);

/* WFI after a wait awake, calling the parking hooks around the WFI. */
static __cpuidle int apple_enter_wfi_park(struct cpuidle_device *dev,
					  struct cpuidle_driver *drv, int index)
{
	const struct apple_cpuidle_park_ops *ops;
	void *cookie = NULL;

	/* The core was never gated, so count this as the state that waits. */
	if (READ_ONCE(wait_awake) && apple_wait_first(dev)) {
		dev->poll_time_limit = false;
		return STATE_WFI;
	}

	instrumentation_begin();
	/* Pairs with the release in apple_cpuidle_set_park_ops(). */
	ops = smp_load_acquire(&apple_park_ops);
	if (ops)
		cookie = ops->enter(dev->cpu, READ_ONCE(dev->next_hrtimer),
				    cpuidle_governor_latency_req(dev->cpu));
	instrumentation_end();

	apple_enter_wfi_rcu(dev, drv, index);

	if (cookie) {
		instrumentation_begin();
		ops->exit(cookie);
		instrumentation_end();
	}

	return index;
}

/**
 * apple_cpuidle_set_park_ops - set the cluster parking hooks
 * @ops: the hooks, see <linux/soc/apple/cpuidle.h>
 *
 * Return: 0, or -EBUSY if hooks are set already.
 */
int apple_cpuidle_set_park_ops(const struct apple_cpuidle_park_ops *ops)
{
	guard(mutex)(&apple_park_lock);
	if (apple_park_ops)
		return -EBUSY;
	/* Pairs with the acquire in apple_enter_wfi_park(). */
	smp_store_release(&apple_park_ops, ops);
	return 0;
}
EXPORT_SYMBOL_GPL(apple_cpuidle_set_park_ops);

static void apple_cpuidle_park_nop(void *info)
{
}

/**
 * apple_cpuidle_park_sync - wait for some CPUs to leave the parking hooks
 * @cpus: the CPUs to wait for
 *
 * Interrupts each online CPU of @cpus and returns once it has taken the
 * interrupt. A CPU between the hooks takes it only once it has called @exit,
 * and the next time it idles, its @enter reads what the caller stored before
 * the call. A CPU in WFI wakes for it, so the wait is bounded. Offline CPUs
 * are outside the hooks; the caller keeps them from coming online, or stores
 * before they do.
 */
void apple_cpuidle_park_sync(const struct cpumask *cpus)
{
	on_each_cpu_mask(cpus, apple_cpuidle_park_nop, NULL, true);
}
EXPORT_SYMBOL_GPL(apple_cpuidle_park_sync);

/**
 * apple_cpuidle_next_hrtimer - return the local CPU's next timer expiry
 *
 * Called with interrupts disabled from the cluster parking enter hook after
 * cancelling a local hrtimer so the hook can observe the reprogrammed
 * clockevent expiry.
 */
ktime_t apple_cpuidle_next_hrtimer(void)
{
	return tick_nohz_get_next_hrtimer();
}
EXPORT_SYMBOL_GPL(apple_cpuidle_next_hrtimer);

/**
 * apple_cpuidle_clear_park_ops - clear the cluster parking hooks
 * @ops: the hooks given to apple_cpuidle_set_park_ops()
 *
 * Returns once no CPU is between the two hooks of @ops, and none calls them
 * again.
 */
void apple_cpuidle_clear_park_ops(const struct apple_cpuidle_park_ops *ops)
{
	scoped_guard(mutex, &apple_park_lock) {
		if (apple_park_ops != ops)
			return;
		WRITE_ONCE(apple_park_ops, NULL);
	}
	apple_cpuidle_park_sync(cpu_possible_mask);
}
EXPORT_SYMBOL_GPL(apple_cpuidle_clear_park_ops);

static __cpuidle int apple_enter_idle(struct cpuidle_device *dev, struct cpuidle_driver *drv, int index)
{
	/*
	 * Deep WFI will clobber FP state, among other things.
	 * The CPU PM notifier will take care of saving that and anything else
	 * that needs to be notified of the CPU powering down.
	 */
	if (cpu_pm_enter())
		return -1;

	ct_cpuidle_enter();

	switch(index) {
	case STATE_PWRDOWN:
		apple_cpu_deep_wfi();
		break;
	default:
		WARN_ON(1);
		break;
	}

	ct_cpuidle_exit();

	cpu_pm_exit();

	return index;
}

static struct cpuidle_driver apple_idle_driver = {
	.name = "apple_idle",
	.owner = THIS_MODULE,
	.states = {
		[STATE_WFI] = {
			.enter			= apple_enter_wfi,
			.enter_s2idle		= apple_enter_wfi,
			.exit_latency		= 1,
			.target_residency	= 1,
			.power_usage            = UINT_MAX,
			.name			= "WFI",
			.desc			= "CPU clock-gated",
			.flags			= 0,
		},
		/*
		 * The cluster only grants its top P-states while few of its
		 * cores are out of this state: a core idling in WFI counts as
		 * active. With a 10 ms residency the governor almost never
		 * picked CPU PD on busy systems, so a single busy M2 P core saw
		 * 2-3 "active" WFI siblings and was held at 2208-2724 MHz
		 * instead of 3204 MHz. 100 us is where the grant and the idle
		 * cluster power stop improving on T8112; shorter only adds
		 * wake latency.
		 *
		 * The exit latency is the measured cost of waking from this
		 * state over WFI: on T8112 the cyclictest p99 delta was 13-17 us
		 * on a P core and 18-26 us on an E core. PM QoS and the
		 * governor's latency limit compare against it.
		 */
		[STATE_PWRDOWN] = {
			.enter			= apple_enter_idle,
			.enter_s2idle		= apple_enter_idle,
			.exit_latency		= 30,
			.target_residency	= 100,
			.power_usage            = 0,
			.name			= "CPU PD",
			.desc			= "CPU/cluster powered down",
			.flags			= CPUIDLE_FLAG_RCU_IDLE,
		},
	},
	.safe_state_index = STATE_WFI,
	.state_count = STATE_COUNT,
};

/* SoCs whose CYC_OVRD the OS can write: M1 to M3. */
static const char *const apple_cyc_ovrd_machines[] = {
	"apple,t8103", "apple,t6000", "apple,t6001", "apple,t6002",
	"apple,t8112", "apple,t6020", "apple,t6021", "apple,t6022",
	"apple,t8122", "apple,t6030", "apple,t6031", "apple,t6032",
	"apple,t6034",
	NULL
};

static int apple_cpuidle_probe(struct platform_device *pdev)
{
	/*
	 * CPU PD writes CYC_OVRD, which only M1 to M3 let the OS write. From
	 * M4 on it is locked and the write is undefined, and WFI already
	 * power-gates an idle core. Index 1 uses WFI there: the generic s2idle
	 * selector skips fallback index 0, otherwise tick_freeze() and
	 * timekeeping suspension are never reached. Index 0 waits awake, for a
	 * timer that is about to fire and for a CPU latency limit that is
	 * shorter than waking a gated core.
	 *
	 * Index 1 waits awake first and calls the cluster parking hooks, which
	 * need RCU watching: it leaves RCU itself. Its s2idle entry is plain
	 * WFI.
	 */
	if (!of_machine_compatible_match(apple_cyc_ovrd_machines)) {
		struct cpuidle_state *wait = &apple_idle_driver.states[STATE_WFI];
		struct cpuidle_state *state = &apple_idle_driver.states[STATE_PWRDOWN];

		apple_init_wfe_events();

		*state = *wait;
		state->enter = apple_enter_wfi_park;
		state->enter_s2idle = apple_enter_wfi_rcu;
		state->flags = CPUIDLE_FLAG_RCU_IDLE;
		if (wait_awake) {
			state->exit_latency = 3;
			state->target_residency = 5;
			strscpy(state->desc, "CPU power-gated");

			wait->enter = apple_enter_wfe;
			wait->exit_latency = 0;
			wait->target_residency = 0;
			strscpy(wait->name, "WFE");
			strscpy(wait->desc, "CPU waits awake");
			wait->flags = CPUIDLE_FLAG_POLLING;
		}
	}

	return cpuidle_register(&apple_idle_driver, NULL);
}

static const struct of_device_id apple_cpuidle_of_match[] = {
	{ .compatible = "apple,t6041-cpuidle" },
	{ .compatible = "apple,t8132-cpuidle" },
	{ .compatible = "apple,t8140-cpuidle" },
	{ }
};

static struct platform_driver apple_cpuidle_driver = {
	.driver = {
		.name = "cpuidle-apple",
		.of_match_table = apple_cpuidle_of_match,
	},
	.probe = apple_cpuidle_probe,
};

static int __init apple_cpuidle_init(void)
{
	struct platform_device *pdev;
	struct device_node *np;
	int ret;

	ret = platform_driver_register(&apple_cpuidle_driver);
	if (ret)
		return ret;

	/* DT-described systems are populated by the OF platform code. */
	np = of_find_matching_node(NULL, apple_cpuidle_of_match);
	if (np) {
		of_node_put(np);
		return 0;
	}

	if (!of_machine_is_compatible("apple,arm-platform"))
		return 0;

	/*
	 * The M1 to M3 machines (CPU PD) plus the M4-and-later ones that load
	 * the driver for its WFI state. The device-tree parts above are matched
	 * by their cpuidle node instead.
	 */
	if (!of_machine_compatible_match(apple_cyc_ovrd_machines) &&
	    !of_machine_is_compatible("apple,t6050") &&
	    !of_machine_is_compatible("apple,t8140") &&
	    !of_machine_is_compatible("apple,t8142") &&
	    !of_machine_is_compatible("apple,t8152"))
		return 0;

	/*
	 * T8142 and T8152 under aura's PSCI monitor idle through cpuidle-psci.
	 * Raw aura has no /psci node and would otherwise have no cpuidle
	 * driver, leaving idle cluster parking inactive and preventing s2idle
	 * from freezing the tick.
	 */
	if (of_machine_is_compatible("apple,t8142") ||
	    of_machine_is_compatible("apple,t8152")) {
		np = of_find_node_by_path("/psci");
		if (np) {
			of_node_put(np);
			return 0;
		}
	}

	pdev = platform_device_register_simple("cpuidle-apple", -1, NULL, 0);
	if (IS_ERR(pdev)) {
		platform_driver_unregister(&apple_cpuidle_driver);
		return PTR_ERR(pdev);
	}

	return 0;
}
device_initcall(apple_cpuidle_init);
