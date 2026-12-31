/* SPDX-License-Identifier: MIT */
#ifndef EK_RA8P1_REMOTE_CONNECTOR_H
#define EK_RA8P1_REMOTE_CONNECTOR_H

#include <stddef.h>

struct ek_remote_blob {
    const unsigned char *data;
    int size;
};

struct ek_remote_credentials {
    struct ek_remote_blob board_certificate;
    struct ek_remote_blob board_key;
    struct ek_remote_blob operator_ca;
};

struct ek_remote_operations {
    void *context;
    /* Return a snapshot size, or a negative value on failure. */
    int (*logs)(void *context, char *buffer, size_t capacity);
    /* All four callbacks and a non-zero max_image_size enable firmware uploads. */
    size_t max_image_size;
    int (*begin_image)(void *context, size_t length);
    int (*write_image)(void *context, const unsigned char *data, size_t length);
    /* Verify a signed image and mark the inactive slot for a trial boot. */
    int (*finish_image)(void *context);
    /* Invalidate any partial image after a successful begin_image. */
    void (*abort_image)(void *context);
    /* Request a deferred reset. Must return in time to send the response. */
    int (*schedule_reset)(void *context);
    int (*confirm_image)(void *context);
};

#endif
