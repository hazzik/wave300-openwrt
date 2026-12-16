/*
   cfg80211 (nl80211) control interface for the WAVE300 driver.

   The WAVE300 is a "full MAC" AP (WIPHY_FLAG_HAVE_AP_SME) and firmware
   does the 802.11 MAC work itself. The host only supplies the BSS
   settings and the RSN/WPA element, installs keys and runs the EAPOL
   handshake. For full MAC APs hostapd gets new stations through
   NL80211_CMD_NEW_STATION (with the station's association IEs) and does
   the 4-way handshake over the normal data path.

   Each operation sends core requests through the driver's parameter
   table (mtlk_df_user_cfg_set_int, mtlk_df_user_cfg_set_param), the
   table that iwpriv uses, or through the mtlk_df_user_cfg_* helpers in
   mtlk_df_user.c.

   SPDX-License-Identifier: GPL-2.0 OR MIT
 */
#include "mtlkinc.h"

#include <linux/etherdevice.h>
#include <linux/if_arp.h>
#include <linux/mtd/mtd.h>
#include <linux/of.h>
#include <linux/wireless.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>
#include <linux/unaligned.h>
#include <linux/version.h>
#include <net/cfg80211.h>

#include "mhi_umi.h"
#include "mtlk_df.h"
#include "mtlk_df_user_priv.h"
#include "mtlk_cfg80211.h"
#include "mtlk_mmb_drv.h"

#define LOG_LOCAL_GID   GID_MTLK_CFG80211
#define LOG_LOCAL_FID   1

/* The package Makefile passes the version of cfg80211 from backports,
   whose headers carry no version. Without that define, the driver takes the
   kernel's own cfg80211 version. */
#ifndef MTLK_CFG80211_VERSION
#define MTLK_CFG80211_VERSION LINUX_VERSION_CODE
#endif

#define MTLK_CFG_RSN_EID    48
#define MTLK_CFG_VENDOR_EID 221

/* One AP network (BSS). The master interface is the driver's master VAP;
   add_virtual_intf adds slave VAPs, which share the master's channel. */
struct mtlk_cfg_vif {
  struct wireless_dev        wdev;
  struct net_device         *ndev;
  struct _mtlk_df_user_t    *df_user;
  struct mtlk_cfg80211      *cfg;
  bool                       is_master;
  bool                       ap_started;
  int                        sta_generation;
  /* Last RSN/WPA IE sent to the firmware; sec_ie_valid is false until the
     first send after start_ap. */
  int                        ap_isolate; /* -1 until hostapd sets it */
  bool                       sec_ie_valid;
  u8                         sec_ie_len;
  u8                         sec_ie[2 + 255];
};

struct mtlk_cfg80211 {
  struct wiphy              *wiphy;
  struct mtlk_cfg_vif        master;
  /* slaves[i] is VAP i + 1; its ndev is NULL while the VAP does not exist */
  struct mtlk_cfg_vif        slaves[MTLK_MAX_VAPS - 1];
  u32                        max_vaps;
  struct ieee80211_iface_limit       iface_limit;
  struct ieee80211_iface_combination iface_comb;
  bool                       registered;
  /* The main interface's address at load (the EEPROM address) */
  u8                         load_addr[ETH_ALEN];
  /* The radio's channel, shared by every network */
  struct cfg80211_chan_def   chandef;
  /* The pending nl80211 scan; scan_lock protects it */
  spinlock_t                 scan_lock;
  struct cfg80211_scan_request *scan_req;
  struct work_struct         scan_work;
  /* DFS events from the core, passed to cfg80211 by dfs_work under the
     wiphy lock; dfs_lock protects the queue. */
  spinlock_t                 dfs_lock;
  struct work_struct         dfs_work;
  struct mtlk_cfg_dfs_evt {
    int event;
    u16 channel;
    s8  sec_offset;
  }                          dfs_q[8];
  unsigned int               dfs_head, dfs_len;
  /* Set when the core reports a radar check start; start_ap reads it */
  bool                       cac_reported;
  /* Radar ended the first radar check, which hostapd still waits for */
  bool                       cac_radar;
};

/* An internal event: stop_ap ends a radar check that is still running */
#define MTLK_CFG_DFS_AP_STOPPED (-1)

/* The wiphy private area only holds a pointer back to our state, so the
   state can live in the netdev's lifetime domain. */
struct mtlk_cfg80211_wiphy_priv {
  struct mtlk_cfg80211 *cfg;
};

static struct mtlk_cfg80211 *wiphy_to_cfg(struct wiphy *wiphy)
{
  return ((struct mtlk_cfg80211_wiphy_priv *)wiphy_priv(wiphy))->cfg;
}

static struct mtlk_cfg_vif *wdev_to_vif(struct wireless_dev *wdev)
{
  return container_of(wdev, struct mtlk_cfg_vif, wdev);
}

static struct mtlk_cfg_vif *ndev_to_vif(struct net_device *dev)
{
  return wdev_to_vif(dev->ieee80211_ptr);
}

/********************************************************************
 * Band / rate / channel description: 2.4 GHz 802.11b/g/n, 5 GHz 802.11a/n.
 * The wiphy gets the bands that the card's EEPROM has calibration for.
 ********************************************************************/
#define RATE(r) { .bitrate = (r) }
static struct ieee80211_rate mtlk_rates_5ghz[] = {
  RATE(60), RATE(90), RATE(120), RATE(180),
  RATE(240), RATE(360), RATE(480), RATE(540),
};

static struct ieee80211_rate mtlk_rates_2ghz[] = {
  RATE(10), RATE(20), RATE(55), RATE(110),
  RATE(60), RATE(90), RATE(120), RATE(180),
  RATE(240), RATE(360), RATE(480), RATE(540),
};

/* The core's rate index (bitrate.c) of each rate in mtlk_rates_2ghz: the
   802.11b rates with the long preamble, then the 802.11g rates, which have
   the indexes of the 802.11a rates */
static const u8 mtlk_rate_idx_2ghz[] = { 11, 12, 13, 14, 0, 1, 2, 3, 4, 5, 6, 7 };

#define CHAN2G(ch) { .band = NL80211_BAND_2GHZ, .hw_value = (ch), \
                     .center_freq = (ch) == 14 ? 2484 : 2407 + 5 * (ch) }
static const struct ieee80211_channel mtlk_channels_2ghz[] = {
  CHAN2G(1),  CHAN2G(2),  CHAN2G(3),  CHAN2G(4),  CHAN2G(5),
  CHAN2G(6),  CHAN2G(7),  CHAN2G(8),  CHAN2G(9),  CHAN2G(10),
  CHAN2G(11), CHAN2G(12), CHAN2G(13), CHAN2G(14),
};

#define CHAN5G(ch) { .band = NL80211_BAND_5GHZ, .hw_value = (ch), \
                     .center_freq = 5000 + 5 * (ch) }
static const struct ieee80211_channel mtlk_channels_5ghz[] = {
  CHAN5G(36),  CHAN5G(40),  CHAN5G(44),  CHAN5G(48),
  CHAN5G(52),  CHAN5G(56),  CHAN5G(60),  CHAN5G(64),
  CHAN5G(100), CHAN5G(104), CHAN5G(108), CHAN5G(112),
  CHAN5G(116), CHAN5G(120), CHAN5G(124), CHAN5G(128),
  CHAN5G(132), CHAN5G(136), CHAN5G(140),
  CHAN5G(149), CHAN5G(153), CHAN5G(157), CHAN5G(161), CHAN5G(165),
};

static const u32 mtlk_cipher_suites[] = {
  WLAN_CIPHER_SUITE_WEP40,
  WLAN_CIPHER_SUITE_WEP104,
  WLAN_CIPHER_SUITE_TKIP,
  WLAN_CIPHER_SUITE_CCMP,
  WLAN_CIPHER_SUITE_AES_CMAC,
};

