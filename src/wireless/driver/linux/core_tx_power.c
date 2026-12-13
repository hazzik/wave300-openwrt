/*
   The transmit power limit from cfg80211 (set_tx_power), turned into the
   firmware's power offset. core.c includes this file, so the functions can
   use its static functions and types.
 */

#define LOG_LOCAL_GID   GID_CORE

#undef  LOG_LOCAL_FID
#define LOG_LOCAL_FID   6

/* With TPC on, the firmware takes the power from the regulatory limit of
   the channel and adds MIB_USER_POWER_SELECTION (dB). Turn the user's
   limit into that offset once the channel and bonding are chosen. */

/* The power range of the calibration curve of the channel closest to
   channel, in 1/8 dB: the largest gap between an antenna's top and lowest
   point. 0 when the EEPROM has no calibration for the channel's band. */
static uint16
_mtlk_core_tx_power_range (mtlk_eeprom_data_t *eeprom, uint8 channel)
{
  mtlk_eeprom_tpc_data_t *tpc = mtlk_find_closest_freq(channel, eeprom);
  uint16 range = 0;
  int ant, i;

  if (NULL == tpc)
    return 0;
  for (ant = 0; ant < mtlk_eeprom_get_num_antennas(eeprom); ant++) {
    const mtlk_eeprom_tpc_point_t *point = tpc->antenna[ant].point;
    uint8 low = point[0].y;

    /* The curve runs down from point 0; (0, 0) marks an unused point */
    for (i = 1; i < tpc->num_points; i++)
      if ((point[i].x || point[i].y) && point[i].y < low)
        low = point[i].y;
    if (point[0].y - low > range)
      range = point[0].y - low;
  }
  return range;
}

/* Offsets larger than the range of the channel's calibration curve in the
   EEPROM lowered the signal no further, so the driver does not report them.
   The range is in 1/8 dB; the offset is in whole dB. */
static int32
_mtlk_core_tx_power_min_offset (mtlk_core_t *core)
{
  uint16 range = _mtlk_core_tx_power_range(mtlk_core_get_eeprom(core),
                                          MTLK_CORE_PDB_GET_INT(core, PARAM_DB_CORE_CHANNEL_CUR));

  return -(int32)((range + 7) >> 3);
}

static void
_mtlk_core_apply_tx_power_user_limit (mtlk_core_t *core)
{
  int32 limit = MTLK_CORE_PDB_GET_INT(core, PARAM_DB_CORE_TX_POWER_USER_LIMIT);
  int32 offset = MTLK_CORE_PDB_GET_INT(core, PARAM_DB_CORE_POWER_SELECTION);
  int32 base;

  if (!limit ||
      !MTLK_BFIELD_GET(MTLK_CORE_PDB_GET_INT(core, PARAM_DB_CORE_CALIBRATION_ALGO_MASK), TPC_BIT_VAL)) {
    return;
  }
  base = (int32)mtlk_get_total_tx_power_dBm(core) - offset;
  offset = clamp(limit - base, _mtlk_core_tx_power_min_offset(core), 0);
  ILOG0_DDD("CID-%04x: TX power limit %d dBm, offset %d dB",
            mtlk_vap_get_oid(core->vap_handle), limit, offset);
  MTLK_CORE_PDB_SET_INT(core, PARAM_DB_CORE_POWER_SELECTION, offset);
}
