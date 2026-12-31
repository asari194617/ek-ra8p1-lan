/* SPDX-License-Identifier: MIT */
#include "ek_remote_freertos.h"

#include "FreeRTOS.h"
#include "FreeRTOS_IP.h"
#include "FreeRTOS_Sockets.h"
#include "task.h"

#include "tls.h"

enum { IDLE_TIMEOUT_MS = 3000, CONNECTION_TIMEOUT_MS = 60000 };

struct connection {
    Socket_t socket;
    TimeOut_t time;
    TickType_t remaining;
};

static bool set_io_timeout(struct connection *connection, int option)
{
    if (xTaskCheckForTimeOut(&connection->time, &connection->remaining) != pdFALSE) {
        return false;
    }

    const TickType_t idle = pdMS_TO_TICKS(IDLE_TIMEOUT_MS);
    TickType_t wait = connection->remaining < idle ? connection->remaining : idle;
    return FreeRTOS_setsockopt(connection->socket, 0, option, &wait, sizeof(wait)) == 0;
}

static int receive(WOLFSSL *ssl, char *buffer, int length, void *context)
{
    (void)ssl;
    struct connection *connection = context;
    if (!set_io_timeout(connection, FREERTOS_SO_RCVTIMEO)) {
        return WOLFSSL_CBIO_ERR_TIMEOUT;
    }
    BaseType_t count = FreeRTOS_recv(connection->socket, buffer, (size_t)length, 0);
    return count > 0 ? (int)count : WOLFSSL_CBIO_ERR_CONN_CLOSE;
}

static int send_data(WOLFSSL *ssl, char *buffer, int length, void *context)
{
    (void)ssl;
    struct connection *connection = context;
    if (!set_io_timeout(connection, FREERTOS_SO_SNDTIMEO)) {
        return WOLFSSL_CBIO_ERR_TIMEOUT;
    }
    BaseType_t count = FreeRTOS_send(connection->socket, buffer, (size_t)length, 0);
    return count > 0 ? (int)count : WOLFSSL_CBIO_ERR_CONN_CLOSE;
}

static Socket_t open_listener(uint16_t port, enum ek_remote_family family)
{
    uint8_t domain;
    switch (family) {
#if ipconfigUSE_IPv4
    case EK_REMOTE_IPV4: domain = FREERTOS_AF_INET; break;
#endif
#if ipconfigUSE_IPv6
    case EK_REMOTE_IPV6: domain = FREERTOS_AF_INET6; break;
#endif
    default: return FREERTOS_INVALID_SOCKET;
    }

    Socket_t listener = FreeRTOS_socket(domain, FREERTOS_SOCK_STREAM, FREERTOS_IPPROTO_TCP);
    if (listener == FREERTOS_INVALID_SOCKET) {
        return listener;
    }
    const struct freertos_sockaddr address = {
        .sin_len = sizeof(address),
        .sin_family = domain,
        .sin_port = FreeRTOS_htons(port),
    };
    const TickType_t wait = pdMS_TO_TICKS(IDLE_TIMEOUT_MS);
    if (FreeRTOS_bind(listener, &address, sizeof(address)) != 0 ||
        FreeRTOS_setsockopt(listener, 0, FREERTOS_SO_RCVTIMEO, &wait, sizeof(wait)) != 0 ||
        FreeRTOS_listen(listener, 1) != 0) {
        FreeRTOS_closesocket(listener);
        return FREERTOS_INVALID_SOCKET;
    }
    return listener;
}

static void run_client(Socket_t client, WOLFSSL_CTX *ctx, const struct ek_remote_operations *ops)
{
    if (ek_remote_board_time(NULL) > 0) {
        struct connection connection = {
            .socket = client,
            .remaining = pdMS_TO_TICKS(CONNECTION_TIMEOUT_MS),
        };
        vTaskSetTimeOutState(&connection.time);
        if (ek_remote_tls_serve(ctx, &connection, ops) == 0 &&
            FreeRTOS_shutdown(client, FREERTOS_SHUT_RDWR) == 0) {
            /* Let TCP deliver the response before closing its socket. */
            char discard[128];
            while (receive(NULL, discard, sizeof(discard), &connection) > 0) {
            }
        }
    }
    FreeRTOS_closesocket(client);
}

int ek_remote_freertos_run(uint16_t port, enum ek_remote_family family,
                           const struct ek_remote_credentials *credentials,
                           const struct ek_remote_operations *ops)
{
    if (port == 0 || credentials == NULL || ops == NULL || ek_remote_board_time(NULL) <= 0 ||
        wolfSSL_Init() != WOLFSSL_SUCCESS) {
        return -1;
    }
    WOLFSSL_CTX *ctx = ek_remote_tls(credentials, receive, send_data);
    if (ctx == NULL) {
        wolfSSL_Cleanup();
        return -1;
    }

    Socket_t listener = open_listener(port, family);
    if (listener == FREERTOS_INVALID_SOCKET) {
        wolfSSL_CTX_free(ctx);
        wolfSSL_Cleanup();
        return -1;
    }

    for (;;) {
        if (FreeRTOS_IsNetworkUp() != pdFALSE) {
            Socket_t client = FreeRTOS_accept(listener, NULL, NULL);
            if (client != FREERTOS_INVALID_SOCKET && client != NULL) {
                run_client(client, ctx, ops);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
