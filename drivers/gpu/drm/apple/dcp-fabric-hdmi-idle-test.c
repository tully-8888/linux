// SPDX-License-Identifier: GPL-2.0-only OR MIT
/*
 * Included by dcp-fabric.c after dcp-fabric-topology-test.c: what the fixed HDMI output of a
 * firmware 27 processor gives up while idle and takes back for a connect, and in which order.
 */

struct hdmi_idle_test {
	struct kunit *test;
	struct apple_dcp *dcp;
	struct apple_dcp_typec_route *route;
	struct phy *phy;
	/*
	 * q: the endpoints' callbacks joined; d: link released; x, X: crossbar output idle,
	 * selected; p, P: PHY off, on; c: connect asked of the firmware
	 */
	char steps[16];
	unsigned int nr_steps;
	int hpd;
	/* a display is plugged in at this step */
	char plug_at;
	/* HPD reads since the last hdmi_idle_off(); this one shows a display, */
	unsigned int hpd_reads;
	unsigned int blip_read;
	/* and at this one the firmware's late answer comes. */
	unsigned int answer_read;
	int phy_ret;
	int xbar_ret;
	bool release_owed;
	/* the firmware doesn't answer the link's release */
	bool no_answer;
	/* the link's release fails, with no call left open */
	int disconnect_ret;
	struct work_struct work;
	struct completion joined;
};

static void hdmi_idle_step(struct hdmi_idle_test *h, char step)
{
	if (h->nr_steps < sizeof(h->steps) - 1)
		h->steps[h->nr_steps++] = step;
	if (step == h->plug_at)
		h->hpd = 1;
}

/* The steps since the last call */
static const char *hdmi_idle_steps(struct hdmi_idle_test *h)
{
	h->steps[h->nr_steps] = '\0';
	h->nr_steps = 0;
	return h->steps;
}

static int hdmi_idle_phy_on(struct phy *phy)
{
	struct hdmi_idle_test *h = phy_get_drvdata(phy);

	if (!h->phy_ret)
		hdmi_idle_step(h, 'P');
	return h->phy_ret;
}

static int hdmi_idle_phy_off(struct phy *phy)
{
	struct hdmi_idle_test *h = phy_get_drvdata(phy);

	if (!h->phy_ret)
		hdmi_idle_step(h, 'p');
	return h->phy_ret;
}

static const struct phy_ops hdmi_idle_phy_ops = {
	.power_on = hdmi_idle_phy_on,
	.power_off = hdmi_idle_phy_off,
};

static int hdmi_idle_xbar_set(struct mux_control *mux, int state)
{
	struct hdmi_idle_test *h = *(struct hdmi_idle_test **)mux_chip_priv(mux->chip);

	/* Registering the chip sets its idle state first. */
	if (!h)
		return 0;
	if (!h->xbar_ret)
		hdmi_idle_step(h, state == MUX_IDLE_DISCONNECT ? 'x' : 'X');
	return h->xbar_ret;
}

static const struct mux_control_ops hdmi_idle_xbar_ops = {
	.set = hdmi_idle_xbar_set,
};

static bool hdmi_idle_capable(struct apple_dcp *dcp)
{
	return true;
}

static int hdmi_idle_hpd(struct apple_dcp *dcp)
{
	struct hdmi_idle_test *h = kunit_get_current_test()->priv;

	h->hpd_reads++;
	if (h->hpd_reads == h->answer_read)
		__clear_bit(0, dcp->dptxep->services[0].cmd_map);
	return h->hpd_reads == h->blip_read ? 1 : h->hpd;
}

static void hdmi_idle_join(struct apple_dcp *dcp)
{
	struct hdmi_idle_test *h = kunit_get_current_test()->priv;

	hdmi_idle_step(h, 'q');
	complete(&h->joined);
}

static int hdmi_idle_disconnect(struct apple_dcp *dcp, u32 port)
{
	struct hdmi_idle_test *h = kunit_get_current_test()->priv;

	hdmi_idle_step(h, 'd');
	if (h->no_answer) {
		__set_bit(0, dcp->dptxep->services[0].cmd_map);
		return -ETIMEDOUT;
	}
	if (h->disconnect_ret)
		return h->disconnect_ret;
	dcp->dptxport[port].connected = false;
	dcp->dptxport[port].release_owed = h->release_owed;
	return 0;
}

