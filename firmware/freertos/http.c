/* SPDX-License-Identifier: MIT */
#include "http.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { REQUEST_CAPACITY = 2048, LOG_CAPACITY = 2048, IMAGE_CHUNK = 1024 };

struct request {
    char buffer[REQUEST_CAPACITY + 1];
    const char *line;
    size_t length;
    size_t received;
    bool has_length;
    bool upload_continue;
    unsigned char *body;
};

static bool equal_header(const char *name, const char *lowercase)
{
    while (*name != '\0' && *lowercase != '\0') {
        unsigned char c = (unsigned char)*name++;
        if (c >= 'A' && c <= 'Z') {
            c = (unsigned char)(c + 'a' - 'A');
        }
        if (c != (unsigned char)*lowercase++) {
            return false;
        }
    }
    return *name == '\0' && *lowercase == '\0';
}

static bool content_length(const char *value, size_t *length)
{
    *length = 0;
    if (*value == '\0') {
        return false;
    }
    for (; *value != '\0'; ++value) {
        if (*value < '0' || *value > '9') {
            return false;
        }
        size_t digit = (size_t)(*value - '0');
        if (*length > (SIZE_MAX - digit) / 10) {
            return false;
        }
        *length = *length * 10 + digit;
    }
    return true;
}

static int parse_headers(struct request *request, char *end)
{
    char *next = strstr(request->buffer, "\r\n");
    request->line = request->buffer;
    *next = '\0';

    while (next != end) {
        char *name = next + 2;
        next = strstr(name, "\r\n");
        *next = '\0';
        char *value = strchr(name, ':');
        if (value == NULL || value == name) {
            return 400;
        }
        *value++ = '\0';
        if (strpbrk(name, " \t") != NULL) {
            return 400;
        }
        value += strspn(value, " \t");
        size_t size = strlen(value);
        while (size > 0 && (value[size - 1] == ' ' || value[size - 1] == '\t')) {
            value[--size] = '\0';
        }

        if (equal_header(name, "transfer-encoding")) {
            return 400;
        }
        if (equal_header(name, "content-length")) {
            if (request->has_length || !content_length(value, &request->length)) {
                return 400;
            }
            request->has_length = true;
        }
        if (equal_header(name, "expect")) {
            if (request->upload_continue || !equal_header(value, "100-continue")) {
                return 417;
            }
            request->upload_continue = true;
        }
    }
    return request->received <= request->length ? 0 : 400;
}

static int read_request(const struct ek_remote_stream *stream, struct request *request)
{
    int used = 0;
    while (used < REQUEST_CAPACITY) {
        int count = stream->read(stream->context, request->buffer + used, REQUEST_CAPACITY - used);
        if (count <= 0) {
            return -1;
        }
        used += count;
        request->buffer[used] = '\0';
        char *end = strstr(request->buffer, "\r\n\r\n");
        int header_size = end == NULL ? used : (int)(end + 4 - request->buffer);
        if (memchr(request->buffer, '\0', (size_t)header_size) != NULL) {
            return 400;
        }
        if (end != NULL) {
            request->body = (unsigned char *)request->buffer + header_size;
            request->received = (size_t)(used - header_size);
            return parse_headers(request, end);
        }
    }
    return 431;
}

static bool write_all(const struct ek_remote_stream *stream, const char *data, int length)
{
    while (length > 0) {
        int written = stream->write(stream->context, data, length);
        if (written <= 0) {
            return false;
        }
        length -= written;
        data += written;
    }
    return true;
}

static int reply(const struct ek_remote_stream *stream, const char *status, const char *body,
                 int size)
{
    char header[192];
    int length = snprintf(header, sizeof(header),
                          "HTTP/1.1 %s\r\nConnection: close\r\n"
                          "Content-Type: text/plain; charset=utf-8\r\n"
                          "Cache-Control: no-store\r\nContent-Length: %d\r\n\r\n",
                          status, size);
    if (length < 0 || (size_t)length >= sizeof(header) || !write_all(stream, header, length) ||
        !write_all(stream, body, size)) {
        return -1;
    }
    return 0;
}

