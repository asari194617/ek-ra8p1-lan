/* SPDX-License-Identifier: MIT */
#ifndef EK_RA8P1_REMOTE_TLS_H
#define EK_RA8P1_REMOTE_TLS_H

#ifdef WOLFSSL_USER_SETTINGS
#include <wolfssl/wolfcrypt/settings.h>
#else
#include <wolfssl/options.h>
#endif
#include <wolfssl/ssl.h>

#include "remote_connector.h"

WOLFSSL_CTX *ek_remote_tls(const struct ek_remote_credentials *credentials, CallbackIORecv receive,
                           CallbackIOSend send);
int ek_remote_tls_serve(WOLFSSL_CTX *ctx, void *transport,
                        const struct ek_remote_operations *operations);

#endif
