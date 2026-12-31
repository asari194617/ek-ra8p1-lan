/* SPDX-License-Identifier: MIT */
#undef NDEBUG
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "http.h"

struct fixture {
    const char *input;
    size_t length;
    size_t offset;
    int aborts;
    int write_limit;
    int snapshot_result;
    char output[512];
    size_t written;
};

static int read_data(void *context, void *buffer, int capacity)
{
    struct fixture *fixture = context;
    size_t length = fixture->length - fixture->offset;
    if (length > (size_t)capacity) {
        length = (size_t)capacity;
    }
    memcpy(buffer, fixture->input + fixture->offset, length);
    fixture->offset += length;
    return (int)length;
}

static int write_data(void *context, const void *buffer, int length)
{
    struct fixture *fixture = context;
    if (fixture->write_limit == 0) {
        return -1;
    }
    /* Model short writes. */
    int written = length > 7 ? 7 : length;
    --fixture->write_limit;
    assert(fixture->written + (size_t)written < sizeof(fixture->output));
    memcpy(fixture->output + fixture->written, buffer, (size_t)written);
    fixture->written += (size_t)written;
    return written;
}

static int begin(void *context, size_t length)
{
    (void)context;
    return length == 5 ? -1 : 0;
}

static int write_image(void *context, const unsigned char *data, size_t length)
{
    (void)context;
    return length > 0 && data[0] == '!' ? -1 : 0;
}

static int finish(void *context)
{
    (void)context;
    return 0;
}

static void abort_image(void *context)
{
    struct fixture *fixture = context;
    ++fixture->aborts;
}

static int snapshot(void *context, char *buffer, size_t capacity)
{
    struct fixture *fixture = context;
    assert(capacity > 4);
    memcpy(buffer, "log\n", 4);
    return fixture->snapshot_result;
}

static int reboot(void *context)
{
    (void)context;
    return 0;
}

static void check(struct fixture fixture, const char *status, int aborts)
{
    struct ek_remote_stream stream = {&fixture, read_data, write_data};
    struct ek_remote_operations ops = {
        .context = &fixture,
        .logs = snapshot,
        .max_image_size = 8192,
        .begin_image = begin,
        .write_image = write_image,
        .finish_image = finish,
        .abort_image = abort_image,
        .schedule_reset = reboot,
        .confirm_image = reboot,
    };
    int result = ek_remote_http(&stream, &ops);
    if (status == NULL) {
        assert(result == -1);
    } else {
        assert(result == 0);
        assert(strstr(fixture.output, status) != NULL);
    }
    assert(fixture.aborts == aborts);
}

#define REQUEST(message) .input = message, .length = sizeof(message) - 1

static void request(const char *input, const char *response)
{
    check(
        (struct fixture){
            .input = input, .length = strlen(input), .write_limit = 100, .snapshot_result = 4},
        response, 0);
}

int main(void)
{
    request("GET /v1/status HTTP/1.1\r\n\r\n", "ready\n");
    request("GET /v1/logs HTTP/1.1\r\n\r\n", "log\n");
    request("POST /v1/reboot HTTP/1.1\r\n\r\n", "202 Accepted");
    request("POST /v1/confirm HTTP/1.1\r\n\r\n", "204 No Content");
    request("GET /missing HTTP/1.1\r\n\r\n", "404");
    request("GET /v1/logs HTTP/1.1\r\nInvalid Header: value\r\n\r\n", "400");
    request("GET /v1/logs HTTP/1.1\r\nInvalid-Header\r\n\r\n", "400");
    request("GET /v1/logs HTTP/1.1\r\nExpect: other\r\n\r\n", "417");
    request("GET /v1/logs HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n", "400");
    request("GET /v1/logs HTTP/1.1\r\nContent-Length: 0\r\nContent-Length: 0\r\n\r\n", "400");
    request("GET /v1/logs HTTP/1.1\r\nContent-Length: \r\n\r\n", "400");
    request("GET /v1/logs HTTP/1.1\r\nContent-Length: +1\r\n\r\n", "400");
    request("GET /v1/logs HTTP/1.1\r\nContent-Length: 999999999999999999999999\r\n\r\n", "400");
    request("GET /v1/logs HTTP/1.1\r\nContent-Length: 1\r\n\r\nx", "400");
    request("GET /v1/logs HTTP/1.1\r\n\r\nextra", "400");
    request("PUT /v1/firmware HTTP/1.1\r\n\r\n", "411");
    request("PUT /v1/firmware HTTP/1.1\r\nContent-Length: 8193\r\n\r\n", "413");
    request("PUT /v1/firmware HTTP/1.1\r\nContent-Length: 5\r\n\r\n", "409");
    request("PUT /v1/firmware HTTP/1.1\r\ncOnTeNt-LeNgTh:\t3 \r\n\r\nyes", "202");
    request("PUT /v1/firmware HTTP/1.1\r\nExpect: 100-continue\r\nContent-Length: 1\r\n\r\nx",
            "100 Continue");

    check((struct fixture){REQUEST("GET /\0v1/logs HTTP/1.1\r\n\r\n"), .write_limit = 100}, "400",
          0);
    check((struct fixture){REQUEST("GET /v1/logs HTTP/1.1\r\n\r\n"), .write_limit = 100,
                           .snapshot_result = -1},
          "503", 0);
    check((struct fixture){REQUEST("GET /v1/status HTTP/1.1\r\n\r\n")}, NULL, 0);
    check((struct fixture){REQUEST("PUT /v1/firmware HTTP/1.1\r\nExpect: 100-continue\r\n"
                                   "Content-Length: 2\r\n\r\n")},
          NULL, 1);
    check((struct fixture){REQUEST("PUT /v1/firmware HTTP/1.1\r\nContent-Length: 9\r\n\r\nno"),
                           .write_limit = 100},
          "422", 1);
    check((struct fixture){REQUEST("PUT /v1/firmware HTTP/1.1\r\nContent-Length: 1\r\n\r\n!"),
                           .write_limit = 100},
          "422", 1);
    request("GET /incomplete", NULL);

    char large[2100];
    memset(large, 'X', sizeof(large));
    large[sizeof(large) - 1] = '\0';
    request(large, "431");
    return 0;
}