static struct ieee80211_supported_band *
mtlk_cfg80211_make_band(enum nl80211_band which)
{
  bool is_2ghz = which == NL80211_BAND_2GHZ;
  struct ieee80211_supported_band *band;
  struct ieee80211_channel *chans;

  band = kzalloc(sizeof(*band), GFP_KERNEL);
  if (is_2ghz)
    chans = kmemdup(mtlk_channels_2ghz, sizeof(mtlk_channels_2ghz), GFP_KERNEL);
  else
    chans = kmemdup(mtlk_channels_5ghz, sizeof(mtlk_channels_5ghz), GFP_KERNEL);
  if (!band || !chans) {
    kfree(band);
    kfree(chans);
    return NULL;
  }

  band->band       = which;
  band->channels   = chans;
  if (is_2ghz) {
    band->n_channels = ARRAY_SIZE(mtlk_channels_2ghz);
    band->bitrates   = mtlk_rates_2ghz;
    band->n_bitrates = ARRAY_SIZE(mtlk_rates_2ghz);
  } else {
    band->n_channels = ARRAY_SIZE(mtlk_channels_5ghz);
    band->bitrates   = mtlk_rates_5ghz;
    band->n_bitrates = ARRAY_SIZE(mtlk_rates_5ghz);
  }

  band->ht_cap.ht_supported = true;
  band->ht_cap.cap = IEEE80211_HT_CAP_LDPC_CODING |
                     IEEE80211_HT_CAP_SUP_WIDTH_20_40 |
                     IEEE80211_HT_CAP_SGI_20 |
                     IEEE80211_HT_CAP_SGI_40 |
                     IEEE80211_HT_CAP_MAX_AMSDU;
  band->ht_cap.ampdu_factor  = IEEE80211_HT_MAX_AMPDU_64K;
  band->ht_cap.ampdu_density = IEEE80211_HT_MPDU_DENSITY_4;
  band->ht_cap.mcs.rx_mask[0] = 0xff;
  band->ht_cap.mcs.rx_mask[1] = 0xff;
  band->ht_cap.mcs.tx_params  = IEEE80211_HT_MCS_TX_DEFINED;

  return band;
}

static void mtlk_cfg80211_free_bands(struct ieee80211_supported_band **bands)
{
  int i;

  for (i = 0; i < NUM_NL80211_BANDS; i++) {
    if (bands[i]) {
      kfree(bands[i]->channels);
      kfree(bands[i]);
      bands[i] = NULL;
    }
  }
}

/* Makes the bands that the card's EEPROM has calibration for. Returns false
   when the EEPROM has none or the memory runs out. */
static bool mtlk_cfg80211_make_bands(struct _mtlk_df_user_t *df_user, struct net_device *ndev,
                                     struct ieee80211_supported_band **bands)
{
  bool any = false;

  if (mtlk_df_user_cfg_band_supported(df_user, true)) {
    bands[NL80211_BAND_2GHZ] = mtlk_cfg80211_make_band(NL80211_BAND_2GHZ);
    if (!bands[NL80211_BAND_2GHZ])
      goto fail;
    any = true;
  }
  if (mtlk_df_user_cfg_band_supported(df_user, false)) {
    bands[NL80211_BAND_5GHZ] = mtlk_cfg80211_make_band(NL80211_BAND_5GHZ);
    if (!bands[NL80211_BAND_5GHZ])
      goto fail;
    any = true;
  }
  if (any) {
    netdev_info(ndev, "bands:%s%s\n", bands[NL80211_BAND_2GHZ] ? " 2.4 GHz" : "",
                bands[NL80211_BAND_5GHZ] ? " 5 GHz" : "");
    return true;
  }
  netdev_err(ndev, "the EEPROM has calibration for neither band\n");
fail:
  mtlk_cfg80211_free_bands(bands);
  return false;
}

/********************************************************************
 * Helpers for the cfg80211 operations
 ********************************************************************/
static int mtlk_cfg_set_channel(struct mtlk_cfg_vif *vif, u32 channel)
{
  return mtlk_df_user_cfg_set_int(vif->df_user, PRM_ID_CHANNEL, channel);
}

static int mtlk_cfg_set_ssid(struct mtlk_cfg_vif *vif, const u8 *ssid, size_t len)
{
  char buf[IEEE80211_MAX_SSID_LEN + 1];
  u16 buf_len = len;

  if (!len || len > IEEE80211_MAX_SSID_LEN)
    return -EINVAL;
  memset(buf, 0, sizeof(buf));
  memcpy(buf, ssid, len);
  return mtlk_df_user_cfg_set_param(vif->df_user, PRM_ID_ESSID, buf, &buf_len);
}

/* Pick the security element the firmware should advertise: RSN (WPA2)
   first, otherwise the WPA1 vendor element. */
static const u8 *mtlk_cfg_find_sec_ie(const u8 *ies, size_t len)
{
  static const u8 wpa_oui[] = { 0x00, 0x50, 0xf2, 0x01 };
  const u8 *ie;

  ie = cfg80211_find_ie(MTLK_CFG_RSN_EID, ies, len);
  if (ie)
    return ie;
  return cfg80211_find_vendor_ie(0x0050f2, wpa_oui[3], ies, len);
}

/* RSN capability bits for protected management frames (802.11w), as in
   hostapd's wpa_common.h */
#define MTLK_RSN_CAP_MFPR BIT(6)
#define MTLK_RSN_CAP_MFPC BIT(7)

/* The RSN capabilities field of an RSN element, 0 if it has none */
static u16 mtlk_cfg_rsn_caps(const u8 *ie)
{
  size_t len, pos = 2 + 4; /* version, group cipher */
  int i;

  if (!ie || ie[0] != MTLK_CFG_RSN_EID)
    return 0;
  len = ie[1];
  ie += 2;
  for (i = 0; i < 2; i++) { /* pairwise ciphers, then key management suites */
    if (pos + 2 > len)
      return 0;
    pos += 2 + 4 * (size_t)get_unaligned_le16(ie + pos);
  }
  if (pos + 2 > len)
    return 0;
  return get_unaligned_le16(ie + pos);
}

static int mtlk_cfg_apply_beacon(struct mtlk_cfg_vif *vif,
                                 struct cfg80211_beacon_data *beacon)
{
  const u8 *ie = NULL;
  size_t len;
  int res;

  if (beacon->tail && beacon->tail_len)
    ie = mtlk_cfg_find_sec_ie(beacon->tail, beacon->tail_len);
  if (!ie && beacon->beacon_ies && beacon->beacon_ies_len)
    ie = mtlk_cfg_find_sec_ie(beacon->beacon_ies, beacon->beacon_ies_len);
  len = ie ? ie[1] + 2 : 0;

  /* hostapd updates the beacon periodically (BSS load); skip the firmware
     request when the security IE has not changed. */
  if (vif->sec_ie_valid && len == vif->sec_ie_len &&
      (!len || !memcmp(ie, vif->sec_ie, len)))
    return 0;

  res = mtlk_df_user_cfg_set_sec_ie(vif->df_user, ie, len);
  vif->sec_ie_valid = !res;
  if (!res) {
    vif->sec_ie_len = len;
    if (len)
      memcpy(vif->sec_ie, ie, len);
  }
  return res;
}

/********************************************************************
 * cfg80211 operations
 ********************************************************************/
static int mtlk_cfg_change_virtual_intf(struct wiphy *wiphy, struct net_device *dev,
                                        enum nl80211_iftype type,
                                        struct vif_params *params)
{
  if (type != NL80211_IFTYPE_AP)
    return -EOPNOTSUPP;
  dev->ieee80211_ptr->iftype = type;
  return 0;
}

/* The core turns the limit into the firmware's power offset when the AP
   starts (_mtlk_core_apply_tx_power_user_limit), so a change takes effect
   at the next start_ap. */
static int mtlk_cfg_set_tx_power(struct wiphy *wiphy, struct wireless_dev *wdev,
#if MTLK_CFG80211_VERSION >= KERNEL_VERSION(6, 17, 0)
                                 int radio_idx,
#endif
                                 enum nl80211_tx_power_setting type, int mbm)
{
  struct mtlk_cfg80211 *cfg = wiphy_to_cfg(wiphy);
  int res;

  if (type == NL80211_TX_POWER_AUTOMATIC) {
    res = mtlk_df_user_cfg_set_int(cfg->master.df_user, PRM_ID_TX_POWER_USER_LIMIT, 0);
    if (!res)
      res = mtlk_df_user_cfg_set_int(cfg->master.df_user, PRM_ID_POWER_SELECTION, 0);
    return res;
  }
  return mtlk_df_user_cfg_set_int(cfg->master.df_user, PRM_ID_TX_POWER_USER_LIMIT,
                                  max(MBM_TO_DBM(mbm), 1));
}

static int mtlk_cfg_apply_acl(struct mtlk_cfg_vif *vif, const struct cfg80211_acl_data *acl);

/* Radio settings: only the master VAP's start sets them; the core
   pre-activates the radio (channel, ProgModels) with the master's values
   when the first network starts. */
