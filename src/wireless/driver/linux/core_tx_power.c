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

/* Measured with firmware 3.4.2.40.05: offsets below -9 dB lower the
   signal no further, so the driver does not report them. */
#define MTLK_TX_POWER_MIN_OFFSET_DB (-9)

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
  offset = (limit < base) ? limit - base : 0;
  if (offset < MTLK_TX_POWER_MIN_OFFSET_DB)
    offset = MTLK_TX_POWER_MIN_OFFSET_DB;
  ILOG0_DDD("CID-%04x: TX power limit %d dBm, offset %d dB",
            mtlk_vap_get_oid(core->vap_handle), limit, offset);
  MTLK_CORE_PDB_SET_INT(core, PARAM_DB_CORE_POWER_SELECTION, offset);
}
