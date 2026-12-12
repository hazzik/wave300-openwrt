/*
   Services of mtlk_df_user.c for the cfg80211 control layer
   (mtlk_cfg80211.c). mtlk_df_user.c includes this file, so the functions can
   use its static functions and types, such as struct _mtlk_df_user_t.
 */

/********************************************************************
 * Services for the cfg80211 control layer (mtlk_cfg80211.c)
 ********************************************************************/
int mtlk_df_user_cfg_to_errno(int mtlk_res)
{
  return _mtlk_df_mtlk_to_linux_error_code(mtlk_res);
}

int mtlk_df_user_cfg_set_param(mtlk_df_user_t *df_user, u32 id, void *data, u16 *len)
{
  int res = _mtlk_df_ui_execute_cfg_handler(_mtlk_df_ui_cfg_setters_tbl,
                                            df_user, id, data, len);
  return _mtlk_df_mtlk_to_linux_error_code(res);
}

int mtlk_df_user_cfg_set_int(mtlk_df_user_t *df_user, u32 id, u32 val)
{
  return mtlk_df_user_cfg_set_param(df_user, id, &val, NULL);
}

int mtlk_df_user_cfg_set_net_mode(mtlk_df_user_t *df_user, bool is_2ghz, bool ht)
{
  u32 mode;

  if (is_2ghz)
    mode = ht ? NETWORK_MODE_11BGN : NETWORK_MODE_11BG;
  else
    mode = ht ? NETWORK_MODE_11AN : NETWORK_MODE_11A;
  return mtlk_df_user_cfg_set_int(df_user, PRM_ID_NETWORK_MODE, mode);
}

bool mtlk_df_user_cfg_band_supported(mtlk_df_user_t *df_user, bool is_2ghz)
{
  mtlk_core_t *core = mtlk_vap_get_core(mtlk_df_get_vap_handle(df_user->df));

  return mtlk_eeprom_is_band_supported(mtlk_core_get_eeprom(core),
                                       is_2ghz ? MTLK_HW_BAND_2_4_GHZ : MTLK_HW_BAND_5_2_GHZ) == MTLK_ERR_OK;
}

u32 mtlk_df_user_cfg_max_vaps(mtlk_df_user_t *master)
{
  return mtlk_vap_manager_get_max_vaps_count(mtlk_df_get_vap_manager(master->df));
}

struct net_device *mtlk_df_user_cfg_add_vap(mtlk_df_user_t *master, u32 index)
{
  mtlk_vap_handle_t vap;
  int res;

  /* PRM_ID_VAP_ADD counts the slaves from 0 */
  res = mtlk_df_user_cfg_set_int(master, PRM_ID_VAP_ADD, index - 1);
  if (res)
    return ERR_PTR(res);
  if (mtlk_vap_manager_get_vap_handle(mtlk_df_get_vap_manager(master->df), index, &vap) != MTLK_ERR_OK)
    return ERR_PTR(-ENODEV);
  return mtlk_df_get_user(mtlk_vap_get_df(vap))->dev;
}

int mtlk_df_user_cfg_del_vap(mtlk_df_user_t *master, u32 index)
{
  return mtlk_df_user_cfg_set_int(master, PRM_ID_VAP_DEL, index - 1);
}

bool mtlk_df_user_cfg_vap_exists(mtlk_df_user_t *master, u32 index)
{
  mtlk_vap_handle_t vap;

  return mtlk_vap_manager_get_vap_handle(mtlk_df_get_vap_manager(master->df), index, &vap) == MTLK_ERR_OK;
}

/* Sends the RSN or WPA element that the firmware puts in its beacons and
   probe responses; len 0 turns security off. */
int mtlk_df_user_cfg_set_sec_ie(mtlk_df_user_t *df_user, const u8 *ie, size_t len)
{
  mtlk_core_ui_genie_cfg_t genie_cfg;
  mtlk_clpb_t *clpb = NULL;
  int res;

  if (len > sizeof(UMI_RSN_IE))
    return -EINVAL;

  memset(&genie_cfg, 0, sizeof(genie_cfg));
  if (len) {
    MTLK_CFG_SET_ITEM_BY_FUNC_VOID(&genie_cfg, rsnie, memcpy, (&genie_cfg.rsnie, ie, len));
    MTLK_CFG_SET_ITEM(&genie_cfg, rsn_enabled, 1);
  } else {
    MTLK_CFG_SET_ITEM(&genie_cfg, rsn_enabled, 0);
    MTLK_CFG_SET_ITEM(&genie_cfg, rsnie_reset, 1);
    MTLK_CFG_SET_ITEM(&genie_cfg, gen_ie_set, 1);
    MTLK_CFG_SET_ITEM(&genie_cfg, gen_ie_type, 0);
    MTLK_CFG_SET_ITEM(&genie_cfg, gen_ie_len, 0);
    MTLK_CFG_SET_ITEM_BY_FUNC_VOID(&genie_cfg, gen_ie, memset, (genie_cfg.gen_ie, 0, 0));
  }

  res = _mtlk_df_user_invoke_core(df_user->df, MTLK_CORE_REQ_SET_GENIE_CFG,
                                  &clpb, (char*)&genie_cfg, sizeof(genie_cfg));
  res = _mtlk_df_user_process_core_retval_void(res, clpb, MTLK_CORE_REQ_SET_GENIE_CFG, TRUE);
  return _mtlk_df_mtlk_to_linux_error_code(res);
}

