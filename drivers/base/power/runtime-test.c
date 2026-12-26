// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright 2025 Google, Inc.
 */

#include <linux/cleanup.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>
#include <linux/workqueue.h>
#include <kunit/device.h>
#include <kunit/test.h>

#define DEVICE_NAME "pm_runtime_test_device"

static void pm_runtime_depth_test(struct kunit *test)
{
	struct device *dev = kunit_device_register(test, DEVICE_NAME);

	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, dev);

	pm_runtime_enable(dev);

	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));
	KUNIT_EXPECT_EQ(test, 0, pm_runtime_get_sync(dev));
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(dev));
	KUNIT_EXPECT_EQ(test, 1, pm_runtime_get_sync(dev)); /* "already active" */
	KUNIT_EXPECT_EQ(test, 0, pm_runtime_put_sync(dev));
	KUNIT_EXPECT_EQ(test, 0, pm_runtime_put_sync(dev));
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));
}

/* Test pm_runtime_put() and friends when already suspended. */
static void pm_runtime_already_suspended_test(struct kunit *test)
{
	struct device *dev = kunit_device_register(test, DEVICE_NAME);

	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, dev);

	pm_runtime_enable(dev);
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));

	pm_runtime_get_noresume(dev);
	KUNIT_EXPECT_EQ(test, 1, pm_runtime_put_sync(dev));

	KUNIT_EXPECT_EQ(test, 1, pm_runtime_suspend(dev));
	KUNIT_EXPECT_EQ(test, 1, pm_runtime_autosuspend(dev));
	KUNIT_EXPECT_EQ(test, 1, pm_request_autosuspend(dev));

	pm_runtime_get_noresume(dev);
	KUNIT_EXPECT_EQ(test, 1, pm_runtime_put_sync_autosuspend(dev));

	pm_runtime_get_noresume(dev);
	pm_runtime_put_autosuspend(dev);

	/* Grab 2 refcounts */
	pm_runtime_get_noresume(dev);
	pm_runtime_get_noresume(dev);
	/* The first put() sees usage_count 1 */
	KUNIT_EXPECT_EQ(test, 0, pm_runtime_put_sync_autosuspend(dev));
	/* The second put() sees usage_count 0 but tells us "already suspended". */
	KUNIT_EXPECT_EQ(test, 1, pm_runtime_put_sync_autosuspend(dev));

	/* Should have remained suspended the whole time. */
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));
}

static void pm_runtime_idle_test(struct kunit *test)
{
	struct device *dev = kunit_device_register(test, DEVICE_NAME);

	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, dev);

	pm_runtime_enable(dev);

	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));
	KUNIT_EXPECT_EQ(test, 0, pm_runtime_get_sync(dev));
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(dev));
	KUNIT_EXPECT_EQ(test, -EAGAIN, pm_runtime_idle(dev));
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(dev));
	pm_runtime_put_noidle(dev);
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(dev));
	KUNIT_EXPECT_EQ(test, 0, pm_runtime_idle(dev));
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));
	KUNIT_EXPECT_EQ(test, -EAGAIN, pm_runtime_idle(dev));
	KUNIT_EXPECT_EQ(test, -EAGAIN, pm_request_idle(dev));
}

static void pm_runtime_disabled_test(struct kunit *test)
{
	struct device *dev = kunit_device_register(test, DEVICE_NAME);

	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, dev);

	/* Never called pm_runtime_enable() */
	KUNIT_EXPECT_FALSE(test, pm_runtime_enabled(dev));

	/* "disabled" is treated as "active" */
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(dev));
	KUNIT_EXPECT_FALSE(test, pm_runtime_suspended(dev));

	/*
	 * Note: these "fail", but they still acquire/release refcounts, so
	 * keep them balanced.
	 */
	KUNIT_EXPECT_EQ(test, -EACCES, pm_runtime_get(dev));
	pm_runtime_put(dev);

	KUNIT_EXPECT_EQ(test, -EACCES, pm_runtime_get_sync(dev));
	KUNIT_EXPECT_EQ(test, -EACCES, pm_runtime_put_sync(dev));

	KUNIT_EXPECT_EQ(test, -EACCES, pm_runtime_get(dev));
	pm_runtime_put_autosuspend(dev);

	KUNIT_EXPECT_EQ(test, -EACCES, pm_runtime_resume_and_get(dev));
	KUNIT_EXPECT_EQ(test, -EACCES, pm_runtime_idle(dev));
	KUNIT_EXPECT_EQ(test, -EACCES, pm_request_idle(dev));
	KUNIT_EXPECT_EQ(test, -EACCES, pm_request_resume(dev));
	KUNIT_EXPECT_EQ(test, -EACCES, pm_request_autosuspend(dev));
	KUNIT_EXPECT_EQ(test, -EACCES, pm_runtime_suspend(dev));
	KUNIT_EXPECT_EQ(test, -EACCES, pm_runtime_resume(dev));
	KUNIT_EXPECT_EQ(test, -EACCES, pm_runtime_autosuspend(dev));

	/* Still disabled */
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(dev));
	KUNIT_EXPECT_FALSE(test, pm_runtime_enabled(dev));
}

