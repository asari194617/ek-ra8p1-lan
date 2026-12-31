/* SPDX-License-Identifier: MIT */
#ifndef EK_REMOTE_FSP_OTA_H
#define EK_REMOTE_FSP_OTA_H

#include "remote_connector.h"

/* Enable OTA on the FSP MRAM pair and start the trial watchdog if needed. */
int ek_fsp_ota_init(struct ek_remote_operations *ops);

#endif
