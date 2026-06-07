/*
    Copyright (C) 2020-2021 Vincent Buso <vincent.buso@funkey-project.com>
    Copyright (C) 2021 Michel Stempin <michel.stempin@funkey-project.com>

    This file is part of the FunKey S GPIO keyboard daemon.

    This is free software; you can redistribute it and/or
    modify it under the terms of the GNU Lesser General Public
    License as published by the Free Software Foundation; either
    version 2.1 of the License, or (at your option) any later version.

    The software is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
    Lesser General Public License for more details.

    You should have received a copy of the GNU Lesser General Public
    License along with the GNU C Library; if not, write to the Free
    Software Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA
    02111-1307 USA.
*/

/**
 *  @file gpio_mapping.c
 *
 *  Minimal stub: all buttons are handled by the kernel's gpio-keys-polled
 *  driver.  This daemon only provides the FIFO command interface
 *  (/tmp/fkgpiod.fifo) for runtime configuration.
 *
 *  No GPIO, no AXP209 PMIC, no evdev, no FN combos.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <syslog.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <stdbool.h>
#include "gpio_mapping.h"
#include "mapping_list.h"
#include "parse_config.h"
#include "uinput.h"

#define ERROR_GPIO
#ifdef ERROR_GPIO
    #define FK_ERROR(...) syslog(LOG_ERR, __VA_ARGS__);
#else
    #define FK_ERROR(...)
#endif

#define FIFO_FILE   "/tmp/fkgpiod.fifo"

static int fd_fifo;


bool init_gpio_mapping(const char *config_filename,
    mapping_list_t *mapping_list)
{
    init_mapping_list(mapping_list);
    parse_config_file(config_filename, mapping_list, &(uint32_t){0});

    /* Create FIFO */
    if (mkfifo(FIFO_FILE, O_RDWR | 0640) < 0 && errno != EEXIST) {
        FK_ERROR("Cannot create FIFO \"%s\": %s\n", FIFO_FILE,
            strerror(errno));
        return false;
    }
    fd_fifo = open(FIFO_FILE, O_RDWR | O_NONBLOCK);
    if (fd_fifo < 0) {
        FK_ERROR("Cannot open FIFO \"%s\": %s\n", FIFO_FILE,
            strerror(errno));
        return false;
    }
    return true;
}


void deinit_gpio_mapping(void)
{
    close(fd_fifo);
}


void handle_gpio_mapping(mapping_list_t *list)
{
    fd_set read_fds;
    int result;
    char buf[256];
    size_t total = 0;
    ssize_t n;

    FD_ZERO(&read_fds);
    FD_SET(fd_fifo, &read_fds);

    result = select(fd_fifo + 1, &read_fds, NULL, NULL, NULL);

    if (result < 0) {
        FK_ERROR("select: %s\n", strerror(errno));
        return;
    }

    if (!FD_ISSET(fd_fifo, &read_fds))
        return;

    while (true) {
        n = read(fd_fifo, &buf[total], sizeof(buf) - 1);
        if (n > 0) {
            total += (size_t)n;
        } else if (errno == EWOULDBLOCK) {
            char *next;
            if (strtok_r(buf, "\r\n", &next) != NULL) {
                uint32_t dummy = 0;
                parse_config_line(buf, list, &dummy);
                total -= next - buf;
                if (total != 0)
                    memmove(buf, next, total);
            }
            break;
        } else {
            break;
        }
    }
}