static int mtlk_cfg_start_radio(struct mtlk_cfg80211 *cfg, struct cfg80211_ap_settings *s,
                                bool *dfs)
{
  struct mtlk_cfg_vif *vif = &cfg->master;
  struct net_device *dev = vif->ndev;
  struct ieee80211_channel *chan = s->chandef.chan;
  bool forty = s->chandef.width == NL80211_CHAN_WIDTH_40;
  int res;

  res = mtlk_df_user_cfg_set_int(vif->df_user, PRM_ID_SPECTRUM_MODE, forty ? 1 : 0);
  if (res)
    netdev_warn(dev, "channel width not accepted (%d)\n", res);
  if (forty)
    /* 0 = secondary channel above, 1 = below (ALTERNATE_UPPER/LOWER) */
    mtlk_df_user_cfg_set_int(vif->df_user, PRM_ID_AOCS_BONDING,
                             s->chandef.center_freq1 > chan->center_freq ? 0 : 1);

  /* With DFS_OFFLOAD the firmware runs the radar check; turn radar
     detection on only where the regulatory rules require it. */
  *dfs = cfg80211_chandef_dfs_required(cfg->wiphy, &s->chandef, NL80211_IFTYPE_AP) > 0;
  res = mtlk_df_user_cfg_set_int(vif->df_user, PRM_ID_11H_RADAR_DETECTION, *dfs || radar_test);
  if (res) {
    netdev_err(dev, "radar detection setting not accepted (%d)\n", res);
    return res;
  }

  if (s->ht_cap) {
    /* hostapd advertises short guard interval support in its HT capabilities
       (OpenWrt: short_gi_20, short_gi_40). The firmware has one switch for
       each direction and sends it at the AP start. */
    u16 cap = le16_to_cpu(s->ht_cap->cap_info);
    u32 sgi = !!(cap & (forty ? IEEE80211_HT_CAP_SGI_40 : IEEE80211_HT_CAP_SGI_20));

    mtlk_df_user_cfg_set_int(vif->df_user, PRM_USE_SHORT_CYCLIC_PREFIX_RX, sgi);
    mtlk_df_user_cfg_set_int(vif->df_user, PRM_USE_SHORT_CYCLIC_PREFIX_TX, sgi);
    netdev_info(dev, "short guard interval %s\n", sgi ? "on" : "off");

    /* LDPC (OpenWrt: ldpc) is the firmware's "advanced coding" */
    mtlk_df_user_cfg_set_int(vif->df_user, MIB_ADVANCED_CODING_SUPPORTED,
                             !!(cap & IEEE80211_HT_CAP_LDPC_CODING));
  }

  res = mtlk_cfg_set_channel(vif, chan->hw_value);
  if (res) {
    netdev_err(dev, "set channel %d failed (%d)\n", chan->hw_value, res);
    return res;
  }
  if (s->beacon_interval)
    mtlk_df_user_cfg_set_int(vif->df_user, MIB_BEACON_PERIOD, s->beacon_interval);
  return 0;
}

static int mtlk_cfg_start_ap(struct wiphy *wiphy, struct net_device *dev,
                             struct cfg80211_ap_settings *s)
{
  struct mtlk_cfg80211 *cfg = wiphy_to_cfg(wiphy);
  struct mtlk_cfg_vif *vif = ndev_to_vif(dev);
  struct ieee80211_channel *chan = s->chandef.chan;
  bool ht = s->chandef.width != NL80211_CHAN_WIDTH_20_NOHT;
  unsigned long flags;
  bool dfs = false, cac;
  int res;

  if (!chan)
    return -EINVAL;

  netdev_info(dev, "start AP: ssid %.*s, channel %d, width %d, beacon %d, dtim %d, hidden %d\n",
              (int)s->ssid_len, s->ssid, chan->hw_value, s->chandef.width,
              s->beacon_interval, s->dtim_period, s->hidden_ssid);

  if (!vif->is_master && !cfg->master.ap_started) {
    netdev_err(dev, "start the first network on %s first\n", cfg->master.ndev->name);
    return -ENOLINK;
  }

  res = mtlk_df_user_cfg_set_net_mode(vif->df_user, chan->band == NL80211_BAND_2GHZ, ht);
  if (res)
    netdev_warn(dev, "network mode not accepted (%d)\n", res);

  if (vif->is_master) {
    res = mtlk_cfg_start_radio(cfg, s, &dfs);
    if (res)
      return res;
  }

  res = mtlk_cfg_set_ssid(vif, s->ssid, s->ssid_len);
  if (res) {
    netdev_err(dev, "set SSID failed (%d)\n", res);
    return res;
  }

  mtlk_df_user_cfg_set_int(vif->df_user, PRM_ID_HIDDEN_SSID,
                           s->hidden_ssid != NL80211_HIDDEN_SSID_NOT_IN_USE);
  if (s->dtim_period)
    mtlk_df_user_cfg_set_int(vif->df_user, MIB_DTIM_PERIOD, s->dtim_period);

  vif->sec_ie_valid = false;
  res = mtlk_cfg_apply_beacon(vif, &s->beacon);
  if (res) {
    netdev_err(dev, "set security element failed (%d)\n", res);
    return res;
  }

  /* The firmware takes the protected management frame settings at
     activation, from the RSN capabilities that hostapd advertises */
  {
    u16 caps = mtlk_cfg_rsn_caps(vif->sec_ie_len ? vif->sec_ie : NULL);
    u32 pmf = !!(caps & MTLK_RSN_CAP_MFPC), pmf_req = !!(caps & MTLK_RSN_CAP_MFPR);

    res = mtlk_df_user_cfg_set_int(vif->df_user, PRM_ID_PMF_ACTIVATED, pmf);
    if (!res)
      res = mtlk_df_user_cfg_set_int(vif->df_user, PRM_ID_PMF_REQUIRED, pmf_req);
    if (res)
      return res;
    if (pmf)
      netdev_info(dev, "protected management frames %s\n", pmf_req ? "required" : "optional");
  }

  /* The driver disconnects a station after this much inactivity and sends
     idle stations an empty frame (PRM_ID_STA_KEEPALIVE_INTERVAL) before that */
  if (s->inactivity_timeout) {
    mtlk_df_user_cfg_set_int(vif->df_user, PRM_ID_STA_KEEPALIVE_TIMEOUT,
                             s->inactivity_timeout * MSEC_PER_SEC);
    netdev_info(dev, "station inactivity limit %u s\n", s->inactivity_timeout);
  }

  if (s->acl) {
    res = mtlk_cfg_apply_acl(vif, s->acl);
    if (res)
      return res;
  }

  if (vif->is_master) {
    cfg->chandef = s->chandef;
    spin_lock_irqsave(&cfg->dfs_lock, flags);
    cfg->cac_reported = false;
    cfg->cac_radar = false;
    spin_unlock_irqrestore(&cfg->dfs_lock, flags);
  }

  res = mtlk_df_user_cfg_activate(vif->df_user);
  if (res) {
    netdev_err(dev, "firmware did not start the AP (%d)\n", res);
    if (vif->is_master)
      mtlk_cfg80211_dfs_event(cfg, MTLK_CFG_DFS_AP_STOPPED, 0, 0);
    return res;
  }

  if (vif->is_master) {
    spin_lock_irqsave(&cfg->dfs_lock, flags);
    cac = cfg->cac_reported;
    spin_unlock_irqrestore(&cfg->dfs_lock, flags);
    if (dfs && !cac) {
      /* hostapd would wait for a radar check that never ends */
      netdev_err(dev, "channel %d needs a radar check, but the driver's regulatory table has none for it\n",
                 chan->hw_value);
      mtlk_df_user_cfg_deactivate(vif->df_user);
      return -EINVAL;
    }
  }

  vif->ap_started = true;
  netif_carrier_on(dev);
  return 0;
}

static int mtlk_cfg_change_beacon(struct wiphy *wiphy, struct net_device *dev,
                                  struct cfg80211_ap_update *info)
{
  return mtlk_cfg_apply_beacon(ndev_to_vif(dev), &info->beacon);
}

static int mtlk_cfg_stop_ap(struct wiphy *wiphy, struct net_device *dev,
                            unsigned int link_id)
{
  struct mtlk_cfg80211 *cfg = wiphy_to_cfg(wiphy);
  struct mtlk_cfg_vif *vif = ndev_to_vif(dev);

  if (!vif->ap_started)
    return 0;
  netif_carrier_off(dev);
  vif->ap_started = false;
  if (vif->is_master)
    mtlk_cfg80211_dfs_event(cfg, MTLK_CFG_DFS_AP_STOPPED, 0, 0);
  return mtlk_df_user_cfg_deactivate(vif->df_user);
}

