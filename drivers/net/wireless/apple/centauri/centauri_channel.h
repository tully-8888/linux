/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * The channel a link runs on, from the N1 firmware's link report (command 20,
 * TLV 268), shared by the J813/J873 and T6050 Wi-Fi interfaces.
 */
#ifndef AURORA_CENTAURI_CHANNEL_H
#define AURORA_CENTAURI_CHANNEL_H

#include <linux/array_size.h>
#include <linux/ieee80211.h>
#include <linux/string.h>
#include <linux/types.h>
#include <net/cfg80211.h>

/*
 * Fill @chandef from the report's center channel, band (0 for 2.4 GHz, 1 for
 * 5, 2 for 6) and width code. The code is the width and the primary channel's
 * place in it, from the top down: 0 for 20 MHz, 1-2 for 40, 3-6 for 80 and
 * 7-14 for 160. Return false if that is no channel @wiphy has.
 */
static inline bool centauri_link_channel(struct wiphy *wiphy, u8 center_chan,
					 u8 band_flags, u8 bw_primary,
					 struct cfg80211_chan_def *chandef)
{
	static const s8 primary_offset[15] = {
		0,
		2, -2,
		6, 2, -2, -6,
		14, 10, 6, 2, -2, -6, -10, -14,
	};
	enum nl80211_chan_width width;
	enum nl80211_band band;
	int primary, primary_freq, center_freq;
	struct ieee80211_channel *chan;

	if (!center_chan || bw_primary >= ARRAY_SIZE(primary_offset))
		return false;
	switch (band_flags & 3) {
	case 0:
		/* HT40 needs two primaries in channels 1 through 13. */
		if (bw_primary > 2 ||
		    (bw_primary && (center_chan < 3 || center_chan > 11)))
			return false;
		band = NL80211_BAND_2GHZ;
		break;
	case 1:
		band = NL80211_BAND_5GHZ;
		break;
	case 2:
		band = NL80211_BAND_6GHZ;
		break;
	default:
		return false;
	}
	if (bw_primary == 0)
		width = NL80211_CHAN_WIDTH_20;
	else if (bw_primary <= 2)
		width = NL80211_CHAN_WIDTH_40;
	else if (bw_primary <= 6)
		width = NL80211_CHAN_WIDTH_80;
	else
		width = NL80211_CHAN_WIDTH_160;

	primary = (int)center_chan + primary_offset[bw_primary];
	if (primary <= 0 || primary > 255)
		return false;
	primary_freq = ieee80211_channel_to_frequency(primary, band);
	center_freq = ieee80211_channel_to_frequency(center_chan, band);
	if (!primary_freq || !center_freq)
		return false;
	chan = ieee80211_get_channel(wiphy, primary_freq);
	/* A malformed 5 GHz number can map to a 6 GHz frequency. */
	if (!chan || chan->band != band)
		return false;
	if (band == NL80211_BAND_2GHZ && primary == 14)
		width = NL80211_CHAN_WIDTH_20_NOHT;

	memset(chandef, 0, sizeof(*chandef));
	chandef->chan = chan;
	chandef->width = width;
	chandef->center_freq1 = center_freq;
	return cfg80211_chandef_valid(chandef);
}

#endif
