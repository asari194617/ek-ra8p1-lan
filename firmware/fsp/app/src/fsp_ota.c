/* SPDX-License-Identifier: MIT */
#include "fsp_ota.h"
#include "ek_remote_freertos.h"
#include "remote_flash_map.h"

#include "FreeRTOS.h"
#include "hal_data.h"
#include "timers.h"

#include "bootutil/image.h"
#include "bootutil_priv.h"
#include "flash_map_backend/flash_map_backend.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if MCUBOOT_IMAGE_NUMBER != 1 || !MCUBOOT_SWAP_USING_SCRATCH || !defined(MCUBOOT_SIGN_EC256)
#error "The EK-RA8P1 connector requires one MCUboot image, scratch swap, and ECDSA P-256."
#endif

enum {
    IMAGE_LIMIT = EK_SLOT_SIZE - EK_MRAM_SECTOR,
    MIN_IMAGE = EK_IMAGE_HEADER + 8,
    WRITE_ALIGNMENT = BSP_FEATURE_MRAM_PROGRAMMING_SIZE_BYTES,
    WRITE_BUFFER = 1024,
};
_Static_assert(WRITE_BUFFER % WRITE_ALIGNMENT == 0, "MRAM alignment is required");

static struct {
    const struct flash_area *slot;
    uint32_t length;
    uint32_t written;
    _Alignas(WRITE_ALIGNMENT) unsigned char buffer[WRITE_BUFFER];
    bool blocked;
    TimerHandle_t trial;
    TimerHandle_t reset;
} ota;

static bool matches(const struct flash_area *area, uint32_t address, uint32_t length)
{
    return area != NULL && area->fa_off == address && area->fa_size == length;
}

static int open_slot(int slot, uint32_t address, uint32_t length, const struct flash_area **area)
{
    int id = flash_area_id_from_multi_image_slot(0, slot);
    if (id < 0 || flash_area_open((uint8_t)id, area) != 0) {
        return -1;
    }
    return matches(*area, address, length) ? 0 : -1;
}

static int clear_trailer(const struct flash_area *area)
{
    return flash_area_erase(area, EK_SLOT_SIZE - EK_MRAM_SECTOR, EK_MRAM_SECTOR);
}

static int begin(void *context, size_t length)
{
    (void)context;
    if (ota.blocked || ota.slot != NULL || length < MIN_IMAGE || length > IMAGE_LIMIT ||
        boot_swap_type() != BOOT_SWAP_TYPE_NONE) {
        return -1;
    }
    const struct flash_area *area;
    if (open_slot(BOOT_SLOT_SECONDARY, EK_SECONDARY_ADDRESS, EK_SLOT_SIZE, &area) != 0) {
        return -1;
    }
    /* Clear the activation trailer before altering any payload sectors. */
    if (clear_trailer(area) != 0 || flash_area_erase(area, 0, IMAGE_LIMIT) != 0) {
        flash_area_close(area);
        ota.blocked = true;
        return -1;
    }
    ota.slot = area;
    ota.length = (uint32_t)length;
    ota.written = 0;
    return 0;
}

static int write_chunk(void *context, const unsigned char *data, size_t length)
{
    (void)context;
    if (ota.slot == NULL || length > ota.length - ota.written) {
        return -1;
    }
    while (length > 0) {
        uint32_t used = ota.written % WRITE_BUFFER;
        uint32_t available = WRITE_BUFFER - used;
        uint32_t count = length < available ? (uint32_t)length : available;
        memcpy(ota.buffer + used, data, count);
        ota.written += count;
        if (count == available &&
            flash_area_write(ota.slot, ota.written - WRITE_BUFFER, ota.buffer, WRITE_BUFFER) != 0) {
            return -1;
        }
        data += count;
        length -= count;
    }
    return 0;
}

static int flush_image(void)
{
    uint32_t buffered = ota.written % WRITE_BUFFER;
    if (buffered != 0) {
        uint32_t padded = (buffered + WRITE_ALIGNMENT - 1) / WRITE_ALIGNMENT * WRITE_ALIGNMENT;
        memset(ota.buffer + buffered, flash_area_erased_val(ota.slot), padded - buffered);
        if (flash_area_write(ota.slot, ota.written - buffered, ota.buffer, padded) != 0) {
            return -1;
        }
    }
    return flash_on_chip_flush(ota.slot);
}

static bool newer(const struct image_version *candidate, const struct image_version *current)
{
    if (candidate->iv_major != current->iv_major) {
        return candidate->iv_major > current->iv_major;
    }
    if (candidate->iv_minor != current->iv_minor) {
        return candidate->iv_minor > current->iv_minor;
    }
    if (candidate->iv_revision != current->iv_revision) {
        return candidate->iv_revision > current->iv_revision;
    }
    return candidate->iv_build_num > current->iv_build_num;
}