/* Disconnects the station mac, or every station when mac is broadcast */
int mtlk_df_user_cfg_disconnect_sta(mtlk_df_user_t *df_user, const u8 *mac, u16 reason)
{
  mtlk_core_ui_mlme_cfg_t mlme_cfg;
  mtlk_clpb_t *clpb = NULL;
  bool all = mtlk_osal_eth_is_broadcast(mac);
  uint32 req = all ? MTLK_CORE_REQ_AP_DISCONNECT_ALL : MTLK_CORE_REQ_AP_DISCONNECT_STA;
  int res;

  if (!netif_running(df_user->dev))
    return all ? 0 : -ENETDOWN;
  if (!all && !mtlk_osal_is_valid_ether_addr(mac))
    return -EINVAL;

  memset(&mlme_cfg, 0, sizeof(mlme_cfg));
  memcpy(mlme_cfg.sta_addr.au8Addr, mac, ETH_ALEN);
  mlme_cfg.reason_code = reason;
  res = _mtlk_df_user_invoke_core(df_user->df, req, &clpb, (char*)&mlme_cfg, sizeof(mlme_cfg));
  res = _mtlk_df_user_process_core_retval_void(res, clpb, req, TRUE);
  return _mtlk_df_mtlk_to_linux_error_code(res);
}

/* Installs a key. alg is an IW_ENCODE_ALG_* value, which the core uses as
   its key type; key_idx counts from 0. A group key carries the broadcast
   address. rx_seq is NULL or 6 bytes. */
int mtlk_df_user_cfg_set_key(mtlk_df_user_t *df_user, u16 alg, u8 key_idx, const u8 *addr,
                             const u8 *key, u8 key_len, const u8 *rx_seq)
{
  mtlk_core_ui_encext_cfg_t encext_cfg;
  mtlk_clpb_t *clpb = NULL;
  int res;

  if (alg == IW_ENCODE_ALG_AES_CMAC) {
    /* IGTK: key index 4 or 5 (UMI_RSN_IGTK_GN/GM_KEY_INDEX - 1) */
    if ((key_idx != UMI_RSN_IGTK_GN_KEY_INDEX - 1 && key_idx != UMI_RSN_IGTK_GM_KEY_INDEX - 1) ||
        key_len != UMI_RSN_TK1_LEN)
      return -EINVAL;
  } else if (key_idx >= MIB_WEP_N_DEFAULT_KEYS || key_len > UMI_RSN_TK1_LEN + UMI_RSN_TK2_LEN)
    return -EINVAL;
  if (alg == IW_ENCODE_ALG_WEP &&
      ((key_len != MIB_WEP_KEY_WEP1_LENGTH && key_len != MIB_WEP_KEY_WEP2_LENGTH) ||
       mtlk_df_ui_validate_wep_key((u8 *)key, key_len) != MTLK_ERR_OK))
    return -EINVAL;

  memset(&encext_cfg, 0, sizeof(encext_cfg));
  if (alg == IW_ENCODE_ALG_WEP)
    MTLK_CFG_SET_ITEM(&encext_cfg, wep_enabled, 1);
  MTLK_CFG_SET_ITEM(&encext_cfg, alg_type, alg);
  MTLK_CFG_SET_ITEM(&encext_cfg, key_idx, key_idx);
  /* The vendor's hostapd marked every key except the IGTK as the transmit key */
  if (alg != IW_ENCODE_ALG_AES_CMAC)
    MTLK_CFG_SET_ITEM(&encext_cfg, default_key_idx, key_idx);
  MTLK_CFG_SET_ITEM_BY_FUNC_VOID(&encext_cfg, sta_addr, memcpy,
                                 (encext_cfg.sta_addr.au8Addr, addr, ETH_ALEN));
  MTLK_CFG_SET_ITEM(&encext_cfg, key_len, key_len);
  if (key_len)
    MTLK_CFG_SET_ITEM_BY_FUNC_VOID(&encext_cfg, key, memcpy, (encext_cfg.key, key, key_len));
  if (rx_seq)
    MTLK_CFG_SET_ITEM_BY_FUNC_VOID(&encext_cfg, rx_seq, memcpy, (encext_cfg.rx_seq, rx_seq, 6));

  res = _mtlk_df_user_invoke_core(df_user->df, MTLK_CORE_REQ_SET_ENCEXT_CFG,
                                  &clpb, (char*)&encext_cfg, sizeof(encext_cfg));
  res = _mtlk_df_user_process_core_retval_void(res, clpb, MTLK_CORE_REQ_SET_ENCEXT_CFG, TRUE);
  memzero_explicit(&encext_cfg, sizeof(encext_cfg));
  return _mtlk_df_mtlk_to_linux_error_code(res);
}

