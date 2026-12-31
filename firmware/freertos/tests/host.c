/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "tls.h"

static int receive(WOLFSSL *ssl, char *buffer, int capacity, void *context)
{
    (void)ssl;
    ssize_t result = recv(*(int *)context, buffer, (size_t)capacity, 0);
    return result <= 0 ? WOLFSSL_CBIO_ERR_CONN_CLOSE : (int)result;
}

static int send_data(WOLFSSL *ssl, char *buffer, int size, void *context)
{
    (void)ssl;
    ssize_t result = send(*(int *)context, buffer, (size_t)size, 0);
    return result <= 0 ? WOLFSSL_CBIO_ERR_CONN_CLOSE : (int)result;
}

static struct ek_remote_blob read_der(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        exit(2);
    }
    unsigned char *buffer = malloc(8192);
    if (buffer == NULL) {
        exit(2);
    }
    size_t length = fread(buffer, 1, 8192, file);
    if (ferror(file) || length == 0 || !feof(file)) {
        exit(2);
    }
    fclose(file);
    return (struct ek_remote_blob){buffer, (int)length};
}

static int read_logs(void *context, char *buffer, size_t capacity)
{
    (void)context;
    return snprintf(buffer, capacity, "host test log\n");
}

struct test_image {
    size_t length;
    bool ready;
    bool reset;
};

static int begin(void *context, size_t length)
{
    struct test_image *image = context;
    (void)length;
    if (image->ready) {
        return -1;
    }
    image->length = 0;
    return 0;
}

static int write_image(void *context, const unsigned char *data, size_t length)
{
    struct test_image *image = context;
    for (size_t i = 0; i < length; ++i) {
        if (data[i] != 0) {
            return -1;
        }
    }
    image->length += length;
    return 0;
}

static int finish(void *context)
{
    struct test_image *image = context;
    image->ready = image->length == 4096;
    return image->ready ? 0 : -1;
}

static void abort_image(void *context)
{
    struct test_image *image = context;
    image->length = 0;
}

static int reset(void *context)
{
    struct test_image *image = context;
    image->reset = image->ready;
    return image->reset ? 0 : -1;
}

/* Port zero lets the kernel choose a free loopback port. */
int main(int argc, char **argv)
{
    if (argc != 5 || wolfSSL_Init() != WOLFSSL_SUCCESS) {
        return 2;
    }
    signal(SIGPIPE, SIG_IGN);
    const struct ek_remote_credentials credentials = {
        read_der(argv[1]),
        read_der(argv[2]),
        read_der(argv[3]),
    };
    WOLFSSL_CTX *ctx = ek_remote_tls(&credentials, receive, send_data);
    free((void *)credentials.board_certificate.data);
    free((void *)credentials.board_key.data);
    free((void *)credentials.operator_ca.data);
    if (ctx == NULL) {
        return 2;
    }

    int listener = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(0x7f000001),
    };
    socklen_t size = sizeof(address);
    if (listener < 0 || bind(listener, (const struct sockaddr *)&address, size) != 0 ||
        listen(listener, 1) != 0 ||
        getsockname(listener, (struct sockaddr *)&address, &size) != 0) {
        return 2;
    }
    struct test_image image = {0};
    const struct ek_remote_operations ops = {
        .context = &image,
        .logs = read_logs,
        .max_image_size = 8192,
        .begin_image = begin,
        .write_image = write_image,
        .finish_image = finish,
        .abort_image = abort_image,
        .schedule_reset = reset,
    };

    printf("%u\n", ntohs(address.sin_port));
    fflush(stdout);
    for (long i = 0; i < strtol(argv[4], NULL, 10); ++i) {
        int socket = accept(listener, NULL, NULL);
        if (socket < 0) {
            return 2;
        }
        const struct timeval timeout = {.tv_sec = 4};
        if (setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0 ||
            setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) != 0) {
            return 2;
        }
        ek_remote_tls_serve(ctx, &socket, &ops);
        close(socket);
    }
    close(listener);
    wolfSSL_CTX_free(ctx);
    wolfSSL_Cleanup();
    return 0;
}
