/*
   cfg80211 (nl80211) control interface for the WAVE300 driver.

   Adds control paths for the standard OpenWrt Wi-Fi stack (netifd +
   hostapd/wpad over nl80211) to set up the card and start the AP.
   Only AP mode is supported.

   SPDX-License-Identifier: GPL-2.0 OR MIT
 */
#ifndef __MTLK_CFG80211_H__
#define __MTLK_CFG80211_H__

#include <linux/netdevice.h>

/* The smallest RTS threshold the vendor driver allowed */
#define MTLK_RTS_THRESHOLD_MIN 100

struct mtlk_cfg80211;
struct _mtlk_df_user_t;

/* Lifecycle, called from the DF user layer around register_netdev() */
struct mtlk_cfg80211 *mtlk_cfg80211_create(struct _mtlk_df_user_t *df_user,
                                           struct net_device *ndev,
                                           struct device *parent);
int  mtlk_cfg80211_register(struct mtlk_cfg80211 *cfg);
void mtlk_cfg80211_unregister(struct mtlk_cfg80211 *cfg);
void mtlk_cfg80211_destroy(struct mtlk_cfg80211 *cfg);

/* State of the AP network on dev; dev may be the master or an extra network */
bool mtlk_cfg80211_ap_started(struct net_device *dev);
void mtlk_cfg80211_ndev_stopped(struct net_device *dev);
void mtlk_cfg80211_ndev_closed(struct net_device *dev);
/* Reports a pending scan as aborted; called when the interface goes down */
void mtlk_cfg80211_abort_scan(struct mtlk_cfg80211 *cfg);

/* Events from the core for the network on dev */
void mtlk_cfg80211_sta_connected(struct net_device *dev, const u8 *mac,
                                 const u8 *ies, size_t ies_len);
void mtlk_cfg80211_sta_disconnected(struct net_device *dev, const u8 *mac);
void mtlk_cfg80211_mic_failure(struct net_device *dev, const u8 *mac,
                               bool group);
/* Called from the core's serialized context: must not wait for the core */
void mtlk_cfg80211_scan_complete(struct mtlk_cfg80211 *cfg);
/* event: mtlk_df_dfs_event_e */
void mtlk_cfg80211_dfs_event(struct mtlk_cfg80211 *cfg, int event,
                             u16 channel, s8 sec_offset);

/* Services the DF user layer provides to the cfg80211 layer
   (implemented in mtlk_df_user.c) */
int mtlk_df_user_cfg_set_param(struct _mtlk_df_user_t *df_user, u32 id,
                               void *data, u16 *len);
int mtlk_df_user_cfg_set_int(struct _mtlk_df_user_t *df_user, u32 id, u32 val);
/* 802.11b/g/n or 802.11b/g on 2.4 GHz, 802.11a/n or 802.11a on 5 GHz */
int mtlk_df_user_cfg_set_net_mode(struct _mtlk_df_user_t *df_user, bool is_2ghz, bool ht);
/* True when the card's EEPROM has the calibration for the band */
bool mtlk_df_user_cfg_band_supported(struct _mtlk_df_user_t *df_user, bool is_2ghz);
int mtlk_df_user_cfg_get_int(struct _mtlk_df_user_t *df_user, u32 id, s32 *val);
int mtlk_df_user_cfg_activate(struct _mtlk_df_user_t *df_user);
int mtlk_df_user_cfg_deactivate(struct _mtlk_df_user_t *df_user);
int mtlk_df_user_cfg_to_errno(int mtlk_res);
/* The number of VAPs the firmware supports, the master included */
u32 mtlk_df_user_cfg_max_vaps(struct _mtlk_df_user_t *master);
/* Creates and starts slave VAP index (1 = the first slave) and returns its
   net device, which the caller registers with cfg80211. */
struct net_device *mtlk_df_user_cfg_add_vap(struct _mtlk_df_user_t *master, u32 index);
/* The caller has unregistered the slave's net device */
int mtlk_df_user_cfg_del_vap(struct _mtlk_df_user_t *master, u32 index);
bool mtlk_df_user_cfg_vap_exists(struct _mtlk_df_user_t *master, u32 index);
/* Helpers to send core requests directly, without the parameter table */
int mtlk_df_user_cfg_set_sec_ie(struct _mtlk_df_user_t *df_user, const u8 *ie, size_t len);
int mtlk_df_user_cfg_disconnect_sta(struct _mtlk_df_user_t *df_user, const u8 *mac, u16 reason);
int mtlk_df_user_cfg_set_key(struct _mtlk_df_user_t *df_user, u16 alg, u8 key_idx, const u8 *addr,
                             const u8 *key, u8 key_len, const u8 *rx_seq);
/* Sets the address of a net device that is down */
int mtlk_df_user_cfg_set_mac(struct net_device *dev, const u8 *mac);
int mtlk_df_user_cfg_restore_mac(struct net_device *dev, const u8 *mac);

struct mtlk_cfg_sta_info {
  u8   addr[ETH_ALEN];
  u32  inactive_ms;
  u32  connected_s;
  u64  rx_bytes;
  u64  tx_bytes;
  u32  rx_packets;
  u32  tx_packets;
  bool has_signal;
  s8   signal;          /* dBm */
  u16  tx_rate;         /* 100 kbit/s, 0 = unknown */
  u16  rx_rate;         /* 100 kbit/s, 0 = unknown */
};

/* Fills info for the station with address mac, or, when mac is NULL, for
   the idx-th station. Returns -ENOENT when there is no such station. */
int mtlk_df_user_cfg_get_sta(struct _mtlk_df_user_t *df_user, int idx,
                             const u8 *mac, struct mtlk_cfg_sta_info *info);

struct mtlk_cfg_bss {
  u8          bssid[ETH_ALEN];
  u16         channel;
  bool        is_2ghz;
  u16         capability;
  u16         beacon_interval;
  u64         tsf;
  s8          signal;   /* dBm */
  const u8   *ies;
  size_t      ies_len;
};

int mtlk_df_user_cfg_start_scan(struct _mtlk_df_user_t *df_user);
/* Calls report() for each network in the scan cache */
int mtlk_df_user_cfg_get_scan_results(struct _mtlk_df_user_t *df_user,
                                      void (*report)(void *ctx, const struct mtlk_cfg_bss *bss),
                                      void *ctx);

#endif /* __MTLK_CFG80211_H__ */