static void pm_runtime_error_test(struct kunit *test)
{
	struct device *dev = kunit_device_register(test, DEVICE_NAME);

	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, dev);

	pm_runtime_enable(dev);
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));

	/* Fake a .runtime_resume() error */
	dev->power.runtime_error = -EIO;

	/*
	 * Note: these "fail", but they still acquire/release refcounts, so
	 * keep them balanced.
	 */
	KUNIT_EXPECT_EQ(test, -EINVAL, pm_runtime_get(dev));
	pm_runtime_put(dev);

	KUNIT_EXPECT_EQ(test, -EINVAL, pm_runtime_get_sync(dev));
	KUNIT_EXPECT_EQ(test, -EINVAL, pm_runtime_put_sync(dev));

	KUNIT_EXPECT_EQ(test, -EINVAL, pm_runtime_get(dev));
	pm_runtime_put_autosuspend(dev);

	KUNIT_EXPECT_EQ(test, -EINVAL, pm_runtime_get(dev));
	KUNIT_EXPECT_EQ(test, -EINVAL, pm_runtime_put_sync_autosuspend(dev));

	KUNIT_EXPECT_EQ(test, -EINVAL, pm_runtime_resume_and_get(dev));
	KUNIT_EXPECT_EQ(test, -EINVAL, pm_runtime_idle(dev));
	KUNIT_EXPECT_EQ(test, -EINVAL, pm_request_idle(dev));
	KUNIT_EXPECT_EQ(test, -EINVAL, pm_request_resume(dev));
	KUNIT_EXPECT_EQ(test, -EINVAL, pm_request_autosuspend(dev));
	KUNIT_EXPECT_EQ(test, -EINVAL, pm_runtime_suspend(dev));
	KUNIT_EXPECT_EQ(test, -EINVAL, pm_runtime_resume(dev));
	KUNIT_EXPECT_EQ(test, -EINVAL, pm_runtime_autosuspend(dev));

	/* Error is still pending */
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));
	KUNIT_EXPECT_EQ(test, -EIO, dev->power.runtime_error);
	/* Clear error */
	KUNIT_EXPECT_EQ(test, 0, pm_runtime_set_suspended(dev));
	KUNIT_EXPECT_EQ(test, 0, dev->power.runtime_error);
	/* Still suspended */
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));

	KUNIT_EXPECT_EQ(test, 0, pm_runtime_get(dev));
	pm_runtime_barrier(dev);
	pm_runtime_put(dev);
	pm_runtime_suspend(dev); /* flush the put(), to suspend */
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));

	KUNIT_EXPECT_EQ(test, 0, pm_runtime_get_sync(dev));
	KUNIT_EXPECT_EQ(test, 0, pm_runtime_put_sync(dev));

	KUNIT_EXPECT_EQ(test, 0, pm_runtime_get_sync(dev));
	pm_runtime_put_autosuspend(dev);

	KUNIT_EXPECT_EQ(test, 0, pm_runtime_resume_and_get(dev));

	/*
	 * The following should all return -EAGAIN (usage is non-zero) or 1
	 * (already resumed).
	 */
	KUNIT_EXPECT_EQ(test, -EAGAIN, pm_runtime_idle(dev));
	KUNIT_EXPECT_EQ(test, -EAGAIN, pm_request_idle(dev));
	KUNIT_EXPECT_EQ(test, 1, pm_request_resume(dev));
	KUNIT_EXPECT_EQ(test, -EAGAIN, pm_request_autosuspend(dev));
	KUNIT_EXPECT_EQ(test, -EAGAIN, pm_runtime_suspend(dev));
	KUNIT_EXPECT_EQ(test, 1, pm_runtime_resume(dev));
	KUNIT_EXPECT_EQ(test, -EAGAIN, pm_runtime_autosuspend(dev));

	KUNIT_EXPECT_EQ(test, 0, pm_runtime_put_sync(dev));

	/* Suspended again */
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));
}