static int hdmi_idle_connect(struct apple_dcp *dcp, u32 port, bool *released_low)
{
	hdmi_idle_step(kunit_get_current_test()->priv, 'c');
	dcp->dptxport[port].connected = true;
	return 0;
}

/* The idle worker, run here and now. What it queues for later is topology_noop(). */
static void hdmi_idle_off(struct hdmi_idle_test *h)
{
	h->hpd_reads = 0;
	dcp_ext_idle_off_work(&h->dcp->ext_idle_wq.work);
}

/* The same from a workqueue, where the stubs need the test. */
static void hdmi_idle_off_queued(struct work_struct *work)
{
	struct hdmi_idle_test *h = container_of(work, struct hdmi_idle_test, work);
	struct kunit *previous = current->kunit_test;

	current->kunit_test = h->test;
	hdmi_idle_off(h);
	current->kunit_test = previous;
}

static void hdmi_idle_cleanup(void *data)
{
	struct hdmi_idle_test *h = data;

	cancel_work_sync(&h->work);
	cancel_delayed_work_sync(&h->dcp->ext_idle_wq);
}

static struct hdmi_idle_test *hdmi_idle_init(struct kunit *test)
{
	struct dcp_topology_test *t;
	struct hdmi_idle_test *h;
	struct mux_chip *xbar;
	struct apple_dcp *dcp;

	if (!IS_ENABLED(CONFIG_GENERIC_PHY))
		kunit_skip(test, "CONFIG_GENERIC_PHY disabled");
	if (!IS_ENABLED(CONFIG_APPLE_SOC_SLEEP))
		kunit_skip(test, "CONFIG_APPLE_SOC_SLEEP disabled");
	/* Freed after the devices below, whose callbacks use it */
	h = kunit_kzalloc(test, sizeof(*h), GFP_KERNEL);
	KUNIT_ASSERT_NOT_NULL(test, h);
	t = topology_init(test);
	dcp = &t->dcp[0];
	h->test = test;
	h->dcp = dcp;
	h->route = &t->route[0][0];
	INIT_WORK(&h->work, hdmi_idle_off_queued);
	init_completion(&h->joined);

	h->phy = devm_phy_create(dcp->dev, NULL, &hdmi_idle_phy_ops);
	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, h->phy);
	phy_set_drvdata(h->phy, h);
	xbar = devm_mux_chip_alloc(dcp->dev, 1, sizeof(h));
	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, xbar);
	xbar->ops = &hdmi_idle_xbar_ops;
	xbar->mux[0].states = 1;
	xbar->mux[0].idle_state = MUX_IDLE_DISCONNECT;
	KUNIT_ASSERT_EQ(test, devm_mux_chip_register(dcp->dev, xbar), 0);
	*(struct hdmi_idle_test **)mux_chip_priv(xbar) = h;

	mutex_init(&dcp->ext_idle_lock);
	mutex_init(&dcp->hpd_mutex);
	INIT_DELAYED_WORK(&dcp->ext_idle_wq, topology_noop);
	dcp->hw.external_processor = true;
	dcp->v27_sleep_transport = true;
	dcp->fixed_connector_type = DRM_MODE_CONNECTOR_HDMIA;
	dcp->fixed_phy = h->phy;
	dcp->fixed_xbar = &xbar->mux[0];
	/* Only their presence counts: hdmi_idle_hpd() gives the level. */
	dcp->hdmi_hpd = (struct gpio_desc *)1;
	dcp->hdmi_hpd_irq = 1;
	dcp->rtk = (struct apple_rtkit *)1;
	/* The idle delay is over. */
	dcp->ext_idle_armed = true;
	dcp->ext_idle_deadline = jiffies;
	KUNIT_ASSERT_EQ(test, kunit_add_action_or_reset(test, hdmi_idle_cleanup, h), 0);

	test->priv = h;
	kunit_activate_static_stub(test, dcp_v27_ext_idle_capable, hdmi_idle_capable);
	kunit_activate_static_stub(test, dcp_fixed_hdmi_hpd_level, hdmi_idle_hpd);
	kunit_activate_static_stub(test, dcp_hdmi_hpd_value, hdmi_idle_hpd);
	kunit_activate_static_stub(test, dcp_s2r_ext_quiesce_endpoints, hdmi_idle_join);
	kunit_activate_static_stub(test, dcp_dptx_disconnect, hdmi_idle_disconnect);
	kunit_activate_static_stub(test, dcp_dptx_connect_report, hdmi_idle_connect);
	return h;
}

