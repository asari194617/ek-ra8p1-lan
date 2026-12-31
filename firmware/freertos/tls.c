/* SPDX-License-Identifier: MIT */
#include "tls.h"

#include <wolfssl/wolfcrypt/asn_public.h>

#include "http.h"

#if defined(WOLFSSL_EARLY_DATA) || defined(NO_ASN_TIME) || defined(WOLFSSL_NO_ASN_STRICT)
#error "Build with early data disabled and strict, time-checked certificates"
#endif

static int check_certificate(WOLFSSL_X509 *certificate)
{
    return certificate != NULL && wolfSSL_X509_get_pubkey_type(certificate) == CTC_ML_DSA_65 &&
           wolfSSL_X509_get_signature_type(certificate) == CTC_ML_DSA_65;
}

static int check_der(struct ek_remote_blob der)
{
    WOLFSSL_X509 *certificate =
        wolfSSL_X509_load_certificate_buffer(der.data, der.size, WOLFSSL_FILETYPE_ASN1);
    int valid = check_certificate(certificate);
    wolfSSL_X509_free(certificate);
    return valid;
}

WOLFSSL_CTX *ek_remote_tls(const struct ek_remote_credentials *credentials, CallbackIORecv receive,
                           CallbackIOSend send)
{
    if (!check_der(credentials->board_certificate) || !check_der(credentials->operator_ca)) {
        return NULL;
    }

    WOLFSSL_CTX *ctx = wolfSSL_CTX_new(wolfTLSv1_3_server_method());
    if (ctx == NULL) {
        return NULL;
    }
    int group = WOLFSSL_SECP256R1MLKEM768;
    if (wolfSSL_CTX_set_groups(ctx, &group, 1) != WOLFSSL_SUCCESS ||
        wolfSSL_CTX_set1_sigalgs_list(ctx, "MLDSA65") != WOLFSSL_SUCCESS ||
        wolfSSL_CTX_set1_sigalgs_cert_list(ctx, "MLDSA65") != WOLFSSL_SUCCESS ||
        wolfSSL_CTX_set_cipher_list(ctx, "TLS_AES_256_GCM_SHA384") != WOLFSSL_SUCCESS ||
        wolfSSL_CTX_load_verify_buffer(ctx, credentials->operator_ca.data,
                                       credentials->operator_ca.size,
                                       WOLFSSL_FILETYPE_ASN1) != WOLFSSL_SUCCESS ||
        wolfSSL_CTX_use_certificate_buffer(ctx, credentials->board_certificate.data,
                                           credentials->board_certificate.size,
                                           WOLFSSL_FILETYPE_ASN1) != WOLFSSL_SUCCESS ||
        wolfSSL_CTX_use_PrivateKey_buffer(ctx, credentials->board_key.data,
                                          credentials->board_key.size,
                                          WOLFSSL_FILETYPE_ASN1) != WOLFSSL_SUCCESS ||
        wolfSSL_CTX_check_private_key(ctx) != WOLFSSL_SUCCESS) {
        wolfSSL_CTX_free(ctx);
        return NULL;
    }

    wolfSSL_CTX_set_verify(ctx, WOLFSSL_VERIFY_PEER | WOLFSSL_VERIFY_FAIL_IF_NO_PEER_CERT, NULL);
    wolfSSL_CTX_set_verify_depth(ctx, 0);
#ifndef NO_SESSION_CACHE
    wolfSSL_CTX_set_session_cache_mode(ctx, WOLFSSL_SESS_CACHE_OFF);
#endif
#ifdef HAVE_SESSION_TICKET
    if (wolfSSL_CTX_no_ticket_TLSv13(ctx) != WOLFSSL_SUCCESS) {
        wolfSSL_CTX_free(ctx);
        return NULL;
    }
#endif
    wolfSSL_CTX_SetIORecv(ctx, receive);
    wolfSSL_CTX_SetIOSend(ctx, send);
    return ctx;
}

static int tls_read(void *context, void *data, int size)
{
    return wolfSSL_read(context, data, size);
}

static int tls_write(void *context, const void *data, int size)
{
    return wolfSSL_write(context, data, size);
}

int ek_remote_tls_serve(WOLFSSL_CTX *ctx, void *transport, const struct ek_remote_operations *ops)
{
    WOLFSSL *ssl = wolfSSL_new(ctx);
    if (ssl == NULL) {
        return -1;
    }

    int result = -1;
    wolfSSL_SetIOReadCtx(ssl, transport);
    wolfSSL_SetIOWriteCtx(ssl, transport);
    if (wolfSSL_accept(ssl) == WOLFSSL_SUCCESS &&
        wolfSSL_get_negotiated_group(ssl) == WOLFSSL_SECP256R1MLKEM768 &&
        !wolfSSL_session_reused(ssl)) {
        WOLFSSL_X509 *peer = wolfSSL_get_peer_certificate(ssl);
        if (check_certificate(peer)) {
            const struct ek_remote_stream stream = {ssl, tls_read, tls_write};
            result = ek_remote_http(&stream, ops);
            wolfSSL_shutdown(ssl);
        }
        wolfSSL_X509_free(peer);
    }
    wolfSSL_free(ssl);
    return result;
}
