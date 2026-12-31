/* SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <string.h>

#include "FreeRTOS.h"
#include "FreeRTOS_DHCP.h"
#include "FreeRTOS_IP.h"
#include "net_thread.h"
#include "psa/crypto.h"
#include "rm_psa_crypto.h"
#include "semphr.h"
#include "task.h"

#include "ek_remote_freertos.h"
#include "fsp_ota.h"
#include "provisioning.h"

static SemaphoreHandle_t rng_lock;
static bool rtc_open;

int ek_remote_board_seed(unsigned char *output, unsigned int length)
{
    if (length == 0) {
        return 0;
    }
    if (xSemaphoreTake(rng_lock, pdMS_TO_TICKS(100)) != pdTRUE) {
        return -1;
    }
    uint32_t generated = 0;
    fsp_err_t result = RM_PSA_CRYPTO_TRNG_Read(output, length, &generated);
    xSemaphoreGive(rng_lock);
    return result == FSP_SUCCESS && generated == length ? 0 : -1;
}

BaseType_t xApplicationGetRandomNumber(uint32_t *output)
{
    return ek_remote_board_seed((unsigned char *)output, sizeof(*output)) == 0 ? pdTRUE : pdFALSE;
}

uint32_t ulApplicationGetNextSequenceNumber(uint32_t source, uint16_t source_port, uint32_t target,
                                            uint16_t target_port)
{
    (void)source;
    (void)source_port;
    (void)target;
    (void)target_port;
    uint32_t sequence = 0;
    if (xApplicationGetRandomNumber(&sequence) != pdTRUE) {
        NVIC_SystemReset();
    }
    return sequence;
}

time_t ek_remote_board_time(time_t *output)
{
    static const uint16_t days_before_month[] = {0,   31,  59,  90,  120, 151,
                                                 181, 212, 243, 273, 304, 334};
    rtc_time_t rtc;
    rtc_info_t clock_info;
    time_t value = (time_t)-1;
    if (rtc_open && R_RTC_InfoGet(g_rtc.p_ctrl, &clock_info) == FSP_SUCCESS &&
        clock_info.status == RTC_STATUS_RUNNING &&
        R_RTC_CalendarTimeGet(g_rtc.p_ctrl, &rtc) == FSP_SUCCESS && rtc.tm_year >= 125 &&
        rtc.tm_year <= 199 && rtc.tm_mon >= 0 && rtc.tm_mon < 12 && rtc.tm_mday >= 1 &&
        rtc.tm_mday <= 31 && rtc.tm_hour >= 0 && rtc.tm_hour < 24 && rtc.tm_min >= 0 &&
        rtc.tm_min < 60 && rtc.tm_sec >= 0 && rtc.tm_sec < 60) {
        unsigned int year = (unsigned int)rtc.tm_year + 1900;
        /* The configured RTC stores dates in 2000–2099. */
        uint64_t days = (year - 1970u) * 365u + (year - 1969u) / 4u +
                        days_before_month[rtc.tm_mon] + (unsigned int)rtc.tm_mday - 1u;
        if (year % 4u == 0 && rtc.tm_mon >= 2) {
            ++days;
        }
        uint64_t seconds = days * 86400u + (unsigned int)rtc.tm_hour * 3600u +
                           (unsigned int)rtc.tm_min * 60u + (unsigned int)rtc.tm_sec;
        if ((uint64_t)(time_t)seconds == seconds && (time_t)seconds > 0) {
            value = (time_t)seconds;
        }
    }
    if (output != NULL) {
        *output = value;
    }
    return value;
}

/* Use the physical debug session to provision UTC when the RTC has stopped. */
int ek_fsp_set_utc(uint64_t seconds);
int ek_fsp_set_utc(uint64_t seconds)
{
    time_t unix_time = (time_t)seconds;
    rtc_time_t calendar;
    if (!rtc_open || unix_time <= 0 || (uint64_t)unix_time != seconds ||
        gmtime_r(&unix_time, &calendar) == NULL || calendar.tm_year < 125 ||
        calendar.tm_year > 199) {
        return -1;
    }
    if (ek_remote_board_time(NULL) <= 0 && R_RTC_ClockSourceSet(g_rtc.p_ctrl) != FSP_SUCCESS) {
        return -1;
    }
    return R_RTC_CalendarTimeSet(g_rtc.p_ctrl, &calendar) == FSP_SUCCESS ? 0 : -1;
}

#if ipconfigUSE_DHCP_HOOK
eDHCPCallbackAnswer_t xApplicationDHCPHook(eDHCPCallbackPhase_t phase, uint32_t address)
{
    (void)phase;
    (void)address;
    return eDHCPContinue;
}
#endif

#if ipconfigUSE_NETWORK_EVENT_HOOK
void vApplicationIPNetworkEventHook(eIPCallbackEvent_t event)
{
    const char *message = event == eNetworkUp ? "ethernet up\n" : "ethernet down\n";
    ek_remote_log_append(message, strlen(message));
}
#endif

#if ipconfigSUPPORT_OUTGOING_PINGS
void vApplicationPingReplyHook(ePingReplyStatus_t status, uint16_t identifier)
{
    (void)status;
    (void)identifier;
}
#endif

const char *pcApplicationHostnameHook(void);
const char *pcApplicationHostnameHook(void) { return "ek-ra8p1"; }

static BaseType_t start_network(void)
{
    /* Get an administratively local per-board Ethernet address from its unique ID. */
    const bsp_unique_id_t *id = R_BSP_UniqueIdGet();
    const uint8_t *bytes = (const uint8_t *)id;
    uint8_t mac[6] = {0x02, 0, 0, 0, 0, 0};
    for (size_t i = 0; i < sizeof(*id); ++i) {
        mac[1u + i % 5u] ^= bytes[i];
    }
    static const uint8_t address[4] = {192, 168, 1, 42};
    static const uint8_t netmask[4] = {255, 255, 255, 0};
    static const uint8_t gateway[4] = {192, 168, 1, 1};
    static const uint8_t dns[4] = {0};
    return FreeRTOS_IPInit(address, netmask, gateway, dns, mac);
}

static void boot_failure(void)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void net_thread_entry(void *parameter)
{
    (void)parameter;
    static StaticSemaphore_t rng_mutex;
    rng_lock = xSemaphoreCreateMutexStatic(&rng_mutex);
    struct ek_remote_operations operations = {.logs = ek_remote_log_snapshot};
    if (rng_lock == NULL || psa_crypto_init() != PSA_SUCCESS || ek_fsp_ota_init(&operations) != 0) {
        boot_failure();
    }
    rtc_open = R_RTC_Open(g_rtc.p_ctrl, g_rtc.p_cfg) == FSP_SUCCESS;
    if (!rtc_open || start_network() != pdPASS) {
        boot_failure();
    }
    /* Stopped/invalid RTC prevents certificate validation and therefore the listener. */
    while (ek_remote_board_time(NULL) <= 0) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    ek_remote_freertos_run(8443, EK_REMOTE_IPV4, &ek_fsp_credentials, &operations);
    boot_failure();
}