static int hdmi_idle_select(struct hdmi_idle_test *h)
{
	guard(mutex)(&dcp_typec_fabric_lock);
	return dcp_fixed_output_select(h->dcp);
}

/* The output as after probe: PHY running, crossbar output selected, nothing plugged in */
static struct hdmi_idle_test *hdmi_idle_init_on(struct kunit *test)
{
	struct hdmi_idle_test *h = hdmi_idle_init(test);

	dcp_fabric_hdmi_phy_hold(h->dcp);
	KUNIT_ASSERT_TRUE(test, h->dcp->fixed_phy_ref);
	KUNIT_ASSERT_EQ(test, hdmi_idle_select(h), 0);
	KUNIT_ASSERT_STREQ(test, hdmi_idle_steps(h), "PX");
	return h;
}

/* The worker looks again after another delay. */
static void hdmi_idle_expect_deferred(struct kunit *test)
{
	struct hdmi_idle_test *h = test->priv;

	KUNIT_EXPECT_TRUE(test, cancel_delayed_work_sync(&h->dcp->ext_idle_wq));
}

static void hdmi_idle_expect_on(struct kunit *test, bool phy, bool xbar)
{
	struct hdmi_idle_test *h = test->priv;

	KUNIT_EXPECT_EQ(test, h->dcp->fixed_phy_off, !phy);
	KUNIT_EXPECT_EQ(test, h->phy->power_count, phy ? 1 : 0);
	KUNIT_EXPECT_EQ(test, h->phy->init_count, phy ? 1 : 0);
	KUNIT_EXPECT_EQ(test, h->dcp->fixed_route_selected, xbar);
}

static void hdmi_idle_hold_test(struct kunit *test)
{
	struct hdmi_idle_test *h = hdmi_idle_init(test);
	struct apple_dcp *dcp = h->dcp;

	/* Another kind of processor, no PHY, or no HPD line that reports a plug */
	dcp->hw.external_processor = false;
	dcp_fabric_hdmi_phy_hold(dcp);
	dcp->hw.external_processor = true;
	dcp->v27_sleep_transport = false;
	dcp_fabric_hdmi_phy_hold(dcp);
	dcp->v27_sleep_transport = true;
	dcp->fixed_phy = NULL;
	dcp_fabric_hdmi_phy_hold(dcp);
	dcp->fixed_phy = h->phy;
	dcp->hdmi_hpd_irq = 0;
	dcp_fabric_hdmi_phy_hold(dcp);
	dcp->hdmi_hpd_irq = 1;
	/* Turned off by the user */
	hdmi_idle_power_off = false;
	dcp_fabric_hdmi_phy_hold(dcp);
	hdmi_idle_power_off = true;
	KUNIT_EXPECT_FALSE(test, dcp->fixed_phy_ref);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "");

	h->phy_ret = -EIO;
	dcp_fabric_hdmi_phy_hold(dcp);
	KUNIT_EXPECT_FALSE(test, dcp->fixed_phy_ref);
	KUNIT_EXPECT_EQ(test, h->phy->power_count, 0);
	KUNIT_EXPECT_EQ(test, h->phy->init_count, 0);

	h->phy_ret = 0;
	dcp_fabric_hdmi_phy_hold(dcp);
	KUNIT_EXPECT_TRUE(test, dcp->fixed_phy_ref);
	/* Held once, however often the component binds */
	dcp_fabric_hdmi_phy_hold(dcp);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "P");
	hdmi_idle_expect_on(test, true, false);
}

