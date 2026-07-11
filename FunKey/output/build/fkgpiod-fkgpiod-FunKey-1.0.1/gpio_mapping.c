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
    Software Foundation, frith, 59 Temple Place, Suite 330, Boston, MA
    02111-1307 USA.
*/

/**
 *  @file gpio_mapping.c
 *
 *  Polls the AXP209 interrupt register bank 4 (0x4B) for the
 *  N_OE PWR_OFF bit.  When the AXP209 initiates an N_OE shutdown
 *  it sets bit 6; we have ~2 s to save game state before power is cut.
 *
 *  On N_OE PWR_OFF → if a game is running → powerdown schedule 1.
 *  Also provides the FIFO command interface.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <syslog.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <stdbool.h>
#include "gpio_axp209.h"
#include "gpio_mapping.h"
#include "mapping_list.h"
#include "parse_config.h"
#include "uinput.h"

//#define DEBUG_GPIO
#define ERROR_GPIO

#ifdef DEBUG_GPIO
    #define FK_DEBUG(...) syslog(LOG_DEBUG, __VA_ARGS__);
#else
    #define FK_DEBUG(...)
#endif

#ifdef ERROR_GPIO
    #define FK_ERROR(...) syslog(LOG_ERR, __VA_ARGS__);
#else
    #define FK_ERROR(...)
#endif

#define FIFO_FILE       "/tmp/fkgpiod.fifo"

static int fd_fifo;          /* FIFO fd */
static int axp_ok;           /* non-zero if AXP209 init succeeded */
static bool noe_busy;        /* re-entry guard */


/* Check whether a game (instant‑play‑aware) is currently running
 * by reading the PID tracked by the `pid` helper. */
static bool game_is_running(void)
{
    FILE *fp;
    char buf[32];

    fp = popen("pid print 2>/dev/null", "r");
    if (!fp)
        return false;

    if (fgets(buf, sizeof(buf), fp) == NULL) {
        pclose(fp);
        return false;
    }
    pclose(fp);

    return atoi(buf) > 0;
}


bool init_gpio_mapping(const char *config_filename,
    mapping_list_t *mapping_list)
{
    init_mapping_list(mapping_list);
    parse_config_file(config_filename, mapping_list, &(uint32_t){0});

    /* Initialise AXP209 for N_OE shutdown delay */
    if (axp209_init() == false) {
        FK_ERROR("AXP209 init failed\n");
        return false;
    }
    axp_ok = 1;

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
    if (axp_ok)
        axp209_deinit();
    close(fd_fifo);
}


void handle_gpio_mapping(mapping_list_t *list)
{
    int result;
    fd_set read_fds;
    (void)list;

    FD_ZERO(&read_fds);
    FD_SET(fd_fifo, &read_fds);

    {
        struct timeval tv = {0, 30 * 1000};
        result = select(fd_fifo + 1, &read_fds, NULL, NULL, &tv);
    }

    if (result < 0) {
        FK_ERROR("select: %s\n", strerror(errno));
        return;
    }

    /* ---- N_OE detection via AXP209 bank 4 status register ---- */
    if (axp_ok && !noe_busy) {
        int status = axp209_read_interrupt_bank_4();
        if (status > 0 && (status & AXP209_INTERRUPT_N_OE_PWR_OFF)) {
            FK_ERROR("N_OE PWR_OFF detected (status=0x%02X)\n", status);

            noe_busy = true;

            if (game_is_running()) {
                FK_ERROR("Game running — saving state\n");
                system("powerdown schedule 1");
            } else {
                FK_ERROR("No game — shutting down directly\n");
                system("powerdown now");
            }
        }
    }

    /* ---- FIFO ---- */
    if (FD_ISSET(fd_fifo, &read_fds)) {
        char fifo_buffer[256];
        size_t total = 0;
        ssize_t n;

        while (true) {
            n = read(fd_fifo, &fifo_buffer[total], sizeof(fifo_buffer) - 1);
            if (n > 0) {
                total += (size_t)n;
            } else if (errno == EWOULDBLOCK) {
                char *next;
                if (strtok_r(fifo_buffer, "\r\n", &next) != NULL) {
                    uint32_t dummy = 0;
                    parse_config_line(fifo_buffer, list, &dummy);
                    total -= next - fifo_buffer;
                    if (total != 0)
                        memmove(fifo_buffer, next, total);
                }
                break;
            } else {
                break;
            }
        }
    }
}