static int mtlk_cfg_add_key(struct wiphy *wiphy, struct net_device *dev,
                            int link_id, u8 key_index, bool pairwise,
                            const u8 *mac_addr, struct key_params *params)
{
  static const u8 bcast[ETH_ALEN] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
  const u8 *addr = pairwise && mac_addr ? mac_addr : bcast;
  u16 alg;

  switch (params->cipher) {
  case WLAN_CIPHER_SUITE_WEP40:
  case WLAN_CIPHER_SUITE_WEP104:
    alg = IW_ENCODE_ALG_WEP;
    break;
  case WLAN_CIPHER_SUITE_TKIP:
    alg = IW_ENCODE_ALG_TKIP;
    break;
  case WLAN_CIPHER_SUITE_CCMP:
    alg = IW_ENCODE_ALG_CCMP;
    break;
  case WLAN_CIPHER_SUITE_AES_CMAC:
    alg = IW_ENCODE_ALG_AES_CMAC;
    break;
  default:
    return -EOPNOTSUPP;
  }

  return mtlk_df_user_cfg_set_key(ndev_to_vif(dev)->df_user, alg, key_index, addr,
                                  params->key, params->key_len,
                                  params->seq && params->seq_len >= 6 ? params->seq : NULL);
}

static int mtlk_cfg_del_key(struct wiphy *wiphy, struct net_device *dev,
                            int link_id, u8 key_index, bool pairwise,
                            const u8 *mac_addr)
{
  /* Does nothing: the core clears the group key when the AP stops
     (reset_security_stuff, from _mtlk_core_deactivate). */
  return 0;
}

static int mtlk_cfg_set_default_key(struct wiphy *wiphy, struct net_device *dev,
                                    int link_id, u8 key_index,
                                    bool unicast, bool multicast)
{
  return 0;
}

static int mtlk_cfg_set_default_mgmt_key(struct wiphy *wiphy, struct net_device *dev,
                                         int link_id, u8 key_index)
{
  return 0;
}

static int mtlk_cfg_del_station(struct wiphy *wiphy, struct net_device *dev,
                                struct station_del_parameters *params)
{
  static const u8 bcast[ETH_ALEN] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
  const u8 *mac = params->mac ? params->mac : bcast;
  u16 reason = params->reason_code ? params->reason_code :
               WLAN_REASON_PREV_AUTH_NOT_VALID;
  /* The firmware sends a deauthentication for a disassociation too */
  int res = mtlk_df_user_cfg_disconnect_sta(ndev_to_vif(dev)->df_user, mac, reason);

  /* hostapd flushes all stations before the AP is up; don't fail that */
  return is_broadcast_ether_addr(mac) ? 0 : res;
}

static int mtlk_cfg_change_station(struct wiphy *wiphy, struct net_device *dev,
                                   const u8 *mac, struct station_parameters *params)
{
  /* The firmware opens the data port itself once the pairwise key is set. */
  return 0;
}

static void mtlk_cfg_fill_sinfo(const struct mtlk_cfg_sta_info *info,
                                struct station_info *sinfo)
{
  sinfo->filled |= BIT_ULL(NL80211_STA_INFO_INACTIVE_TIME) |
                   BIT_ULL(NL80211_STA_INFO_CONNECTED_TIME) |
                   BIT_ULL(NL80211_STA_INFO_RX_BYTES64) |
                   BIT_ULL(NL80211_STA_INFO_TX_BYTES64) |
                   BIT_ULL(NL80211_STA_INFO_RX_PACKETS) |
                   BIT_ULL(NL80211_STA_INFO_TX_PACKETS);
  sinfo->inactive_time  = info->inactive_ms;
  sinfo->connected_time = info->connected_s;
  sinfo->rx_bytes       = info->rx_bytes;
  sinfo->tx_bytes       = info->tx_bytes;
  sinfo->rx_packets     = info->rx_packets;
  sinfo->tx_packets     = info->tx_packets;

  if (info->has_signal) {
    /* info->signal is already an average over recent frames; iwinfo and
       LuCI read only signal_avg. */
    sinfo->filled |= BIT_ULL(NL80211_STA_INFO_SIGNAL) |
                     BIT_ULL(NL80211_STA_INFO_SIGNAL_AVG);
    sinfo->signal = info->signal;
    sinfo->signal_avg = info->signal;
  }
  if (info->tx_rate) {
    sinfo->filled |= BIT_ULL(NL80211_STA_INFO_TX_BITRATE);
    sinfo->txrate.legacy = info->tx_rate;
  }
  if (info->rx_rate) {
    sinfo->filled |= BIT_ULL(NL80211_STA_INFO_RX_BITRATE);
    sinfo->rxrate.legacy = info->rx_rate;
  }
}

static int mtlk_cfg_get_station(struct wiphy *wiphy, struct net_device *dev,
                                const u8 *mac, struct station_info *sinfo)
{
  struct mtlk_cfg_sta_info info;

  if (mtlk_df_user_cfg_get_sta(ndev_to_vif(dev)->df_user, 0, mac, &info))
    return -ENOENT;
  mtlk_cfg_fill_sinfo(&info, sinfo);
  return 0;
}

static int mtlk_cfg_dump_station(struct wiphy *wiphy, struct net_device *dev,
                                 int idx, u8 *mac, struct station_info *sinfo)
{
  struct mtlk_cfg_sta_info info;

  if (mtlk_df_user_cfg_get_sta(ndev_to_vif(dev)->df_user, idx, NULL, &info))
    return -ENOENT;
  memcpy(mac, info.addr, ETH_ALEN);
  mtlk_cfg_fill_sinfo(&info, sinfo);
  return 0;
}

/* The firmware measures no noise floor per channel, so there is no survey to
   report. With an empty survey, hostapd's automatic channel choice (ACS) falls
   back to counting the networks that the scan found on each channel. */
static int mtlk_cfg_dump_survey(struct wiphy *wiphy, struct net_device *dev,
                                int idx, struct survey_info *survey)
{
  return -ENOENT;
}

static int mtlk_cfg_change_bss(struct wiphy *wiphy, struct net_device *dev,
                               struct bss_parameters *params)
{
  /* With AP forwarding off, the driver passes frames between stations up to
     the bridge, which does not send a frame back out of the port it came
     from, so the stations cannot reach each other. */
  struct mtlk_cfg_vif *vif = ndev_to_vif(dev);

  /* hostapd sends the setting with every beacon update */
  if (params->ap_isolate >= 0 && params->ap_isolate != vif->ap_isolate) {
    int res = mtlk_df_user_cfg_set_int(vif->df_user, PRM_ID_AP_FORWARDING,
                                       !params->ap_isolate);
    if (res)
      return res;
    vif->ap_isolate = params->ap_isolate;
    netdev_info(dev, "client isolation %s\n", params->ap_isolate ? "on" : "off");
  }
  return 0;
}

static int mtlk_cfg_set_txq_params(struct wiphy *wiphy, struct net_device *dev,
                                   struct ieee80211_txq_params *params)
{
  return 0;
}

/* MIB_ACL_MODE values, from Lantiq's UGW scripts
   (host_api/UGWWirelessParamsConversion.csv): 0 = off, 1 = allow listed, 2 = deny listed */
enum {
  MTLK_ACL_MODE_OFF   = 0,
  MTLK_ACL_MODE_ALLOW = 1,
  MTLK_ACL_MODE_DENY  = 2,
};

/* The firmware checks each station against its MAC list (MIB_ACL) when the
   station associates; hostapd never sees those frames, so it hands its
   macaddr_acl list to the driver. */
static int mtlk_cfg_apply_acl(struct mtlk_cfg_vif *vif, const struct cfg80211_acl_data *acl)
{
  struct sockaddr *addrs;
  u16 len = 1;
  u32 mode;
  int i, res;

  addrs = kcalloc(max(acl->n_acl_entries, 1), sizeof(*addrs), GFP_KERNEL);
  if (!addrs)
    return -ENOMEM;

  /* A zero address clears the driver's list (mtlk_core_del_acl) */
  res = mtlk_df_user_cfg_set_param(vif->df_user, PRM_ID_ACL_DEL, addrs, &len);
  if (res)
    goto out;

  if (acl->n_acl_entries) {
    for (i = 0; i < acl->n_acl_entries; i++)
      memcpy(addrs[i].sa_data, acl->mac_addrs[i].addr, ETH_ALEN);
    len = acl->n_acl_entries;
    res = mtlk_df_user_cfg_set_param(vif->df_user, PRM_ID_ACL, addrs, &len);
    if (res)
      goto out;
  }

  mode = acl->acl_policy == NL80211_ACL_POLICY_DENY_UNLESS_LISTED ?
         MTLK_ACL_MODE_ALLOW : MTLK_ACL_MODE_DENY;
  if (acl->acl_policy == NL80211_ACL_POLICY_ACCEPT_UNLESS_LISTED && !acl->n_acl_entries)
    mode = MTLK_ACL_MODE_OFF;
  res = mtlk_df_user_cfg_set_int(vif->df_user, MIB_ACL_MODE, mode);
  netdev_info(vif->ndev, "MAC filter: %s, %u addresses\n",
              mode == MTLK_ACL_MODE_ALLOW ? "allow listed" :
              mode == MTLK_ACL_MODE_DENY ? "deny listed" : "off",
              acl->n_acl_entries);
out:
  kfree(addrs);
  return res;
}