static void hdmi_idle_release_test(struct kunit *test)
{
	struct hdmi_idle_test *h = hdmi_idle_init_on(test);
	struct apple_dcp *dcp = h->dcp;

	/* A connect woke the processor. */
	dcp->ext_idle_armed = false;
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "");
	dcp->ext_idle_armed = true;

	/* A display is there */
	dcp->dptxport[0].connected = true;
	h->hpd = 1;
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "");
	hdmi_idle_expect_on(test, true, true);
	h->hpd = 0;

	/* The firmware has not let the link go yet */
	h->release_owed = true;
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "qdq");
	hdmi_idle_expect_on(test, true, true);
	hdmi_idle_expect_deferred(test);
	h->release_owed = false;
	dcp->dptxport[0].release_owed = false;

	/* It refused the release, and no call is open */
	dcp->dptxport[0].connected = true;
	h->disconnect_ret = -EIO;
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "qdq");
	hdmi_idle_expect_on(test, true, true);
	hdmi_idle_expect_deferred(test);
	h->disconnect_ret = 0;

	/* A display is plugged in while the link goes down, or right before */
	dcp->dptxport[0].connected = true;
	h->plug_at = 'd';
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "qdq");
	hdmi_idle_expect_on(test, true, true);
	h->hpd = 0;
	dcp->dptxport[0].connected = true;
	h->plug_at = 'q';
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "q");
	hdmi_idle_expect_on(test, true, true);
	h->hpd = 0;
	h->plug_at = 0;

	/* HPD is high only for the release's check: the processor waits for the output. */
	dcp->dptxport[0].connected = false;
	h->blip_read = 2;
	hdmi_idle_off(h);
	KUNIT_EXPECT_EQ(test, h->hpd_reads, 3U);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "q");
	hdmi_idle_expect_on(test, true, true);
	hdmi_idle_expect_deferred(test);
	h->blip_read = 0;
	dcp->dptxport[0].connected = true;

	/* The link while the PHY runs, the PHY last */
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "qdqxp");
	hdmi_idle_expect_on(test, false, false);
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "q");
	hdmi_idle_expect_on(test, false, false);
}

/*
 * A connect or a release that timed out: the firmware may still act on it, with the PHY. The
 * output waits for the answer, however long that takes.
 */
static void hdmi_idle_unanswered_test(struct kunit *test)
{
	struct hdmi_idle_test *h = hdmi_idle_init_on(test);
	struct apple_dcp *dcp = h->dcp;
	struct apple_dcp_afkep *ep = kunit_kzalloc(test, sizeof(*ep), GFP_KERNEL);
	unsigned int i;

	KUNIT_ASSERT_NOT_NULL(test, ep);
	spin_lock_init(&ep->lock);
	for (i = 0; i < ARRAY_SIZE(ep->services); i++)
		spin_lock_init(&ep->services[i].lock);
	/* Only its presence counts: an endpoint in use has one. */
	ep->wq = system_dfl_wq;
	dcp->dptxep = ep;

	/* A connect: the port counts as disconnected. */
	__set_bit(0, ep->services[0].cmd_map);
	for (i = 0; i < 2; i++) {
		hdmi_idle_off(h);
		KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "q");
		hdmi_idle_expect_on(test, true, true);
		hdmi_idle_expect_deferred(test);
	}
	__clear_bit(0, ep->services[0].cmd_map);
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "qxp");
	hdmi_idle_expect_on(test, false, false);
	KUNIT_ASSERT_EQ(test, dcp_fabric_hdmi_idle_restore(dcp), 0);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "PX");

	/* The release sent by the worker itself: the port still counts as connected. */
	dcp->dptxport[0].connected = true;
	h->no_answer = true;
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "qdq");
	hdmi_idle_expect_on(test, true, true);
	hdmi_idle_expect_deferred(test);
	/* Not sent again while the first one is open */
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "q");
	hdmi_idle_expect_deferred(test);
	/* Its answer comes too late for that check, but before the one of the output. */
	h->answer_read = 3;
	hdmi_idle_off(h);
	KUNIT_EXPECT_FALSE(test, test_bit(0, ep->services[0].cmd_map));
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "q");
	hdmi_idle_expect_on(test, true, true);
	hdmi_idle_expect_deferred(test);
	h->answer_read = 0;
	h->no_answer = false;
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "qdqxp");
	hdmi_idle_expect_on(test, false, false);
}

/*
 * HPD bounces while the worker already runs, held up by the fabric lock: the delay starts anew,
 * and the output is left to the run queued for its end.
 */
static void hdmi_idle_rekick_test(struct kunit *test)
{
	struct hdmi_idle_test *h = hdmi_idle_init_on(test);
	struct apple_dcp *dcp = h->dcp;
	unsigned long kicked;

	dcp->ext_idle_initialized = true;
	scoped_guard(mutex, &dcp_typec_fabric_lock) {
		queue_work(system_dfl_wq, &h->work);
		/* It found the first delay over, and needs the lock for its next step. */
		KUNIT_ASSERT_NE(test, wait_for_completion_timeout(&h->joined, 10 * HZ), 0UL);
		kicked = jiffies;
		dcp_ext_idle_kick(dcp);
	}
	flush_work(&h->work);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "q");
	hdmi_idle_expect_on(test, true, true);
	KUNIT_EXPECT_TRUE(test, time_after(dcp->ext_idle_deadline, kicked + HZ));
	KUNIT_EXPECT_TRUE(test, delayed_work_pending(&dcp->ext_idle_wq));
	KUNIT_EXPECT_TRUE(test, time_after_eq(dcp->ext_idle_wq.timer.expires,
					      dcp->ext_idle_deadline));

	/* That run finds it over. */
	dcp->ext_idle_deadline = jiffies;
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "qxp");
	hdmi_idle_expect_on(test, false, false);
}

