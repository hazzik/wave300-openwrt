/*
   The debug file radar_emulate in /proc/net/mtlk/<interface>/.
   mtlk_df_user.c includes this file, so the functions can use its static
   functions and types.
 */

/* Write a channel number to fake a radar hit and switch to that channel,
   or -1 to let the driver choose the channel. */
static int
mtlk_df_radar_emulate_write (struct file *file, const char *buf,
                             unsigned long count, void *data)
{
  char str[16];
  int channel;
  mtlk_df_t *df = (mtlk_df_t *)data;

  if (count >= sizeof(str))
    return -EINVAL;
  memset(str, 0, sizeof(str));
  if (copy_from_user(str, buf, count))
    return -EFAULT;
  if (sscanf(str, "%d", &channel) != 1)
    return -EINVAL;
  if (mtlk_df_user_cfg_set_int(mtlk_df_get_user(df), PRM_ID_11H_EMULATE_RADAR_DETECTION, (uint32)channel))
    return -EIO;
  return count;
}

static int mtlk_df_ui_reg_radar_emulate(mtlk_df_user_t* df_user)
{
  return mtlk_df_proc_node_add_wo_entry(
            "radar_emulate", df_user->slow_ctx->proc_df_node, df_user->df, mtlk_df_radar_emulate_write);
}

static void mtlk_df_ui_unreg_radar_emulate(mtlk_df_user_t* df_user)
{
  mtlk_df_proc_node_remove_entry("radar_emulate", df_user->slow_ctx->proc_df_node);
}