static int mtlk_cfg_set_mac_acl(struct wiphy *wiphy, struct net_device *dev,
                                const struct cfg80211_acl_data *acl)
{
  return mtlk_cfg_apply_acl(ndev_to_vif(dev), acl);
}

static int mtlk_cfg_set_wiphy_params(struct wiphy *wiphy,
#if MTLK_CFG80211_VERSION >= KERNEL_VERSION(6, 17, 0)
                                     int radio_idx,
#endif
                                     u32 changed)
{
  struct mtlk_cfg80211 *cfg = wiphy_to_cfg(wiphy);
  int res;

  if (changed & WIPHY_PARAM_RTS_THRESHOLD) {
    /* (u32)-1 turns RTS off: no frame is longer than the largest threshold */
    u32 thr = wiphy->rts_threshold == (u32)-1 ? IEEE80211_MAX_RTS_THRESHOLD :
              max_t(u32, wiphy->rts_threshold, MTLK_RTS_THRESHOLD_MIN);

    res = mtlk_df_user_cfg_set_int(cfg->master.df_user, MIB_RTS_THRESHOLD, thr);
    if (res)
      return res;
  }
  if (changed & WIPHY_PARAM_RETRY_SHORT) {
    res = mtlk_df_user_cfg_set_int(cfg->master.df_user, MIB_SHORT_RETRY_LIMIT, wiphy->retry_short);
    if (res)
      return res;
  }
  if (changed & WIPHY_PARAM_RETRY_LONG) {
    res = mtlk_df_user_cfg_set_int(cfg->master.df_user, MIB_LONG_RETRY_LIMIT, wiphy->retry_long);
    if (res)
      return res;
  }
  return 0;
}

/* The core's rate table (bitrate.c): index 0-7 are the 802.11a/g rates in
   the order of mtlk_rates_5ghz, 11-14 the 802.11b rates with the long
   preamble, 15-30 HT MCS 0-15. */
#define MTLK_RATE_IDX_HT_MCS0 15

/* The band of the radio: the current channel's, or the only band the card
   has. A card with both bands starts on 5 GHz. */
static enum nl80211_band mtlk_cfg_band(struct mtlk_cfg80211 *cfg)
{
  if (cfg->chandef.chan)
    return cfg->chandef.chan->band;
  return cfg->wiphy->bands[NL80211_BAND_5GHZ] ? NL80211_BAND_5GHZ : NL80211_BAND_2GHZ;
}

/* Forces the rate with core index idx, or lets the firmware choose when idx
   is negative. */
static int mtlk_cfg_force_rate(struct mtlk_cfg80211 *cfg, u32 id, int idx)
{
  char buf[12];
  u16 len;

  if (idx < 0)
    strscpy(buf, "auto", sizeof(buf));
  else
    snprintf(buf, sizeof(buf), "%d", idx);
  len = strlen(buf) + 1;
  return mtlk_df_user_cfg_set_param(cfg->master.df_user, id, buf, &len);
}

/* The bit number of the only rate in mask, -1 when mask allows every rate
   in all, -EINVAL otherwise */
static int mtlk_cfg_single_rate(u32 mask, u32 all)
{
  mask &= all;
  if (mask == all)
    return -1;
  if (hweight32(mask) == 1)
    return __ffs(mask);
  return -EINVAL;
}

/* The firmware either chooses the rate itself or sends every frame at one
   forced rate, separately for 802.11a and for HT stations. The setting
   applies to the whole radio. */
static int mtlk_cfg_set_bitrate_mask(struct wiphy *wiphy, struct net_device *dev,
                                     unsigned int link_id, const u8 *peer,
                                     const struct cfg80211_bitrate_mask *mask)
{
  struct mtlk_cfg80211 *cfg = wiphy_to_cfg(wiphy);
  enum nl80211_band which = mtlk_cfg_band(cfg);
  const struct ieee80211_supported_band *band = wiphy->bands[which];
  u32 ht_all = band->ht_cap.mcs.rx_mask[0] | band->ht_cap.mcs.rx_mask[1] << 8;
  u32 ht = mask->control[which].ht_mcs[0] |
           mask->control[which].ht_mcs[1] << 8;
  int legacy, legacy_idx, mcs, res;

  if (peer)
    return -EOPNOTSUPP;
  legacy = mtlk_cfg_single_rate(mask->control[which].legacy,
                                BIT(band->n_bitrates) - 1);
  mcs = mtlk_cfg_single_rate(ht, ht_all);
  if (legacy == -EINVAL || mcs == -EINVAL) {
    netdev_err(dev, "the firmware forces one rate or none; give one rate or all\n");
    return -EINVAL;
  }

  legacy_idx = legacy;
  if (legacy >= 0 && which == NL80211_BAND_2GHZ)
    legacy_idx = mtlk_rate_idx_2ghz[legacy];
  res = mtlk_cfg_force_rate(cfg, PRM_ID_LEGACY_FORCE_RATE, legacy_idx);
  if (!res)
    res = mtlk_cfg_force_rate(cfg, PRM_ID_HT_FORCE_RATE,
                              mcs < 0 ? -1 : MTLK_RATE_IDX_HT_MCS0 + mcs);
  if (!res)
    netdev_info(dev, "transmit rate: legacy %s%d, HT %s%d\n",
                legacy < 0 ? "auto " : "", legacy < 0 ? 0 : band->bitrates[legacy].bitrate / 10,
                mcs < 0 ? "auto " : "MCS ", mcs < 0 ? 0 : mcs);
  return res;
}

static int mtlk_cfg_get_tx_power(struct wiphy *wiphy, struct wireless_dev *wdev,
#if MTLK_CFG80211_VERSION >= KERNEL_VERSION(6, 17, 0)
                                 int radio_idx,
#endif
#if MTLK_CFG80211_VERSION >= KERNEL_VERSION(6, 14, 0)
                                 unsigned int link_id,
#endif
                                 int *dbm)
{
  struct mtlk_cfg80211 *cfg = wiphy_to_cfg(wiphy);
  s32 value;
  int res;

  if (!cfg->master.ap_started)
    return -ENODATA;
  /* The core reports the total of all antennas in dBm
     (mtlk_get_total_tx_power_dBm). */
  res = mtlk_df_user_cfg_get_int(cfg->master.df_user, MIB_TX_POWER, &value);
  if (res)
    return res;
  *dbm = value;
  return 0;
}

static int mtlk_cfg_get_channel(struct wiphy *wiphy, struct wireless_dev *wdev,
                                unsigned int link_id, struct cfg80211_chan_def *chandef)
{
  struct mtlk_cfg80211 *cfg = wiphy_to_cfg(wiphy);

  if (!wdev_to_vif(wdev)->ap_started)
    return -ENODATA;
  *chandef = cfg->chandef;
  return 0;
}

/* hostapd's nl80211 driver refuses a wiphy that lists neither
   NL80211_CMD_AUTHENTICATE nor NL80211_CMD_CONNECT, and cfg80211 lists
   NL80211_CMD_CONNECT only when the driver has a connect op. The card runs
   only as an AP, so both ops refuse. */
static int mtlk_cfg_connect(struct wiphy *wiphy, struct net_device *dev,
                            struct cfg80211_connect_params *sme)
{
  return -EOPNOTSUPP;
}

static int mtlk_cfg_disconnect(struct wiphy *wiphy, struct net_device *dev,
                               u16 reason_code)
{
  return -EOPNOTSUPP;
}

/********************************************************************
 * Scan
 *
 * The core scans the whole band (MTLK_CORE_REQ_START_SCANNING) and calls
 * mtlk_cfg80211_scan_complete() from its serialized context when the scan
 * ends, also when the scan fails or is terminated. Reading the results is
 * another core request, which waits for that same context, so a work item
 * reads them and reports the scan as done.
 ********************************************************************/
static struct cfg80211_scan_request *mtlk_cfg_take_scan_req(struct mtlk_cfg80211 *cfg)
{
  struct cfg80211_scan_request *req;

  spin_lock_bh(&cfg->scan_lock);
  req = cfg->scan_req;
  cfg->scan_req = NULL;
  spin_unlock_bh(&cfg->scan_lock);
  return req;
}

