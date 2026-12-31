/* SPDX-License-Identifier: MIT */
#ifndef EK_RA8P1_REMOTE_HTTP_H
#define EK_RA8P1_REMOTE_HTTP_H

#include "remote_connector.h"

/* Dispatch exactly one request over a fully authenticated stream. */
struct ek_remote_stream {
    void *context;
    int (*read)(void *context, void *buffer, int capacity);
    int (*write)(void *context, const void *buffer, int length);
};

int ek_remote_http(const struct ek_remote_stream *stream,
                   const struct ek_remote_operations *operations);

#endif
