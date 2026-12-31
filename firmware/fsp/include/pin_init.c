/* SPDX-License-Identifier: MIT */
#include "hal_data.h"

void R_BSP_WarmStart(bsp_warm_start_event_t event);

void R_BSP_WarmStart(bsp_warm_start_event_t event)
{
    if (event == BSP_WARM_START_POST_C) {
        R_IOPORT_Open(&g_ioport_ctrl, &g_bsp_pin_cfg);
    }
}