static void mtlk_cfg_report_bss(void *ctx, const struct mtlk_cfg_bss *b)
{
  struct mtlk_cfg80211 *cfg = ctx;
  enum nl80211_band band = b->is_2ghz ? NL80211_BAND_2GHZ : NL80211_BAND_5GHZ;
  struct ieee80211_channel *chan;
  struct cfg80211_bss *bss;

  chan = ieee80211_get_channel(cfg->wiphy, ieee80211_channel_to_frequency(b->channel, band));
  if (!chan)
    return;
  bss = cfg80211_inform_bss(cfg->wiphy, chan, CFG80211_BSS_FTYPE_UNKNOWN,
                            b->bssid, b->tsf, b->capability, b->beacon_interval,
                            b->ies, b->ies_len, b->signal * 100, GFP_KERNEL);
  cfg80211_put_bss(cfg->wiphy, bss);
}

static void mtlk_cfg_scan_work(struct work_struct *work)
{
  struct mtlk_cfg80211 *cfg = container_of(work, struct mtlk_cfg80211, scan_work);
  struct cfg80211_scan_info info = {};
  struct cfg80211_scan_request *req;
  int res;

  req = mtlk_cfg_take_scan_req(cfg);
  if (!req)
    return;
  res = mtlk_df_user_cfg_get_scan_results(cfg->master.df_user, mtlk_cfg_report_bss, cfg);
  if (res)
    netdev_warn(cfg->master.ndev, "reading the scan results failed (%d)\n", res);
  info.aborted = res != 0;
  cfg80211_scan_done(req, &info);
}

static int mtlk_cfg_scan(struct wiphy *wiphy, struct cfg80211_scan_request *req)
{
  struct mtlk_cfg80211 *cfg = wiphy_to_cfg(wiphy);
  int res;

  spin_lock_bh(&cfg->scan_lock);
  if (cfg->scan_req) {
    spin_unlock_bh(&cfg->scan_lock);
    return -EBUSY;
  }
  cfg->scan_req = req;
  spin_unlock_bh(&cfg->scan_lock);

  /* The core returns success without a new scan when a scan already runs;
     the end of that scan then completes this request. */
  res = mtlk_df_user_cfg_start_scan(cfg->master.df_user);
  if (res && !mtlk_cfg_take_scan_req(cfg))
    return 0; /* the work item already reported this request */
  return res;
}

/********************************************************************
 * Extra networks: slave VAPs
 ********************************************************************/
static void mtlk_cfg_vif_init(struct mtlk_cfg80211 *cfg, struct mtlk_cfg_vif *vif,
                              struct net_device *ndev, struct _mtlk_df_user_t *df_user)
{
  memset(vif, 0, sizeof(*vif));
  vif->cfg            = cfg;
  vif->ndev           = ndev;
  vif->df_user        = df_user;
  vif->is_master      = vif == &cfg->master;
  vif->ap_isolate     = -1;
  vif->wdev.wiphy     = cfg->wiphy;
  vif->wdev.iftype    = NL80211_IFTYPE_AP;
  vif->wdev.netdev    = ndev;
  ndev->ieee80211_ptr = &vif->wdev;
}

static struct wireless_dev *mtlk_cfg_add_virtual_intf(struct wiphy *wiphy, const char *name,
                                                      unsigned char name_assign_type,
                                                      enum nl80211_iftype type,
                                                      struct vif_params *params)
{
  struct mtlk_cfg80211 *cfg = wiphy_to_cfg(wiphy);
  struct mtlk_cfg_vif *vif = NULL;
  struct net_device *ndev;
  u8 addr[ETH_ALEN];
  u32 i;
  int res;

  if (type != NL80211_IFTYPE_AP)
    return ERR_PTR(-EOPNOTSUPP);
  for (i = 1; i < cfg->max_vaps; i++) {
    if (cfg->slaves[i - 1].ndev)
      continue;
    /* del_virtual_intf frees the slot even when the core refused to delete
       the VAP; delete it now, or use another slot. */
    if (mtlk_df_user_cfg_vap_exists(cfg->master.df_user, i) &&
        mtlk_df_user_cfg_del_vap(cfg->master.df_user, i)) {
      netdev_warn(cfg->master.ndev, "VAP %u is still in use, skipping it\n", i);
      continue;
    }
    vif = &cfg->slaves[i - 1];
    break;
  }
  if (!vif)
    return ERR_PTR(-EBUSY);

  ndev = mtlk_df_user_cfg_add_vap(cfg->master.df_user, i);
  if (IS_ERR(ndev)) {
    netdev_err(cfg->master.ndev, "adding VAP %u failed (%ld)\n", i, PTR_ERR(ndev));
    return ERR_CAST(ndev);
  }

  /* The core gives a slave VAP no address. Without one from the caller,
     use the master's address as a locally administered address that
     differs per VAP. */
  if (params && is_valid_ether_addr(params->macaddr)) {
    ether_addr_copy(addr, params->macaddr);
  } else {
    ether_addr_copy(addr, cfg->master.ndev->dev_addr);
    addr[0] = (addr[0] | 0x02) ^ (i << 2);
  }
  res = mtlk_df_user_cfg_set_mac(ndev, addr);
  if (res)
    goto err_del;

  mtlk_cfg_vif_init(cfg, vif, ndev, netdev_priv(ndev));
  SET_NETDEV_DEV(ndev, wiphy_dev(wiphy));
  strscpy(ndev->name, name, IFNAMSIZ);
  ndev->name_assign_type = name_assign_type;
  res = cfg80211_register_netdevice(ndev);
  if (res)
    goto err_clear;

  netdev_info(ndev, "added VAP %u, address %pM\n", i, ndev->dev_addr);
  return &vif->wdev;

err_clear:
  ndev->ieee80211_ptr = NULL;
  vif->ndev = NULL;
err_del:
  netdev_err(cfg->master.ndev, "registering VAP %u as %s failed (%d)\n", i, name, res);
  mtlk_df_user_cfg_del_vap(cfg->master.df_user, i);
  return ERR_PTR(res);
}

static int mtlk_cfg_del_virtual_intf(struct wiphy *wiphy, struct wireless_dev *wdev)
{
  struct mtlk_cfg80211 *cfg = wiphy_to_cfg(wiphy);
  struct mtlk_cfg_vif *vif = wdev_to_vif(wdev);
  u32 index = vif - cfg->slaves + 1;
  int res;

  if (vif->is_master)
    return -EOPNOTSUPP;

  /* nl80211 closed the interface, which stopped its AP. Unregister the net
     device here, under the wiphy lock: the core's VAP removal below runs in
     another thread (see _mtlk_df_user_register_ndev). The core frees the net
     device once nl80211 releases the rtnl lock. */
  cfg80211_unregister_wdev(wdev);
  vif->ndev->ieee80211_ptr = NULL;
  res = mtlk_df_user_cfg_del_vap(cfg->master.df_user, index);
  if (res)
    netdev_err(cfg->master.ndev, "deleting VAP %u failed (%d)\n", index, res);
  vif->ndev = NULL;
  return res;
}

static const struct cfg80211_ops mtlk_cfg80211_ops = {
  .add_virtual_intf     = mtlk_cfg_add_virtual_intf,
  .del_virtual_intf     = mtlk_cfg_del_virtual_intf,
  .scan                 = mtlk_cfg_scan,
  .connect              = mtlk_cfg_connect,
  .disconnect           = mtlk_cfg_disconnect,
  .change_virtual_intf  = mtlk_cfg_change_virtual_intf,
  .start_ap             = mtlk_cfg_start_ap,
  .change_beacon        = mtlk_cfg_change_beacon,
  .stop_ap              = mtlk_cfg_stop_ap,
  .add_key              = mtlk_cfg_add_key,
  .del_key              = mtlk_cfg_del_key,
  .set_default_key      = mtlk_cfg_set_default_key,
  .set_default_mgmt_key = mtlk_cfg_set_default_mgmt_key,
  .del_station          = mtlk_cfg_del_station,
  .change_station       = mtlk_cfg_change_station,
  .get_station          = mtlk_cfg_get_station,
  .dump_station         = mtlk_cfg_dump_station,
  .dump_survey          = mtlk_cfg_dump_survey,
  .set_mac_acl          = mtlk_cfg_set_mac_acl,
  .set_bitrate_mask     = mtlk_cfg_set_bitrate_mask,
  .change_bss           = mtlk_cfg_change_bss,
  .set_txq_params       = mtlk_cfg_set_txq_params,
  .set_wiphy_params     = mtlk_cfg_set_wiphy_params,
  .set_tx_power         = mtlk_cfg_set_tx_power,
  .get_tx_power         = mtlk_cfg_get_tx_power,
  .get_channel          = mtlk_cfg_get_channel,
};

/********************************************************************
 * Regulatory: hand the country code to the radio library
 ********************************************************************/