static int no_body(const struct ek_remote_stream *stream, const char *status)
{
    return reply(stream, status, "", 0);
}

static bool receive_image(const struct ek_remote_stream *stream, const struct request *request,
                          const struct ek_remote_operations *ops)
{
    unsigned char chunk[IMAGE_CHUNK];
    if (request->received > 0 &&
        ops->write_image(ops->context, request->body, request->received) != 0) {
        return false;
    }
    size_t remaining = request->length - request->received;
    while (remaining > 0) {
        int capacity = (int)(remaining < sizeof(chunk) ? remaining : sizeof(chunk));
        int count = stream->read(stream->context, chunk, capacity);
        if (count <= 0 || ops->write_image(ops->context, chunk, (size_t)count) != 0) {
            return false;
        }
        remaining -= (size_t)count;
    }
    return ops->finish_image(ops->context) == 0;
}

static int upload(const struct ek_remote_stream *stream, const struct request *request,
                  const struct ek_remote_operations *ops)
{
    if (!request->has_length || request->length == 0) {
        return no_body(stream, "411 Length Required");
    }
    if (ops->max_image_size == 0 || ops->begin_image == NULL || ops->write_image == NULL ||
        ops->finish_image == NULL || ops->abort_image == NULL) {
        return no_body(stream, "503 Service Unavailable");
    }
    if (request->length > ops->max_image_size) {
        return no_body(stream, "413 Content Too Large");
    }
    if (ops->begin_image(ops->context, request->length) != 0) {
        return no_body(stream, "409 Conflict");
    }

    static const char ready[] = "HTTP/1.1 100 Continue\r\n\r\n";
    if (request->upload_continue && !write_all(stream, ready, sizeof(ready) - 1)) {
        ops->abort_image(ops->context);
        return -1;
    }
    if (!receive_image(stream, request, ops)) {
        ops->abort_image(ops->context);
        return no_body(stream, "422 Unprocessable Content");
    }
    return no_body(stream, "202 Accepted");
}

static int logs(const struct ek_remote_stream *stream, const struct ek_remote_operations *ops)
{
    char snapshot[LOG_CAPACITY];
    if (ops->logs == NULL) {
        return no_body(stream, "503 Service Unavailable");
    }
    int length = ops->logs(ops->context, snapshot, sizeof(snapshot));
    if (length < 0 || (size_t)length > sizeof(snapshot)) {
        return no_body(stream, "503 Service Unavailable");
    }
    return reply(stream, "200 OK", snapshot, length);
}

int ek_remote_http(const struct ek_remote_stream *stream, const struct ek_remote_operations *ops)
{
    struct request request = {0};
    int error = read_request(stream, &request);
    switch (error) {
    case -1: return -1;
    case 400: return no_body(stream, "400 Bad Request");
    case 417: return no_body(stream, "417 Expectation Failed");
    case 431: return no_body(stream, "431 Request Header Fields Too Large");
    default: break;
    }

    if (strcmp(request.line, "PUT /v1/firmware HTTP/1.1") == 0) {
        return upload(stream, &request, ops);
    }
    if (request.length != 0 || request.upload_continue) {
        return no_body(stream, "400 Bad Request");
    }
    if (strcmp(request.line, "GET /v1/status HTTP/1.1") == 0) {
        return reply(stream, "200 OK", "ready\n", sizeof("ready\n") - 1);
    }
    if (strcmp(request.line, "GET /v1/logs HTTP/1.1") == 0) {
        return logs(stream, ops);
    }
    if (strcmp(request.line, "POST /v1/confirm HTTP/1.1") == 0) {
        if (ops->confirm_image == NULL) {
            return no_body(stream, "503 Service Unavailable");
        }
        return no_body(stream,
                       ops->confirm_image(ops->context) == 0 ? "204 No Content" : "409 Conflict");
    }
    if (strcmp(request.line, "POST /v1/reboot HTTP/1.1") == 0) {
        bool scheduled = ops->schedule_reset != NULL && ops->schedule_reset(ops->context) == 0;
        return no_body(stream, scheduled ? "202 Accepted" : "503 Service Unavailable");
    }
    return no_body(stream, "404 Not Found");
}
