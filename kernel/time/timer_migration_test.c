// SPDX-License-Identifier: GPL-2.0-only
/*
 * KUnit tests for the timer migration hierarchy
 *
 * The tests use a private hierarchy with fake CPUs. Nothing expires there, only
 * the walks of the CPUs through the hierarchy are executed. A tracepoint probe
 * runs another CPU in the middle of a walk to test races.
 *
 *            top
 *         /       \
 *    group[0]   group[1]
 *    /     \       |
 *  cpu[0] cpu[1] cpu[2]
 */
#include <kunit/test.h>

#define TMT_CPUS	3
#define T1		(1 * NSEC_PER_SEC)
#define T2		(2 * NSEC_PER_SEC)
#define T3		(3 * NSEC_PER_SEC)

struct tmt {
	struct tmigr_group	top;
	struct tmigr_group	group[2];
	struct tmigr_cpu	cpu[TMT_CPUS];
	struct tmigr_group	*race_group;
	void			(*race_fn)(struct tmt *t);
	bool			race_fired;
};

/* See tmigr_cpu_activate() */
static void tmt_active(struct tmigr_cpu *tmc)
{
	guard(raw_spinlock_irqsave)(&tmc->lock);
	tmc->idle = false;
	__tmigr_cpu_activate(tmc);
}

/* See tmigr_cpu_deactivate() */
static u64 tmt_idle(struct tmigr_cpu *tmc, u64 nextexp)
{
	guard(raw_spinlock_irqsave)(&tmc->lock);
	WRITE_ONCE(tmc->wakeup, __tmigr_cpu_deactivate(tmc, nextexp));
	tmc->idle = true;
	return tmc->wakeup;
}

/* See tmigr_cpu_new_timer() */
static u64 tmt_new_timer(struct tmigr_cpu *tmc, u64 nextexp)
{
	guard(raw_spinlock_irqsave)(&tmc->lock);
	WRITE_ONCE(tmc->wakeup, tmigr_new_timer(tmc, nextexp));
	return tmc->wakeup;
}

/* The end of tmigr_handle_remote() on an idle CPU */
static u64 tmt_softirq(struct tmigr_cpu *tmc)
{
	guard(raw_spinlock_irqsave)(&tmc->lock);
	WRITE_ONCE(tmc->wakeup, tmigr_idle_wakeup(tmc));
	return tmc->wakeup;
}

static void tmt_race_probe(void *data, struct tmigr_group *group,
			   union tmigr_state state, u32 childmask)
{
	struct tmt *t = data;

	/* Only the test CPU visits the private group and accesses race_fired. */
	if (group != t->race_group || t->race_fired)
		return;

	t->race_fired = true;
	t->race_fn(t);
}

static void tmt_race_exit(void *data)
{
	unregister_trace_tmigr_group_set_cpu_inactive(tmt_race_probe, data);
	tracepoint_synchronize_unregister();
}

/*
 * Calls @fn in the next walk of a CPU which goes idle, after the state of @group
 * is updated and before the events are updated.
 */
static void tmt_race(struct kunit *test, struct tmigr_group *group,
		     void (*fn)(struct tmt *t))
{
	struct tmt *t = test->priv;

	t->race_group = group;
	t->race_fn = fn;
	if (!IS_ENABLED(CONFIG_TRACEPOINTS))
		kunit_skip(test, "Tracepoints are not available");
	KUNIT_ASSERT_EQ(test, register_trace_tmigr_group_set_cpu_inactive(tmt_race_probe, t), 0);
	KUNIT_ASSERT_EQ(test, kunit_add_action_or_reset(test, tmt_race_exit, t), 0);
}

static void tmt_cpu1_idle(struct tmt *t)
{
	tmt_idle(&t->cpu[1], KTIME_MAX);
}

/* The group gets idle before the event of a CPU is enqueued. */
static void tmigr_test_idle_race(struct kunit *test)
{
	struct tmt *t = test->priv;

	tmt_idle(&t->cpu[2], KTIME_MAX);

	tmt_race(test, &t->group[0], tmt_cpu1_idle);
	KUNIT_EXPECT_EQ(test, tmt_idle(&t->cpu[0], T1), T1);
	KUNIT_EXPECT_TRUE(test, t->race_fired);
	KUNIT_EXPECT_EQ(test, t->top.next_expiry, T1);
}