static void mtlk_cfg_reg_notifier(struct wiphy *wiphy, struct regulatory_request *req)
{
  struct mtlk_cfg80211 *cfg = wiphy_to_cfg(wiphy);
  char country[3];
  u16 len = 3;
  int res;

  if (!cfg || !req || !req->alpha2[0] || req->alpha2[0] == '0')
    return; /* world/unset: keep whatever the EEPROM says */

  country[0] = req->alpha2[0];
  country[1] = req->alpha2[1];
  country[2] = '\0';
  res = mtlk_df_user_cfg_set_param(cfg->master.df_user, MIB_COUNTRY, country, &len);
  if (res)
    netdev_warn(cfg->master.ndev, "country %s not accepted by the radio library (%d)\n",
                country, res);
  else
    netdev_info(cfg->master.ndev, "country set to %s\n", country);
}

/********************************************************************
 * DFS
 ********************************************************************/
static void mtlk_cfg_dfs_handle(struct mtlk_cfg80211 *cfg, const struct mtlk_cfg_dfs_evt *e)
{
  struct wireless_dev *wdev = &cfg->master.wdev;
  struct net_device *ndev = cfg->master.ndev;
  struct cfg80211_chan_def def;
  struct ieee80211_channel *chan;
  enum nl80211_channel_type type;
  bool cac = wdev->links[0].cac_started;
  unsigned int i;

  switch (e->event) {
  case MTLK_DF_DFS_CAC_STARTED:
    netdev_info(ndev, "radar check started on channel %d\n", e->channel);
    /* With radar_test the firmware also checks channels that need no
       radar check; hostapd does not wait for those. */
    if (cfg80211_chandef_dfs_required(cfg->wiphy, &cfg->chandef, NL80211_IFTYPE_AP) <= 0)
      break;
    cfg80211_cac_event(ndev, &cfg->chandef, NL80211_RADAR_CAC_STARTED, GFP_KERNEL, 0);
    break;
  case MTLK_DF_DFS_CAC_ENDED:
    if (!cac)
      break;
    netdev_info(ndev, "radar check finished on channel %d\n", e->channel);
    cfg80211_cac_event(ndev, &cfg->chandef, NL80211_RADAR_CAC_FINISHED, GFP_KERNEL, 0);
    break;
  case MTLK_CFG_DFS_AP_STOPPED:
    if (cac)
      cfg80211_cac_event(ndev, &cfg->chandef, NL80211_RADAR_CAC_ABORTED, GFP_KERNEL, 0);
    break;
  case MTLK_DF_DFS_RADAR:
    netdev_info(ndev, "radar on channel %d\n", e->channel);
    cfg80211_radar_event(cfg->wiphy, &cfg->chandef, GFP_KERNEL);
    if (cac) {
      cfg80211_cac_event(ndev, &cfg->chandef, NL80211_RADAR_CAC_ABORTED, GFP_KERNEL, 0);
      cfg->cac_radar = true;
    }
    break;
  case MTLK_DF_DFS_CH_SWITCHED:
    chan = ieee80211_get_channel(cfg->wiphy,
                                 ieee80211_channel_to_frequency(e->channel, NL80211_BAND_5GHZ));
    if (!chan) {
      netdev_warn(ndev, "switched to unknown channel %d\n", e->channel);
      break;
    }
    if (e->sec_offset > 0)
      type = NL80211_CHAN_HT40PLUS;
    else if (e->sec_offset < 0)
      type = NL80211_CHAN_HT40MINUS;
    else
      type = cfg->chandef.width == NL80211_CHAN_WIDTH_20_NOHT ? NL80211_CHAN_NO_HT : NL80211_CHAN_HT20;
    cfg80211_chandef_create(&def, chan, type);
    netdev_info(ndev, "switched to channel %d (secondary %d)\n", e->channel, e->sec_offset);
    cfg->chandef = def;
    if (!cfg->master.ap_started)
      break;
    cfg80211_ch_switch_notify(ndev, &def, 0);
    for (i = 0; i < ARRAY_SIZE(cfg->slaves); i++)
      if (cfg->slaves[i].ndev && cfg->slaves[i].ap_started)
        cfg80211_ch_switch_notify(cfg->slaves[i].ndev, &def, 0);
    /* hostapd finishes its setup only on a radar check end. The firmware
       checks the new channel before it reports the switch as done. */
    if (cfg->cac_radar &&
        cfg80211_chandef_dfs_required(cfg->wiphy, &def, NL80211_IFTYPE_AP) > 0) {
      cfg80211_cac_event(ndev, &def, NL80211_RADAR_CAC_STARTED, GFP_KERNEL, 0);
      cfg80211_cac_event(ndev, &def, NL80211_RADAR_CAC_FINISHED, GFP_KERNEL, 0);
    }
    cfg->cac_radar = false;
    break;
  }
}

static void mtlk_cfg_dfs_work(struct work_struct *work)
{
  struct mtlk_cfg80211 *cfg = container_of(work, struct mtlk_cfg80211, dfs_work);
  struct mtlk_cfg_dfs_evt e;
  unsigned long flags;

  wiphy_lock(cfg->wiphy);
  for (;;) {
    spin_lock_irqsave(&cfg->dfs_lock, flags);
    if (!cfg->dfs_len) {
      spin_unlock_irqrestore(&cfg->dfs_lock, flags);
      break;
    }
    e = cfg->dfs_q[cfg->dfs_head];
    cfg->dfs_head = (cfg->dfs_head + 1) % ARRAY_SIZE(cfg->dfs_q);
    cfg->dfs_len--;
    spin_unlock_irqrestore(&cfg->dfs_lock, flags);
    mtlk_cfg_dfs_handle(cfg, &e);
  }
  wiphy_unlock(cfg->wiphy);
}

/********************************************************************
 * Lifecycle
 ********************************************************************/
struct mtlk_cfg80211 *
mtlk_cfg80211_create(struct _mtlk_df_user_t *df_user, struct net_device *ndev,
                     struct device *parent)
{
  struct mtlk_cfg80211 *cfg;
  struct wiphy *wiphy;
  struct ieee80211_supported_band *bands[NUM_NL80211_BANDS] = { NULL };
  int i;

  cfg = kzalloc(sizeof(*cfg), GFP_KERNEL);
  if (!cfg)
    return NULL;

  wiphy = wiphy_new(&mtlk_cfg80211_ops, sizeof(struct mtlk_cfg80211_wiphy_priv));
  if (!wiphy) {
    kfree(cfg);
    return NULL;
  }
  ((struct mtlk_cfg80211_wiphy_priv *)wiphy_priv(wiphy))->cfg = cfg;

  if (!mtlk_cfg80211_make_bands(df_user, ndev, bands)) {
    wiphy_free(wiphy);
    kfree(cfg);
    return NULL;
  }

  cfg->wiphy   = wiphy;
  spin_lock_init(&cfg->scan_lock);
  INIT_WORK(&cfg->scan_work, mtlk_cfg_scan_work);
  spin_lock_init(&cfg->dfs_lock);
  INIT_WORK(&cfg->dfs_work, mtlk_cfg_dfs_work);

  if (parent)
    set_wiphy_dev(wiphy, parent);

  wiphy->interface_modes = BIT(NL80211_IFTYPE_AP);
  /* Every network shares the radio's channel and beacon interval */
  cfg->max_vaps = min_t(u32, mtlk_df_user_cfg_max_vaps(df_user), MTLK_MAX_VAPS);
  cfg->iface_limit.max   = cfg->max_vaps;
  cfg->iface_limit.types = BIT(NL80211_IFTYPE_AP);
  cfg->iface_comb.limits                 = &cfg->iface_limit;
  cfg->iface_comb.n_limits               = 1;
  cfg->iface_comb.max_interfaces         = cfg->max_vaps;
  cfg->iface_comb.num_different_channels = 1;
  cfg->iface_comb.beacon_int_infra_match = true;
  wiphy->iface_combinations   = &cfg->iface_comb;
  wiphy->n_iface_combinations = 1;
  wiphy->max_acl_mac_addrs = MAX_ADDRESSES_IN_ACL;
  for (i = 0; i < NUM_NL80211_BANDS; i++)
    wiphy->bands[i] = bands[i];
  wiphy->cipher_suites   = mtlk_cipher_suites;
  wiphy->n_cipher_suites = ARRAY_SIZE(mtlk_cipher_suites);
  /* nl80211 reports a station's signal only for CFG80211_SIGNAL_TYPE_MBM. */
  wiphy->signal_type     = CFG80211_SIGNAL_TYPE_MBM;
  wiphy->flags          |= WIPHY_FLAG_HAVE_AP_SME;
  /* The driver disconnects inactive stations itself (stadb.c), so hostapd
     passes ap_max_inactivity in start_ap and does not poll stations. */
  wiphy->features       |= NL80211_FEATURE_INACTIVITY_TIMER;
#if MTLK_CFG80211_VERSION >= KERNEL_VERSION(6, 18, 0)
  wiphy->bss_param_support = WIPHY_BSS_PARAM_AP_ISOLATE;
#endif
  /* The core always scans for every SSID; one SSID lets nl80211 accept the
     wildcard SSID that `iw scan` sends. */
  wiphy->max_scan_ssids  = 1;
  wiphy->reg_notifier    = mtlk_cfg_reg_notifier;
  /* The firmware runs the radar check and the driver picks the channel
     after radar (mtlk_dfs.c); the driver reports both to cfg80211. */
  wiphy_ext_feature_set(wiphy, NL80211_EXT_FEATURE_DFS_OFFLOAD);

