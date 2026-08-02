/** @file
 * @brief Transport Group
 *
 * A request built and sent by the agent, byte by byte.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "net/handshake"

#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tapi_rpc.h"
#include "tapi_rpc_socket.h"
#include "tapi_rpc_unistd.h"
#include "tapi_sockaddr.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** How the iteration writes the request. */
typedef enum net_shape {
    NET_SHAPE_WHOLE,    /**< The request in one write */
    NET_SHAPE_DRIBBLE,  /**< One byte per write */
} net_shape;

#define NET_SHAPE_LIST \
    { "whole",   NET_SHAPE_WHOLE   }, \
    { "dribble", NET_SHAPE_DRIBBLE }

int
main(int argc, char **argv)
{
    net_shape               shape;
    rcf_rpc_server         *pco = NULL;
    struct sockaddr_storage addr;
    int                     sock = -1;
    char                    request[512];
    char                    answer[4096];
    size_t                  request_len;
    ssize_t                 received;
    size_t                  i;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(shape, NET_SHAPE_LIST);

    tsapi_evo_analysis_hint("Agent-driven request: the connection belongs to "
                            "the test, not to a client library, so the "
                            "request can be written the way no library would "
                            "write it - and the server has to cope either "
                            "way.");

    TEST_STEP("Bring up an RPC server on the agent");
    CHECK_RC(rcf_rpc_server_create(tsapi_core_ta(), "pco_handshake", &pco));

    TEST_STEP("Resolve the server under test");
    CHECK_RC(tsapi_core_sockaddr(&addr));

    TEST_STEP("Open a connection from the agent");
    sock = rpc_socket(pco, RPC_PF_INET, RPC_SOCK_STREAM, RPC_PROTO_DEF);
    rpc_connect(pco, sock, SA(&addr));

    snprintf(request, sizeof(request),
             "GET /is_logged_in HTTP/1.1\r\nHost: %s:%u\r\n"
             "Connection: close\r\n\r\n", tsapi_core_host(),
             (unsigned int)tsapi_core_port());
    request_len = strlen(request);

    switch (shape)
    {
        case NET_SHAPE_WHOLE:
            TEST_STEP("Write the request in one go");
            rpc_send(pco, sock, request, request_len, 0);
            break;

        case NET_SHAPE_DRIBBLE:
            TEST_STEP("Write the request one byte at a time");
            /*
             * A request that arrives in single-byte segments is a request
             * the server has to reassemble itself. Nothing forbids it, and
             * a client behind a bad link produces it by accident.
             */
            for (i = 0; i < request_len; i++)
                rpc_send(pco, sock, request + i, 1, 0);
            break;

        default:
            TEST_FAIL("Unknown shape value: %d", shape);
    }

    TEST_STEP("Read the answer");
    memset(answer, 0, sizeof(answer));
    received = rpc_recv(pco, sock, answer, sizeof(answer) - 1, 0);
    RING("Received %d bytes", (int)received);

    if (received <= 0)
        TEST_VERDICT("The server closed the connection without answering");

    if (strncmp(answer, "HTTP/1.1 200", strlen("HTTP/1.1 200")) != 0)
    {
        answer[64] = '\0';
        ERROR("Answer starts with: %s", answer);
        TEST_VERDICT("The server answered something other than 200");
    }

    TEST_SUCCESS;

cleanup:

    if (pco != NULL && sock >= 0)
    {
        RPC_AWAIT_ERROR(pco);
        (void)rpc_close(pco, sock);
    }
    if (pco != NULL)
        CLEANUP_CHECK_RC(rcf_rpc_server_destroy(pco));

    TEST_END;
}