/*
 * Explore a typical probe() sequence in which a device marks itself powered,
 * but doesn't hold any runtime PM reference, so it suspends as soon as it goes
 * idle.
 */
static void pm_runtime_probe_active_test(struct kunit *test)
{
	struct device *dev = kunit_device_register(test, DEVICE_NAME);

	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, dev);

	KUNIT_EXPECT_TRUE(test, pm_runtime_status_suspended(dev));

	KUNIT_EXPECT_EQ(test, 0, pm_runtime_set_active(dev));
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(dev));

	pm_runtime_enable(dev);
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(dev));

	/* Nothing to flush. We stay active. */
	pm_runtime_barrier(dev);
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(dev));

	/* Ask for idle? Now we suspend. */
	KUNIT_EXPECT_EQ(test, 0, pm_runtime_idle(dev));
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));
}

static void pm_runtime_supplier_suspend_test(struct kunit *test)
{
	struct device *dev = kunit_device_register(test, DEVICE_NAME);
	struct device *supplier = kunit_device_register(test, DEVICE_NAME "_supplier");
	struct device *norpm_supplier = kunit_device_register(test, DEVICE_NAME "_norpm_supplier");

	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, dev);
	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, supplier);
	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, norpm_supplier);

	KUNIT_ASSERT_NOT_NULL(test, device_link_add(dev, supplier, DL_FLAG_PM_RUNTIME));
	KUNIT_ASSERT_NOT_NULL(test, device_link_add(dev, norpm_supplier, 0));

	pm_runtime_enable(dev);
	pm_runtime_enable(supplier);
	pm_runtime_enable(norpm_supplier);

	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(supplier));
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(norpm_supplier));

	/*
	 * Resume the device and RPM-linked supplier; non-RPM-linked supplier
	 * stays suspended.
	 */
	KUNIT_EXPECT_EQ(test, 0, pm_runtime_get_sync(dev));
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(dev));
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(supplier));
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(norpm_supplier));

	/* Also resume the non-RPM-linked supplier. */
	KUNIT_EXPECT_EQ(test, 0, pm_runtime_get_sync(norpm_supplier));
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(norpm_supplier));

	pm_runtime_put_noidle(norpm_supplier);
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(norpm_supplier));

	/*
	 * Suspend device. This should only suspend the device and its
	 * RPM-linked supplier, not the non-RPM-linked supplier.
	 */
	KUNIT_EXPECT_EQ(test, 0, pm_runtime_put_sync(dev));
	/* Note: supplier suspend is async, so we have to flush the queue. */
	flush_workqueue(pm_wq);
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(supplier));
	KUNIT_EXPECT_TRUE(test, pm_runtime_active(norpm_supplier));

	/* Now suspend non-RPM-linked supplier. */
	KUNIT_EXPECT_EQ(test, 0, pm_runtime_suspend(norpm_supplier));
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev));
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(supplier));
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(norpm_supplier));
}

#ifdef CONFIG_PM_GENERIC_DOMAINS
struct pm_runtime_pair {
	struct generic_pm_domain pd;
	struct device *peer;
	int (*suspend)(struct device *dev);
	int peer_result;
	bool stayed_on;
};

/* Suspend the peer after the first callback, before its status is published. */
static int pm_runtime_suspend_peer(struct device *dev)
{
	struct pm_runtime_pair *pair = dev_get_drvdata(dev);
	int ret;

	pair->pd.domain.ops.runtime_suspend = pair->suspend;
	ret = pair->suspend(dev);
	if (ret)
		return ret;

	pair->stayed_on = dev_pm_genpd_is_on(dev);
	pair->peer_result = pm_runtime_put_sync(pair->peer);
	return 0;
}

