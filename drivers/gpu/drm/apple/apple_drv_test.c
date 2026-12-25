// SPDX-License-Identifier: GPL-2.0-only OR MIT
/*
 * KUnit tests for Apple display controller dumb-buffer sizing and for the
 * colour properties of its connectors.
 */

#include <kunit/test.h>
#include <linux/array_size.h>
#include <linux/bits.h>
#include <linux/errno.h>
#include <linux/list.h>
#include <linux/math.h>
#include <linux/mm.h>
#include <linux/string.h>

#include <drm/drm_atomic_state_helper.h>
#include <drm/drm_connector.h>
#include <drm/drm_drv.h>
#include <drm/drm_kunit_helpers.h>
#include <drm/drm_managed.h>
#include <drm/drm_mode.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_property.h>

#include "dcp.h"

/* Matches DART_PAGE_SIZE in apple_drv.c. */
#define APPLE_DART_PAGE_SIZE 16384

static void apple_drm_test_dumb_size_normal(struct kunit *test)
{
	struct drm_device *drm = kunit_kzalloc(test, sizeof(*drm), GFP_KERNEL);
	struct drm_mode_create_dumb args = {
		.width = 2560,
		.height = 1600,
		.bpp = 32,
	};

	KUNIT_ASSERT_NOT_NULL(test, drm);
	KUNIT_ASSERT_EQ(test, apple_drm_size_dumb(drm, &args), 0);
	KUNIT_EXPECT_EQ(test, args.pitch, 10240U);
	KUNIT_EXPECT_EQ(test, args.size, 16384000ULL);

	args = (struct drm_mode_create_dumb) {
		.width = 1,
		.height = 1,
		.bpp = 32,
	};
	KUNIT_ASSERT_EQ(test, apple_drm_size_dumb(drm, &args), 0);
	KUNIT_EXPECT_EQ(test, args.pitch, 64U);
	KUNIT_EXPECT_EQ(test, args.size, (u64)PAGE_ALIGN(APPLE_DART_PAGE_SIZE));
}

static void apple_drm_test_dumb_size_overflow(struct kunit *test)
{
	static const struct {
		u32 width;
		u32 height;
		u32 bpp;
	} bad[] = {
		/* 64-byte pitch alignment makes height * pitch overflow u32. */
		{ 1, 0x04000001, 32 },
		{ 65535, 16384, 32 },
		/* DART_PAGE_SIZE rounding wraps u32 size to zero. */
		{ 1, 0x03ffff01, 32 },
		/* Raw pitch exceeds u32. */
		{ 0x40000001, 1, 32 },
		/* 8-bpp width * height overflows u32. */
		{ 0x20000001, 8, 8 },
	};
	struct drm_device *drm = kunit_kzalloc(test, sizeof(*drm), GFP_KERNEL);
	size_t i;

	KUNIT_ASSERT_NOT_NULL(test, drm);
	for (i = 0; i < ARRAY_SIZE(bad); i++) {
		struct drm_mode_create_dumb args = {
			.width = bad[i].width,
			.height = bad[i].height,
			.bpp = bad[i].bpp,
		};

		KUNIT_EXPECT_EQ(test, apple_drm_size_dumb(drm, &args),
				-EINVAL);
	}
}

static void apple_drm_test_dumb_size_no_bit_wrap(struct kunit *test)
{
	struct drm_device *drm = kunit_kzalloc(test, sizeof(*drm), GFP_KERNEL);
	struct drm_mode_create_dumb args = {
		/* width * bpp overflows u32 in bits, but pitch fits in bytes. */
		.width = 0x20000001,
		.height = 1,
		.bpp = 8,
	};
	u64 want_size = round_up(0x20000040ULL,
				 PAGE_ALIGN(APPLE_DART_PAGE_SIZE));

	KUNIT_ASSERT_NOT_NULL(test, drm);
	KUNIT_ASSERT_EQ(test, apple_drm_size_dumb(drm, &args), 0);
	KUNIT_EXPECT_EQ(test, args.pitch, 0x20000040U);
	KUNIT_EXPECT_EQ(test, args.size, want_size);
}