/* A CPU gets a new timer while another CPU expires its timers. */
static void tmigr_test_remote_race(struct kunit *test)
{
	struct tmt *t = test->priv;
	struct tmigr_cpu *tmc = &t->cpu[0];
	struct tmigr_walk data = {
		.nextexp	= T1,
		.firstexp	= KTIME_MAX,
		.evt		= &tmc->cpuevt,
		.remote		= true,
	};

	tmt_idle(&t->cpu[1], KTIME_MAX);
	tmt_idle(&t->cpu[2], KTIME_MAX);

	tmc->remote = true;
	tmt_idle(tmc, KTIME_MAX);
	KUNIT_EXPECT_EQ(test, tmt_new_timer(tmc, T1), KTIME_MAX);

	/* The other CPU continues, see tmigr_handle_remote_cpu() */
	scoped_guard(raw_spinlock_irqsave, &tmc->lock) {
		walk_groups(&tmigr_new_timer_up, &data, tmc);
		tmc->remote = false;
	}
	KUNIT_EXPECT_EQ(test, t->top.next_expiry, T1);
	KUNIT_EXPECT_EQ(test, tmt_softirq(&t->cpu[2]), T1);
}

/* An idle CPU is not armed as long as another CPU is active. */
static void tmigr_test_active_migrator(struct kunit *test)
{
	struct tmt *t = test->priv;

	KUNIT_EXPECT_EQ(test, tmt_idle(&t->cpu[2], T1), KTIME_MAX);
	KUNIT_EXPECT_EQ(test, tmt_softirq(&t->cpu[2]), KTIME_MAX);
	KUNIT_EXPECT_EQ(test, tmt_new_timer(&t->cpu[2], T2), KTIME_MAX);
}

/* cpu[0] goes idle last and is armed for the timer of cpu[1]. */
static void tmt_all_idle(struct kunit *test)
{
	struct tmt *t = test->priv;

	KUNIT_EXPECT_EQ(test, tmt_idle(&t->cpu[1], T2), KTIME_MAX);
	KUNIT_EXPECT_EQ(test, tmt_idle(&t->cpu[2], KTIME_MAX), KTIME_MAX);
	KUNIT_EXPECT_EQ(test, tmt_idle(&t->cpu[0], KTIME_MAX), T2);
}

/* Other CPUs are not armed when the waker is armed in time. */
static void tmigr_test_single_waker(struct kunit *test)
{
	struct tmt *t = test->priv;

	tmt_all_idle(test);

	KUNIT_EXPECT_EQ(test, tmt_softirq(&t->cpu[1]), KTIME_MAX);
	KUNIT_EXPECT_EQ(test, tmt_new_timer(&t->cpu[2], T3), KTIME_MAX);
	tmt_active(&t->cpu[2]);
	KUNIT_EXPECT_EQ(test, tmt_idle(&t->cpu[2], T3), KTIME_MAX);
	KUNIT_EXPECT_EQ(test, tmt_softirq(&t->cpu[0]), T2);
}

/* A CPU with an earlier timer becomes the waker. */
static void tmigr_test_earlier_timer(struct kunit *test)
{
	struct tmt *t = test->priv;

	tmt_all_idle(test);

	KUNIT_EXPECT_EQ(test, tmt_new_timer(&t->cpu[2], T1), T1);
	KUNIT_EXPECT_EQ(test, tmt_softirq(&t->cpu[0]), KTIME_MAX);
}

/* A waker which was active in between is not armed anymore. */
static void tmigr_test_active_waker(struct kunit *test)
{
	struct tmt *t = test->priv;

	tmt_all_idle(test);

	tmt_active(&t->cpu[0]);
	tmt_active(&t->cpu[2]);
	KUNIT_EXPECT_EQ(test, tmt_idle(&t->cpu[0], KTIME_MAX), KTIME_MAX);
	KUNIT_EXPECT_EQ(test, tmt_idle(&t->cpu[2], KTIME_MAX), T2);
}

static void tmt_cpu0_softirq(struct tmt *t)
{
	tmt_softirq(&t->cpu[0]);
}

/* The waker is disarmed, but the last active CPU is about to go idle. */
static void tmigr_test_disarm_before_idle(struct kunit *test)
{
	struct tmt *t = test->priv;

	tmt_all_idle(test);
	tmt_active(&t->cpu[2]);

	/* The top level group is still active */
	tmt_race(test, &t->group[1], tmt_cpu0_softirq);
	KUNIT_EXPECT_EQ(test, tmt_idle(&t->cpu[2], T3), T2);
	KUNIT_EXPECT_TRUE(test, t->race_fired);
	KUNIT_EXPECT_EQ(test, t->cpu[0].wakeup, KTIME_MAX);
}