static void pm_runtime_remove_member(void *data)
{
	struct device *dev = data;

	pm_runtime_disable(dev);
	pm_genpd_remove_device(dev);
}

KUNIT_DEFINE_ACTION_WRAPPER(pm_runtime_remove_domain, pm_genpd_remove, struct generic_pm_domain *);
KUNIT_DEFINE_ACTION_WRAPPER(pm_runtime_unregister_root, root_device_unregister, struct device *);

static void pm_runtime_shared_domain_test(struct kunit *test)
{
	struct pm_runtime_pair *pair = kunit_kzalloc(test, sizeof(*pair), GFP_KERNEL);
	const char * const names[] = { DEVICE_NAME "_a", DEVICE_NAME "_b" };
	struct device *dev[ARRAY_SIZE(names)];
	int ret;

	KUNIT_ASSERT_NOT_NULL(test, pair);
	pair->pd.name = DEVICE_NAME "_domain";
	KUNIT_ASSERT_EQ(test, pm_genpd_init(&pair->pd, NULL, true), 0);
	ret = kunit_add_action_or_reset(test, pm_runtime_remove_domain, &pair->pd);
	KUNIT_ASSERT_EQ(test, ret, 0);

	for (unsigned int i = 0; i < ARRAY_SIZE(names); i++) {
		dev[i] = root_device_register(names[i]);
		KUNIT_ASSERT_NOT_ERR_OR_NULL(test, dev[i]);
		ret = kunit_add_action_or_reset(test, pm_runtime_unregister_root, dev[i]);
		KUNIT_ASSERT_EQ(test, ret, 0);
		KUNIT_ASSERT_EQ(test, pm_genpd_add_device(&pair->pd, dev[i]), 0);
		pm_runtime_enable(dev[i]);
		ret = kunit_add_action_or_reset(test, pm_runtime_remove_member, dev[i]);
		KUNIT_ASSERT_EQ(test, ret, 0);
		KUNIT_ASSERT_EQ(test, pm_runtime_get_sync(dev[i]), 0);
	}

	dev_set_drvdata(dev[0], pair);
	pair->peer = dev[1];
	pair->suspend = pair->pd.domain.ops.runtime_suspend;
	pair->pd.domain.ops.runtime_suspend = pm_runtime_suspend_peer;
	KUNIT_EXPECT_EQ(test, pm_runtime_put_sync(dev[0]), 0);
	pair->pd.domain.ops.runtime_suspend = pair->suspend;
	KUNIT_EXPECT_TRUE(test, pair->stayed_on);
	KUNIT_EXPECT_EQ(test, pair->peer_result, 0);
	KUNIT_EXPECT_FALSE(test, dev[0]->power.domain_suspended);
	KUNIT_EXPECT_FALSE(test, dev[1]->power.domain_suspended);
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev[0]));
	KUNIT_EXPECT_TRUE(test, pm_runtime_suspended(dev[1]));
	KUNIT_EXPECT_FALSE(test, dev_pm_genpd_is_on(dev[0]));
}
#endif

static struct kunit_case pm_runtime_test_cases[] = {
	KUNIT_CASE(pm_runtime_depth_test),
	KUNIT_CASE(pm_runtime_already_suspended_test),
	KUNIT_CASE(pm_runtime_idle_test),
	KUNIT_CASE(pm_runtime_disabled_test),
	KUNIT_CASE(pm_runtime_error_test),
	KUNIT_CASE(pm_runtime_probe_active_test),
	KUNIT_CASE(pm_runtime_supplier_suspend_test),
#ifdef CONFIG_PM_GENERIC_DOMAINS
	KUNIT_CASE(pm_runtime_shared_domain_test),
#endif
	{}
};

static struct kunit_suite pm_runtime_test_suite = {
	.name = "pm_runtime_test_cases",
	.test_cases = pm_runtime_test_cases,
};

kunit_test_suite(pm_runtime_test_suite);
MODULE_DESCRIPTION("Runtime power management unit test suite");
MODULE_LICENSE("GPL");