static void hdmi_idle_release_error_test(struct kunit *test)
{
	struct hdmi_idle_test *h = hdmi_idle_init_on(test);

	/*
	 * No PHY goes off behind a crossbar output that may still run, and no processor behind
	 * either: not now, and not in a later run.
	 */
	h->xbar_ret = -EIO;
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "q");
	hdmi_idle_expect_on(test, true, false);
	KUNIT_EXPECT_TRUE(test, h->dcp->ext_idle_unsupported);
	h->xbar_ret = 0;
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "");
	hdmi_idle_expect_on(test, true, false);
	KUNIT_EXPECT_EQ(test, dcp_fabric_hdmi_idle_restore(h->dcp), 0);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "X");

	/* As the next bind does */
	h->dcp->ext_idle_unsupported = false;
	h->phy_ret = -EIO;
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "qx");
	hdmi_idle_expect_on(test, true, false);
	KUNIT_EXPECT_TRUE(test, h->dcp->ext_idle_unsupported);
	h->phy_ret = 0;
	KUNIT_EXPECT_EQ(test, dcp_fabric_hdmi_idle_restore(h->dcp), 0);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "X");
	hdmi_idle_expect_on(test, true, true);
}

static void hdmi_idle_restore_test(struct kunit *test)
{
	struct hdmi_idle_test *h = hdmi_idle_init_on(test);
	struct apple_dcp *dcp = h->dcp;

	/* Nothing was given up */
	KUNIT_EXPECT_EQ(test, dcp_fabric_hdmi_idle_restore(dcp), 0);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "");

	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "qxp");
	KUNIT_EXPECT_EQ(test, dcp_fabric_hdmi_idle_restore(dcp), 0);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "PX");
	hdmi_idle_expect_on(test, true, true);
	KUNIT_EXPECT_EQ(test, dcp_fabric_hdmi_idle_restore(dcp), 0);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "");

	/* A PHY that does not start fails the connect, and the next one tries again. */
	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "qxp");
	h->phy_ret = -EIO;
	KUNIT_EXPECT_EQ(test, dcp_fabric_hdmi_idle_restore(dcp), -EIO);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "");
	hdmi_idle_expect_on(test, false, false);
	h->phy_ret = 0;

	/* So does a processor that does not wake: the output waits for it. */
	dcp->ext_idle_initialized = true;
	dcp->ext_idle_state = DCP_EXT_IDLE_FAILED;
	dcp->ext_idle_err = -ETIMEDOUT;
	KUNIT_EXPECT_EQ(test, dcp_fabric_hdmi_idle_restore(dcp), -ETIMEDOUT);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "");
	dcp->ext_idle_initialized = false;

	KUNIT_EXPECT_EQ(test, dcp_fabric_hdmi_idle_restore(dcp), 0);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "PX");
	hdmi_idle_expect_on(test, true, true);
}

/* The device's removal, with the output running and with it given up while idle */
static void hdmi_idle_remove_test(struct kunit *test)
{
	struct hdmi_idle_test *h = hdmi_idle_init(test);
	struct apple_dcp *dcp = h->dcp;
	unsigned int idle;

	for (idle = 0; idle < 2; idle++) {
		void *group = devres_open_group(dcp->dev, NULL, GFP_KERNEL);

		KUNIT_ASSERT_NOT_NULL(test, group);
		/* As in the probe: the crossbar's registered last, and so released first. */
		KUNIT_ASSERT_EQ(test, devm_add_action_or_reset(dcp->dev, dcp_fabric_hdmi_phy_put,
							       dcp), 0);
		KUNIT_ASSERT_EQ(test, devm_add_action_or_reset(dcp->dev, dcp_release_fixed_route,
							       dcp), 0);
		dcp_fabric_hdmi_phy_hold(dcp);
		KUNIT_ASSERT_EQ(test, hdmi_idle_select(h), 0);
		KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "PX");
		hdmi_idle_expect_on(test, true, true);
		if (idle) {
			hdmi_idle_off(h);
			KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "qxp");
			hdmi_idle_expect_on(test, false, false);
		}

		KUNIT_EXPECT_GT(test, devres_release_group(dcp->dev, group), 0);
		KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), idle ? "" : "xp");
		KUNIT_EXPECT_EQ(test, h->phy->power_count, 0);
		KUNIT_EXPECT_EQ(test, h->phy->init_count, 0);
		KUNIT_EXPECT_FALSE(test, dcp->fixed_phy_ref);
	}
}

