/* SPDX-License-Identifier: MIT */
#ifndef EK_RA8P1_REMOTE_FREERTOS_H
#define EK_RA8P1_REMOTE_FREERTOS_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "remote_connector.h"

enum ek_remote_family {
    EK_REMOTE_IPV4,
    EK_REMOTE_IPV6,
};

/* Call from one dedicated FreeRTOS task after initializing the network and RTC.
 * Returns -1 on startup error. A successful listener stays in the task. */
int ek_remote_freertos_run(uint16_t port, enum ek_remote_family family,
                           const struct ek_remote_credentials *credentials,
                           const struct ek_remote_operations *operations);

/* Application-supplied hooks. The seed function fills the entire buffer or
 * returns a nonzero error. The clock returns UTC seconds or (time_t)-1. */
int ek_remote_board_seed(unsigned char *output, unsigned int length);
time_t ek_remote_board_time(time_t *output);

/* Feed application logs from tasks. Pass ek_remote_log_snapshot as .logs. */
void ek_remote_log_append(const char *data, size_t length);
int ek_remote_log_snapshot(void *context, char *buffer, size_t capacity);

#endif
