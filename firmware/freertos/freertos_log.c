/* SPDX-License-Identifier: MIT */
#include "ek_remote_freertos.h"

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

static char log_buffer[2048];
static size_t used;
static size_t next;

void ek_remote_log_append(const char *data, size_t length)
{
    if (data == NULL || length == 0) {
        return;
    }
    if (length > sizeof(log_buffer)) {
        data += length - sizeof(log_buffer);
        length = sizeof(log_buffer);
    }

    taskENTER_CRITICAL();
    size_t space = sizeof(log_buffer) - next;
    size_t first = length < space ? length : space;
    memcpy(log_buffer + next, data, first);
    memcpy(log_buffer, data + first, length - first);
    next = (next + length) % sizeof(log_buffer);
    used = used + length < sizeof(log_buffer) ? used + length : sizeof(log_buffer);
    taskEXIT_CRITICAL();
}

int ek_remote_log_snapshot(void *context, char *buffer, size_t capacity)
{
    (void)context;
    taskENTER_CRITICAL();
    size_t length = used < capacity ? used : capacity;
    size_t first_offset = (next + sizeof(log_buffer) - length) % sizeof(log_buffer);
    size_t available = sizeof(log_buffer) - first_offset;
    size_t first = length < available ? length : available;
    memcpy(buffer, log_buffer + first_offset, first);
    memcpy(buffer + first, log_buffer, length - first);
    taskEXIT_CRITICAL();
    return (int)length;
}
