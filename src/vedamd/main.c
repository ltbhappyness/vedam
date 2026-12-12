/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "api/vi/vedam.h"

#include "platform/process.h"

#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop;

/**
 * @brief Record a stop request from a signal.
 *
 * @param[in] sig Signal number
 */
static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

/**
 * @brief Print the command line and return @p code.
 *
 * @param[in] code Process status
 * @return @p code
 */
static int usage(int code)
{
    fprintf(stderr, "usage: vedamd [-f] [--init <file>]\n");
    return code;
}

/**
 * @brief Run the vedamd process.
 *
 * @param[in] argc Argument count
 * @param[in] argv Argument vector
 * @return Process status.
 */
int main(int argc, char **argv)
{
    static const struct option opts[] = {
        {"init", required_argument, NULL, 1},
        {"foreground", no_argument, NULL, 'f'},
        {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0},
    };
    const char *init_yaml = NULL;
    int foreground = 0;
    int started;
    int opt;
    v_status_t rc;

    while ((opt = getopt_long(argc, argv, "fh", opts, NULL)) != -1) {
        switch (opt) {
        case 'f':
            foreground = 1;
            break;
        case 'h':
            return usage(0);
        case 1:
            init_yaml = optarg;
            break;
        default:
            return usage(1);
        }
    }
    if (optind < argc) {
        return usage(1);
    }

    started = vplatform_daemonize(foreground);
    if (started != 0) {
        perror("daemon");
        return 1;
    }

    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    rc = vedam_init(init_yaml);
    if (rc != V_STATUS_SUCCESS) {
        fprintf(stderr, "vedam_init failed: %d\n", (int)rc);
        return 1;
    }

    while (!g_stop) {
        pause();
    }

    vedam_deinit();
    return 0;
}