int mtlk_df_user_cfg_set_mac(struct net_device *dev, const u8 *mac)
{
  struct sockaddr addr = { .sa_family = ARPHRD_ETHER };

  memcpy(addr.sa_data, mac, ETH_ALEN);
  return _mtlk_df_user_set_mac_addr_internal(dev, &addr);
}

/* Like mtlk_df_user_cfg_set_mac, for ndo_stop, where IFF_UP is still set:
   the network is already stopped there. */
int mtlk_df_user_cfg_restore_mac(struct net_device *dev, const u8 *mac)
{
  mtlk_df_user_t *df_user = netdev_priv(dev);
  mtlk_clpb_t *clpb = NULL;
  u8 sa_data[14] = { 0 }; /* classic sizeof(sa_data), as the core expects */
  int res;

  memcpy(sa_data, mac, ETH_ALEN);
  res = _mtlk_df_user_invoke_core(df_user->df, MTLK_CORE_REQ_SET_MAC_ADDR,
                                  &clpb, sa_data, sizeof(sa_data));
  res = _mtlk_df_user_process_core_retval_void(res, clpb, MTLK_CORE_REQ_SET_MAC_ADDR, TRUE);
  if (res == MTLK_ERR_OK)
    eth_hw_addr_set(dev, mac);
  return _mtlk_df_mtlk_to_linux_error_code(res);
}

int mtlk_df_user_cfg_get_int(mtlk_df_user_t *df_user, u32 id, s32 *val)
{
  int res = _mtlk_df_user_iwpriv_get_core_param(df_user, id, (char *)val, NULL);
  return _mtlk_df_mtlk_to_linux_error_code(res);
}

int mtlk_df_user_cfg_activate(mtlk_df_user_t *df_user)
{
  mtlk_clpb_t *clpb = NULL;
  int res;

  res = _mtlk_df_user_invoke_core(df_user->df, MTLK_CORE_REQ_ACTIVATE_OPEN, &clpb, NULL, 0);
  res = _mtlk_df_user_process_core_retval(res, clpb, MTLK_CORE_REQ_ACTIVATE_OPEN, TRUE);
  return (MTLK_ERR_OK == res) ? 0 : -EAGAIN;
}

int mtlk_df_user_cfg_deactivate(mtlk_df_user_t *df_user)
{
  mtlk_clpb_t *clpb = NULL;
  int res, tries = 50;

  do {
    res = _mtlk_df_user_invoke_core(df_user->df, MTLK_CORE_REQ_DEACTIVATE, &clpb, NULL, 0);
    res = _mtlk_df_user_process_core_retval(res, clpb, MTLK_CORE_REQ_DEACTIVATE, TRUE);
    if ((MTLK_ERR_OK == res) || (MTLK_ERR_FW == res))
      break;
    mtlk_osal_msleep(100);
  } while (--tries);

  return (MTLK_ERR_OK == res) ? 0 : -EIO;
}

int mtlk_df_user_cfg_start_scan(mtlk_df_user_t *df_user)
{
  mtlk_clpb_t *clpb = NULL;
  int res;

  res = _mtlk_df_user_invoke_core(df_user->df, MTLK_CORE_REQ_START_SCANNING, &clpb, NULL, 0);
  res = _mtlk_df_user_process_core_retval_void(res, clpb, MTLK_CORE_REQ_START_SCANNING, TRUE);
  return _mtlk_df_mtlk_to_linux_error_code(res);
}