static bool verify(const struct flash_area *primary)
{
    struct image_header candidate, current;
    if (boot_image_load_header(ota.slot, &candidate) != 0 ||
        boot_image_load_header(primary, &current) != 0 || candidate.ih_flags != 0 ||
        candidate.ih_hdr_size != EK_IMAGE_HEADER || !newer(&candidate.ih_ver, &current.ih_ver) ||
        candidate.ih_img_size > ota.length - EK_IMAGE_HEADER ||
        candidate.ih_protect_tlv_size > ota.length - EK_IMAGE_HEADER - candidate.ih_img_size) {
        return false;
    }

    struct image_tlv_iter tlv;
    if (bootutil_tlv_iter_begin(&tlv, &candidate, ota.slot, IMAGE_TLV_ANY, false) != 0 ||
        tlv.tlv_end != ota.length) {
        return false;
    }

    struct boot_loader_state state = {0};
    BOOT_IMG_AREA(&state, BOOT_SLOT_PRIMARY) = primary;
    BOOT_IMG_AREA(&state, BOOT_SLOT_SECONDARY) = ota.slot;
    const struct flash_area *scratch;
    if (flash_area_open(FLASH_AREA_IMAGE_SCRATCH, &scratch) != 0 ||
        !matches(scratch, EK_SCRATCH_ADDRESS, EK_MRAM_SECTOR)) {
        return false;
    }
    state.scratch.area = scratch;
    struct boot_sector_buffer sectors;
    if (boot_read_sectors(&state, &sectors) != 0) {
        flash_area_close(scratch);
        return false;
    }
    uint8_t buffer[512];
    FIH_DECLARE(result, FIH_FAILURE);
    FIH_CALL(bootutil_img_validate, result, &state, &candidate, ota.slot, buffer, sizeof(buffer),
             NULL, 0, NULL);
    flash_area_close(scratch);
    return FIH_EQ(result, FIH_SUCCESS);
}

static int finish(void *context)
{
    (void)context;
    const struct flash_area *primary;
    if (ota.slot == NULL || ota.written != ota.length || flush_image() != 0 ||
        open_slot(BOOT_SLOT_PRIMARY, EK_PRIMARY_ADDRESS, EK_SLOT_SIZE, &primary) != 0) {
        return -1;
    }
    bool valid = verify(primary);
    flash_area_close(primary);
    if (!valid || boot_set_pending(0) != 0 || flash_on_chip_flush(ota.slot) != 0 ||
        boot_swap_type() != BOOT_SWAP_TYPE_TEST) {
        return -1;
    }
    flash_area_close(ota.slot);
    ota.slot = NULL;
    ek_remote_log_append("firmware staged for trial boot\n",
                         sizeof("firmware staged for trial boot\n") - 1);
    return 0;
}

static void abort_upload(void *context)
{
    (void)context;
    if (ota.slot != NULL) {
        int flush = flash_on_chip_flush(ota.slot);
        int trailer = clear_trailer(ota.slot);
        int header = flash_area_erase(ota.slot, 0, EK_MRAM_SECTOR);
        ota.blocked = flush != 0 || trailer != 0 || header != 0;
        flash_area_close(ota.slot);
        ota.slot = NULL;
    }
}

static void reset_now(TimerHandle_t timer)
{
    (void)timer;
    NVIC_SystemReset();
}

static int defer_reset(void *context)
{
    (void)context;
    return xTimerStart(ota.reset, 0) == pdPASS ? 0 : -1;
}

static int confirm(void *context)
{
    (void)context;
    if (boot_swap_type() != BOOT_SWAP_TYPE_REVERT) {
        return -1;
    }
    const struct flash_area *primary;
    if (open_slot(BOOT_SLOT_PRIMARY, EK_PRIMARY_ADDRESS, EK_SLOT_SIZE, &primary) != 0) {
        return -1;
    }
    int status = boot_set_confirmed();
    if (status == 0) {
        status = flash_on_chip_flush(primary);
    }
    flash_area_close(primary);
    if (status != 0 || boot_swap_type() != BOOT_SWAP_TYPE_NONE) {
        return -1;
    }
    xTimerStop(ota.trial, 0);
    ek_remote_log_append("firmware confirmed\n", sizeof("firmware confirmed\n") - 1);
    return 0;
}

static int log_installed_version(void)
{
    const struct flash_area *primary;
    if (open_slot(BOOT_SLOT_PRIMARY, EK_PRIMARY_ADDRESS, EK_SLOT_SIZE, &primary) != 0) {
        return -1;
    }
    struct image_header header;
    int status = boot_image_load_header(primary, &header);
    flash_area_close(primary);
    if (status != 0) {
        return -1;
    }
    char message[64];
    int length = snprintf(
        message, sizeof(message), "firmware %u.%u.%u+%lu\n", (unsigned int)header.ih_ver.iv_major,
        (unsigned int)header.ih_ver.iv_minor, (unsigned int)header.ih_ver.iv_revision,
        (unsigned long)header.ih_ver.iv_build_num);
    if (length > 0 && (size_t)length < sizeof(message)) {
        ek_remote_log_append(message, (size_t)length);
    }
    return 0;
}

int ek_fsp_ota_init(struct ek_remote_operations *ops)
{
    static StaticTimer_t trial_timer, reset_timer;
    ota.trial = xTimerCreateStatic("ota trial", pdMS_TO_TICKS(120000), pdFALSE, NULL, reset_now,
                                   &trial_timer);
    ota.reset = xTimerCreateStatic("ota reboot", pdMS_TO_TICKS(500), pdFALSE, NULL, reset_now,
                                   &reset_timer);
    if (ota.trial == NULL || ota.reset == NULL || log_installed_version() != 0) {
        return -1;
    }
    int swap = boot_swap_type();
    if (swap < 0 || swap == BOOT_SWAP_TYPE_FAIL || swap == BOOT_SWAP_TYPE_PANIC) {
        return -1;
    }
    if (swap == BOOT_SWAP_TYPE_REVERT) {
        if (xTimerStart(ota.trial, 0) != pdPASS) {
            NVIC_SystemReset();
        }
        ek_remote_log_append("firmware trial boot, confirmation required\n",
                             sizeof("firmware trial boot, confirmation required\n") - 1);
    }

    ops->max_image_size = IMAGE_LIMIT;
    ops->begin_image = begin;
    ops->write_image = write_chunk;
    ops->finish_image = finish;
    ops->abort_image = abort_upload;
    ops->schedule_reset = defer_reset;
    ops->confirm_image = confirm;
    return 0;
}
