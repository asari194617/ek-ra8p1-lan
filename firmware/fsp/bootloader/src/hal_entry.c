/* SPDX-License-Identifier: MIT */
#include "bootutil/bootutil.h"
#include "bootutil/fault_injection_hardening.h"
#include "hal_data.h"
#include "psa/crypto.h"
#include "rm_mcuboot_port.h"

void hal_entry(void)
{
    if (psa_crypto_init() == PSA_SUCCESS) {
        struct boot_rsp response = {0};
        FIH_DECLARE(result, FIH_FAILURE);
        FIH_CALL(boot_go, result, &response);
        if (FIH_EQ(result, FIH_SUCCESS)) {
            RM_MCUBOOT_PORT_BootApp(&response);
        }
    }
    /* Leave a failed boot available for recovery via the onboard debugger. */
    for (;;) {
        __WFI();
    }
}