int mtlk_df_user_cfg_get_scan_results(mtlk_df_user_t *df_user,
                                      void (*report)(void *ctx, const struct mtlk_cfg_bss *bss),
                                      void *ctx)
{
  mtlk_clpb_t *clpb = NULL;
  bss_data_t *found;
  struct mtlk_cfg_bss bss;
  int res;

  res = _mtlk_df_user_invoke_core(df_user->df, MTLK_CORE_REQ_GET_SCANNING_RES, &clpb, NULL, 0);
  res = _mtlk_df_user_process_core_retval_void(res, clpb, MTLK_CORE_REQ_GET_SCANNING_RES, FALSE);
  if (MTLK_ERR_OK != res)
    return _mtlk_df_mtlk_to_linux_error_code(res);

  while (NULL != (found = mtlk_clpb_enum_get_next(clpb, NULL))) {
    memset(&bss, 0, sizeof(bss));
    memcpy(bss.bssid, found->bssid, ETH_ALEN);
    bss.channel         = found->channel;
    bss.is_2ghz         = found->is_2_4;
    bss.capability      = found->capability;
    bss.beacon_interval = found->beacon_interval;
    bss.tsf             = found->beacon_timestamp;
    bss.signal          = MTLK_NORMALIZED_RSSI(found->max_rssi);
    bss.ies             = found->info_elements;
    bss.ies_len         = found->ie_used_length;
    report(ctx, &bss);
  }
  mtlk_clpb_delete(clpb);
  return 0;
}

static void _mtlk_df_user_fill_sta_info(const sta_entry *sta,
                                        struct mtlk_cfg_sta_info *info)
{
  mtlk_osal_timestamp_diff_t idle;
  uint8 rssi;
  uint16 rate;
  int i;

  memset(info, 0, sizeof(*info));
  memcpy(info->addr, mtlk_sta_get_addr(sta)->au8Addr, ETH_ALEN);

  idle = mtlk_osal_timestamp_diff(mtlk_osal_timestamp(), sta->timestamp);
  info->inactive_ms = mtlk_osal_timestamp_to_ms(idle);
  info->connected_s = mtlk_sta_get_age(sta);
  info->rx_bytes    = mtlk_sta_get_cnt(sta, MTLK_STAI_CNT_BYTES_RECEIVED);
  info->tx_bytes    = mtlk_sta_get_cnt(sta, MTLK_STAI_CNT_BYTES_SENT);
  info->rx_packets  = mtlk_sta_get_cnt(sta, MTLK_STAI_CNT_PACKETS_RECEIVED);
  info->tx_packets  = mtlk_sta_get_cnt(sta, MTLK_STAI_CNT_PACKETS_SENT);

  /* Average RSSI of the frames received from the station (strongest
     antenna); the firmware's peer status is the fallback. */
  rssi = 0;
  for (i = 0; i < NUMBER_OF_RX_ANTENNAS; i++)
    rssi = MAX(rssi, (uint8)mtlk_sta_get_short_term_rssi(sta, i));
  if (!rssi)
    rssi = mtlk_sta_get_max_rssi(sta);
  if (rssi) {
    info->has_signal = true;
    info->signal = MTLK_NORMALIZED_RSSI(rssi);
  }

  info->tx_rate = mtlk_sta_get_tx_rate(sta);
  /* mtlk_sta_get_rx_rate() asserts (BUG()) on an unknown rate code. */
  rate = mtlk_hw_rate_params_to_rate(sta->info.rx_rate, sta->info.scp);
  if (rate != MTLK_HW_RATE_INVALID)
    info->rx_rate = rate;
}

int mtlk_df_user_cfg_get_sta(mtlk_df_user_t *df_user, int idx, const u8 *mac,
                             struct mtlk_cfg_sta_info *info)
{
  mtlk_core_t *core = mtlk_vap_get_core(mtlk_df_get_vap_handle(df_user->df));
  sta_db *stadb = &core->slow_ctx->stadb;
  mtlk_stadb_iterator_t iter;
  const sta_entry *csta;
  int res = -ENOENT;

  if (mac) {
    sta_entry *sta = mtlk_stadb_find_sta(stadb, mac);

    if (!sta)
      return -ENOENT;
    _mtlk_df_user_fill_sta_info(sta, info);
    mtlk_sta_decref(sta);
    return 0;
  }

  csta = mtlk_stadb_iterate_first(stadb, &iter);
  if (!csta)
    return -ENOENT;
  do {
    if (idx-- == 0) {
      _mtlk_df_user_fill_sta_info(csta, info);
      res = 0;
      break;
    }
    csta = mtlk_stadb_iterate_next(&iter);
  } while (csta);
  mtlk_stadb_iterate_done(&iter);

  return res;
}