KUNIT_DEFINE_ACTION_WRAPPER(hdmi_idle_mux_unregister, typec_mux_unregister,
			    struct typec_mux_dev *);

/*
 * A hybrid processor whose Type-C display leaves while the HDMI output is given up. A display
 * that is there gets the output back as a whole. If its PHY doesn't start, the firmware is asked
 * for nothing, and the next connect tries again. An HPD line that can't be read shows no display.
 */
static void hdmi_idle_hybrid_test(struct kunit *test)
{
	static const struct {
		int hpd;
		int phy_ret;
		const char *steps;
	} left[] = {
		{ .hpd = 0, .steps = "" },
		{ .hpd = -EIO, .steps = "" },
		{ .hpd = 1, .phy_ret = -EIO, .steps = "" },
		{ .hpd = 1, .steps = "PXc" },
	};
	struct hdmi_idle_test *h = hdmi_idle_init_on(test);
	struct typec_mux_state usb = { .mode = TYPEC_STATE_USB };
	struct apple_dcp_typec_route *route = h->route;
	struct typec_mux_desc desc = {
		.set = dcp_typec_route_set,
		.drvdata = route,
	};
	struct apple_dcp *dcp = h->dcp;
	struct typec_mux_dev *mux;
	unsigned int i;

	if (!IS_ENABLED(CONFIG_TYPEC))
		kunit_skip(test, "CONFIG_TYPEC disabled");
	mux = typec_mux_register(dcp->dev, &desc);
	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, mux);
	KUNIT_ASSERT_EQ(test, kunit_add_action_or_reset(test, hdmi_idle_mux_unregister, mux), 0);
	dcp->active = true;

	hdmi_idle_off(h);
	KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "qxp");
	for (i = 0; i < ARRAY_SIZE(left); i++) {
		bool on = left[i].hpd > 0 && !left[i].phy_ret;

		dcp->active_typec_route = route;
		route->port->owner = route;
		KUNIT_EXPECT_EQ(test, hdmi_idle_select(h), 0);
		KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), "");

		h->hpd = left[i].hpd;
		h->phy_ret = left[i].phy_ret;
		route->deactivate_xbar_done = true;
		route->port->applied_valid = false;
		KUNIT_EXPECT_EQ(test, dcp_typec_route_set(mux, &usb), 0);
		KUNIT_EXPECT_NULL(test, route->port->owner);
		KUNIT_EXPECT_NULL(test, dcp->active_typec_route);
		/* Parked on the Type-C PHY without a display */
		KUNIT_EXPECT_PTR_EQ(test, dcp->phy, left[i].hpd > 0 ? dcp->fixed_phy :
								     dcp->typec_routes[0].phy);
		KUNIT_EXPECT_STREQ(test, hdmi_idle_steps(h), left[i].steps);
		hdmi_idle_expect_on(test, on, on);
	}
}

static struct kunit_case dcp_hdmi_idle_cases[] = {
	KUNIT_CASE(hdmi_idle_hold_test),
	KUNIT_CASE(hdmi_idle_release_test),
	KUNIT_CASE(hdmi_idle_unanswered_test),
	KUNIT_CASE(hdmi_idle_rekick_test),
	KUNIT_CASE(hdmi_idle_release_error_test),
	KUNIT_CASE(hdmi_idle_restore_test),
	KUNIT_CASE(hdmi_idle_remove_test),
	KUNIT_CASE(hdmi_idle_hybrid_test),
	{}
};

static struct kunit_suite dcp_hdmi_idle_suite = {
	.name = "apple-dcp-hdmi-idle",
	.test_cases = dcp_hdmi_idle_cases,
};

kunit_test_suite(dcp_hdmi_idle_suite);