/* What a panel's connector offers: HDR (dcp_panel_edr()), wide SDR, or both. */
static const struct panel_color_props {
	const char *name;
	bool edr;
	bool wide;
	u32 colorspaces;
} panel_color_props[] = {
	{ "neither", false, false, 0 },
	{ "wide SDR", false, true, BIT(DRM_MODE_COLORIMETRY_DEFAULT) |
				   BIT(DRM_MODE_COLORIMETRY_BT2020_RGB) |
				   BIT(DRM_MODE_COLORIMETRY_DCI_P3_RGB_D65) },
	{ "HDR", true, false, BIT(DRM_MODE_COLORIMETRY_DEFAULT) |
			      BIT(DRM_MODE_COLORIMETRY_BT2020_RGB) },
	{ "HDR and wide SDR", true, true, BIT(DRM_MODE_COLORIMETRY_DEFAULT) |
					  BIT(DRM_MODE_COLORIMETRY_BT2020_RGB) |
					  BIT(DRM_MODE_COLORIMETRY_DCI_P3_RGB_D65) },
};

KUNIT_ARRAY_PARAM_DESC(panel_color_props, panel_color_props, name);

static const struct drm_connector_funcs panel_color_connector_funcs = {
	.fill_modes = drm_helper_probe_single_connector_modes,
	.reset = drm_atomic_helper_connector_reset,
	.atomic_duplicate_state = drm_atomic_helper_connector_duplicate_state,
	.atomic_destroy_state = drm_atomic_helper_connector_destroy_state,
};

static struct drm_property *panel_color_property(struct drm_connector *connector,
						 const char *name)
{
	const struct drm_object_properties *props = connector->base.properties;

	for (unsigned int i = 0; i < props->count; i++)
		if (!strcmp(props->properties[i]->name, name))
			return props->properties[i];
	return NULL;
}

static void apple_panel_color_props_test(struct kunit *test)
{
	const struct panel_color_props *want = test->param_value;
	struct drm_property_enum *value;
	struct drm_connector *connector;
	struct drm_property *prop;
	struct drm_device *drm;
	struct device *dev;
	u32 colorspaces = 0;

	dev = drm_kunit_helper_alloc_device(test);
	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, dev);
	drm = __drm_kunit_helper_alloc_drm_device(test, dev, sizeof(*drm), 0,
						  DRIVER_MODESET);
	KUNIT_ASSERT_NOT_ERR_OR_NULL(test, drm);
	connector = drmm_kzalloc(drm, sizeof(*connector), GFP_KERNEL);
	KUNIT_ASSERT_NOT_NULL(test, connector);
	KUNIT_ASSERT_EQ(test, drmm_connector_init(drm, connector,
						  &panel_color_connector_funcs,
						  DRM_MODE_CONNECTOR_eDP, NULL), 0);

	KUNIT_ASSERT_EQ(test, apple_connector_attach_hdr(connector, want->edr,
							 want->wide, false), 0);
	prop = panel_color_property(connector, "Colorspace");
	if (prop)
		list_for_each_entry(value, &prop->enum_list, head)
			colorspaces |= BIT(value->value);
	KUNIT_EXPECT_EQ(test, colorspaces, want->colorspaces);
	KUNIT_EXPECT_EQ(test, !!panel_color_property(connector, "HDR_OUTPUT_METADATA"),
			want->edr);
	KUNIT_EXPECT_EQ(test, !!panel_color_property(connector, "PQ_REFERENCE_LUMINANCE"),
			want->edr);
}

static struct kunit_case apple_panel_color_cases[] = {
	KUNIT_CASE_PARAM(apple_panel_color_props_test, panel_color_props_gen_params),
	{}
};

static struct kunit_suite apple_panel_color_suite = {
	.name = "apple-drm-panel-color",
	.test_cases = apple_panel_color_cases,
};

static struct kunit_case apple_drm_dumb_create_cases[] = {
	KUNIT_CASE(apple_drm_test_dumb_size_normal),
	KUNIT_CASE(apple_drm_test_dumb_size_overflow),
	KUNIT_CASE(apple_drm_test_dumb_size_no_bit_wrap),
	{}
};

static struct kunit_suite apple_drm_dumb_create_suite = {
	.name = "apple-drm-dumb-create",
	.test_cases = apple_drm_dumb_create_cases,
};

kunit_test_suites(&apple_drm_dumb_create_suite, &apple_panel_color_suite);