/* The waker stays armed when the last active CPU already relies on it. */
static void tmigr_test_disarm_after_idle(struct kunit *test)
{
	struct tmt *t = test->priv;

	tmt_all_idle(test);
	tmt_active(&t->cpu[2]);

	tmt_race(test, &t->top, tmt_cpu0_softirq);
	KUNIT_EXPECT_EQ(test, tmt_idle(&t->cpu[2], T3), KTIME_MAX);
	KUNIT_EXPECT_TRUE(test, t->race_fired);
	KUNIT_EXPECT_EQ(test, t->cpu[0].wakeup, T2);
}

/* A CPU with a lower capacity takes over the role of the waker and keeps it. */
static void tmigr_test_capacity(struct kunit *test)
{
	unsigned int cpu, small = cpumask_first(cpu_possible_mask), big = small;
	struct tmt *t = test->priv;

	for_each_possible_cpu(cpu) {
		if (arch_scale_cpu_capacity(cpu) < arch_scale_cpu_capacity(small))
			small = cpu;
		if (arch_scale_cpu_capacity(cpu) > arch_scale_cpu_capacity(big))
			big = cpu;
	}
	if (small == big)
		kunit_skip(test, "All CPUs have the same capacity");

	t->cpu[0].cpuevt.cpu = big;
	t->cpu[1].cpuevt.cpu = big;
	t->cpu[2].cpuevt.cpu = small;

	tmt_all_idle(test);

	tmt_active(&t->cpu[2]);
	KUNIT_EXPECT_EQ(test, tmt_idle(&t->cpu[2], KTIME_MAX), T2);
	KUNIT_EXPECT_EQ(test, tmt_softirq(&t->cpu[0]), KTIME_MAX);

	/* The large CPU is only armed for the earlier timer */
	KUNIT_EXPECT_EQ(test, tmt_new_timer(&t->cpu[0], T1), T1);
	KUNIT_EXPECT_EQ(test, tmt_new_timer(&t->cpu[0], T3), KTIME_MAX);
	KUNIT_EXPECT_EQ(test, tmt_softirq(&t->cpu[2]), T2);
}

static int tmigr_test_init(struct kunit *test)
{
	static struct lock_class_key key[TMT_CPUS];
	struct tmt *t;

	if (!tmigr_hierarchy_levels)
		kunit_skip(test, "Timer migration is not used");

	t = kunit_kzalloc(test, sizeof(*t), GFP_KERNEL);
	KUNIT_ASSERT_NOT_NULL(test, t);
	test->priv = t;

	/* Systems with a few CPUs have a single level, so use level 0 for all */
	tmigr_init_group(&t->top, 0, NUMA_NO_NODE);
	t->top.groupmask = BIT(0);

	for (int i = 0; i < ARRAY_SIZE(t->group); i++) {
		tmigr_init_group(&t->group[i], 0, NUMA_NO_NODE);
		t->group[i].groupmask = BIT(i);
		t->group[i].parent = &t->top;
	}

	for (int i = 0; i < TMT_CPUS; i++) {
		struct tmigr_cpu *tmc = &t->cpu[i];

		raw_spin_lock_init(&tmc->lock);
		/* The probe locks a CPU while another one is locked */
		lockdep_set_class(&tmc->lock, &key[i]);
		timerqueue_init(&tmc->cpuevt.nextevt);
		tmc->cpuevt.nextevt.expires = KTIME_MAX;
		tmc->cpuevt.cpu = cpumask_first(cpu_possible_mask);
		tmc->tmgroup = &t->group[i / 2];
		tmc->groupmask = BIT(i % 2);
		tmc->available = true;
		tmt_active(tmc);
	}

	return 0;
}

static struct kunit_case tmigr_test_cases[] = {
	KUNIT_CASE(tmigr_test_idle_race),
	KUNIT_CASE(tmigr_test_remote_race),
	KUNIT_CASE(tmigr_test_active_migrator),
	KUNIT_CASE(tmigr_test_single_waker),
	KUNIT_CASE(tmigr_test_earlier_timer),
	KUNIT_CASE(tmigr_test_active_waker),
	KUNIT_CASE(tmigr_test_disarm_before_idle),
	KUNIT_CASE(tmigr_test_disarm_after_idle),
	KUNIT_CASE(tmigr_test_capacity),
	{}
};

static struct kunit_suite tmigr_test_suite = {
	.name		= "timer_migration",
	.init		= tmigr_test_init,
	.test_cases	= tmigr_test_cases,
};

kunit_test_suite(tmigr_test_suite);