  mtlk_cfg_vif_init(cfg, &cfg->master, ndev, df_user);
  if (parent)
    SET_NETDEV_DEV(ndev, parent);

  return cfg;
}

/* The card's EEPROM holds a placeholder address, the same on every card.
   On a known board the radio gets the board's own address: the board's base
   address from flash plus this radio's number, like the addresses that
   OpenWrt gives the board's other parts. */
struct mtlk_board_addr {
  const char *compatible;
  const char *mtd;   /* flash partition with the base address */
  loff_t      offset;
  long        add;
};

static const struct mtlk_board_addr mtlk_board_addrs[] = {
  /* eth0 = base, DSL +1, ath9k +2 (OpenWrt: vr9_tplink_tdw89x0.dtsi,
     vr9_tplink_tdw8980.dts) */
  { "tplink,tdw8980", "boardconfig", 0xf100, 3 },
  /* eth0 = base, DSL +1, MediaTek 5 GHz +2 (OpenWrt: vr9_tplink_vr200.dtsi) */
  { "tplink,vr200", "romfile", 0xf100, 3 },
  { "tplink,vr200v", "romfile", 0xf100, 3 },
};

static bool mtlk_cfg_board_addr(u8 *addr)
{
  const struct mtlk_board_addr *b;
  struct mtd_info *mtd;
  size_t len = 0;
  int res;

  for (b = mtlk_board_addrs; b < mtlk_board_addrs + ARRAY_SIZE(mtlk_board_addrs); b++) {
    if (!of_machine_is_compatible(b->compatible))
      continue;
    mtd = get_mtd_device_nm(b->mtd);
    if (IS_ERR(mtd))
      return false;
    res = mtd_read(mtd, b->offset, ETH_ALEN, &len, addr);
    put_mtd_device(mtd);
    if (res || len != ETH_ALEN || !is_valid_ether_addr(addr))
      return false;
    eth_addr_add(addr, b->add);
    return true;
  }
  return false;
}

int mtlk_cfg80211_register(struct mtlk_cfg80211 *cfg)
{
  int res;

  /* Only the radio gets the board address. The interface keeps the EEPROM
     address: OpenWrt counts an address that an interface already has as
     taken, and would give the first network the next one. */
  if (mtlk_cfg_board_addr(cfg->wiphy->perm_addr))
    netdev_info(cfg->master.ndev, "radio address %pM\n", cfg->wiphy->perm_addr);
  else if (is_valid_ether_addr(cfg->master.ndev->dev_addr))
    memcpy(cfg->wiphy->perm_addr, cfg->master.ndev->dev_addr, ETH_ALEN);
  memcpy(cfg->load_addr, cfg->master.ndev->dev_addr, ETH_ALEN);

  res = wiphy_register(cfg->wiphy);
  if (res) {
    netdev_err(cfg->master.ndev, "wiphy_register failed (%d)\n", res);
    return res;
  }
  cfg->registered = true;
  return 0;
}

void mtlk_cfg80211_unregister(struct mtlk_cfg80211 *cfg)
{
  if (cfg && cfg->registered) {
    wiphy_unregister(cfg->wiphy);
    cfg->registered = false;
  }
}

void mtlk_cfg80211_destroy(struct mtlk_cfg80211 *cfg)
{
  struct ieee80211_supported_band *bands[NUM_NL80211_BANDS];

  if (!cfg)
    return;
  cancel_work_sync(&cfg->scan_work);
  cancel_work_sync(&cfg->dfs_work);
  mtlk_cfg80211_unregister(cfg);
  memcpy(bands, cfg->wiphy->bands, sizeof(bands));
  if (cfg->master.ndev->ieee80211_ptr == &cfg->master.wdev)
    cfg->master.ndev->ieee80211_ptr = NULL;
  wiphy_free(cfg->wiphy);
  mtlk_cfg80211_free_bands(bands);
  kfree(cfg);
}

bool mtlk_cfg80211_ap_started(struct net_device *dev)
{
  return dev->ieee80211_ptr && ndev_to_vif(dev)->ap_started;
}

void mtlk_cfg80211_ndev_stopped(struct net_device *dev)
{
  if (dev->ieee80211_ptr)
    ndev_to_vif(dev)->ap_started = false;
}

/* OpenWrt counts the address of every existing interface as taken when it
   picks a network's address (macaddr_init in /usr/share/hostap/common.uc).
   The main interface stays after wifi down, so it gets its address from
   load back; otherwise the next start would pick the next address. */
void mtlk_cfg80211_ndev_closed(struct net_device *dev)
{
  struct mtlk_cfg_vif *vif = ndev_to_vif(dev);
  int res;

  if (!vif->is_master || ether_addr_equal(dev->dev_addr, vif->cfg->load_addr))
    return;
  res = mtlk_df_user_cfg_restore_mac(dev, vif->cfg->load_addr);
  if (res)
    netdev_warn(dev, "cannot restore address %pM (%d)\n", vif->cfg->load_addr, res);
}

void mtlk_cfg80211_abort_scan(struct mtlk_cfg80211 *cfg)
{
  struct cfg80211_scan_info info = { .aborted = true };
  struct cfg80211_scan_request *req;

  if (!cfg)
    return;
  req = mtlk_cfg_take_scan_req(cfg);
  if (req)
    cfg80211_scan_done(req, &info);
}

/********************************************************************
 * Events from the core
 ********************************************************************/
void mtlk_cfg80211_sta_connected(struct net_device *dev, const u8 *mac,
                                 const u8 *ies, size_t ies_len)
{
  struct station_info *sinfo;

  if (!dev->ieee80211_ptr)
    return;
  sinfo = kzalloc(sizeof(*sinfo), GFP_ATOMIC);
  if (!sinfo)
    return;
  sinfo->generation = ++ndev_to_vif(dev)->sta_generation;
  if (ies && ies_len) {
    sinfo->assoc_req_ies     = ies;
    sinfo->assoc_req_ies_len = ies_len;
  }
  cfg80211_new_sta(dev, mac, sinfo, GFP_ATOMIC);
  kfree(sinfo);
}

void mtlk_cfg80211_sta_disconnected(struct net_device *dev, const u8 *mac)
{
  if (dev->ieee80211_ptr)
    cfg80211_del_sta(dev, mac, GFP_ATOMIC);
}

void mtlk_cfg80211_scan_complete(struct mtlk_cfg80211 *cfg)
{
  if (cfg)
    schedule_work(&cfg->scan_work);
}

void mtlk_cfg80211_dfs_event(struct mtlk_cfg80211 *cfg, int event, u16 channel, s8 sec_offset)
{
  unsigned long flags;
  struct mtlk_cfg_dfs_evt *e;

  if (!cfg)
    return;
  spin_lock_irqsave(&cfg->dfs_lock, flags);
  if (event == MTLK_DF_DFS_CAC_STARTED)
    cfg->cac_reported = true;
  if (cfg->dfs_len == ARRAY_SIZE(cfg->dfs_q)) {
    spin_unlock_irqrestore(&cfg->dfs_lock, flags);
    netdev_warn(cfg->master.ndev, "DFS event %d lost, queue full\n", event);
    return;
  }
  e = &cfg->dfs_q[(cfg->dfs_head + cfg->dfs_len) % ARRAY_SIZE(cfg->dfs_q)];
  e->event = event;
  e->channel = channel;
  e->sec_offset = sec_offset;
  cfg->dfs_len++;
  spin_unlock_irqrestore(&cfg->dfs_lock, flags);
  schedule_work(&cfg->dfs_work);
}

void mtlk_cfg80211_mic_failure(struct net_device *dev, const u8 *mac, bool group)
{
  if (dev->ieee80211_ptr)
    cfg80211_michael_mic_failure(dev, mac,
                                 group ? NL80211_KEYTYPE_GROUP : NL80211_KEYTYPE_PAIRWISE,
                                 -1, NULL, GFP_ATOMIC);
}
