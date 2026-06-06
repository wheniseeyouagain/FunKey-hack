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
 *  This file contains the GPIO mapping functions
 *
 *  NOTE: This version reads SoC GPIOs directly via sysfs (no PCAL6416A I2C
 *  expander). The kernel driver (gpio-keys-polled) handles basic key events;
 *  this daemon provides FN combo-key mappings and command execution.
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
#include <sys/types.h>
#include <sys/stat.h>
#include "gpio_utils.h"
#include "gpio_mapping.h"
#include "mapping_list.h"
#include "parse_config.h"
#include "uinput.h"

//#define DEBUG_GPIO
//#define DEBUG_PERIODIC_CHECK
#define ERROR_GPIO

#ifdef DEBUG_GPIO
    #define FK_DEBUG(...) syslog(LOG_DEBUG, __VA_ARGS__);
#else
    #define FK_DEBUG(...)
#endif

#ifdef DEBUG_PERIODIC_CHECK
    #define FK_PERIODIC(...) syslog(LOG_DEBUG, __VA_ARGS__);
#else
    #define FK_PERIODIC(...)
#endif

#ifdef ERROR_GPIO
    #define FK_ERROR(...) syslog(LOG_ERR, __VA_ARGS__);
#else
    #define FK_ERROR(...)
#endif

#define FIFO_FILE               "/tmp/fkgpiod.fifo"

/* Poll interval in microseconds (30ms) */
#define POLL_INTERVAL_US        (30 * 1000)

/*
 * SoC GPIO sysfs numbering — matches the DTS gpios = <&pio bank pin>.
 *   Allwinner V3s PIO:  bank × 32 + pin
 *   PA=0..31, PB=32..63, PC=64..95, PD=96..127,
 *   PE=128..159, PF=160..191, PG=192..223
 */
#define GPIO_PIN(bank, pin)  (bank##_BASE + (pin))
#define PA_BASE   0
#define PB_BASE  32
#define PC_BASE  64
#define PD_BASE  96
#define PE_BASE 128
#define PF_BASE 160
#define PG_BASE 192

/*
 * Mapping from button_t enum to SoC GPIO sysfs number.
 * -1 means the button has no dedicated SoC GPIO.
 */
static const int button_soc_gpio[] = {
    [GPIO_MENU]  = GPIO_PIN(PE, 20), 
    [GPIO_A]     = GPIO_PIN(PF, 6),
    [GPIO_B]     = GPIO_PIN(PE, 21),  
    [GPIO_UP]    = GPIO_PIN(PE, 22),
    [GPIO_LEFT]  = GPIO_PIN(PE, 23),
    [GPIO_RIGHT] = GPIO_PIN(PE, 24),    
    [GPIO_DOWN]  = GPIO_PIN(PG, 0), 
    [GPIO_FN]    = GPIO_PIN(PG, 1),    // SELECT / FN modifier   
    [GPIO_START] = GPIO_PIN(PG, 2), 
    [GPIO_L]     = GPIO_PIN(PB, 0),    
    [GPIO_R]     = GPIO_PIN(PB, 1), 
    [GPIO_NU1]   = -1,                 // unused
    [GPIO_NU2]   = -1,                 // unused
    [GPIO_NU3]   = -1,                 // unused
    [GPIO_X]     = -1,                 // X btn — not directly mapped
    [GPIO_Y]     = -1,                 // Y btn — not directly mapped
};

/* Cached sysfs value file descriptors per GPIO (one per button_t slot) */
static int gpio_value_fd[GPIO_LAST];

/* FIFO pseudo-file descriptor */
static int fd_fifo;

/* Mask of monitored GPIOs */
static uint32_t monitored_gpio_mask;

/* Mask of current GPIOs */
static uint32_t current_gpio_mask;

/* Total bytes read from the FIFO */
static size_t total_bytes = 0;

/* FIFO buffer */
char fifo_buffer[256];


/* Open the sysfs value fd for one SoC GPIO and cache it. */
static int open_soc_gpio_value(unsigned int gpio_num)
{
    char buf[64];
    int fd;

    snprintf(buf, sizeof(buf), "/sys/class/gpio/gpio%u/value", gpio_num);
    fd = open(buf, O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        FK_ERROR("Cannot open %s: %s\n", buf, strerror(errno));
    }
    return fd;
}


/* Read all SoC GPIOs via sysfs and build the 16-bit GPIO mask */
static uint32_t read_soc_gpio_mask(void)
{
    uint32_t mask = 0;
    char ch;
    int btn;

    for (btn = 0; btn < GPIO_LAST; btn++) {
        int gpio = button_soc_gpio[btn];
        if (gpio < 0) {
            /* No SoC GPIO mapped for this button slot */
            continue;
        }
        if (gpio_value_fd[btn] < 0) {
            continue;
        }
        /* Rewind and read the value */
        lseek(gpio_value_fd[btn], 0, SEEK_SET);
        if (read(gpio_value_fd[btn], &ch, 1) != 1) {
            continue;
        }
        /* Buttons are active-low; 0 = pressed */
        if (ch == '0') {
            mask |= (1u << btn);
        }
    }

    return mask;
}


/* Search for the GPIO mask into the mapping and apply the required actions */
static void apply_mapping(mapping_list_t *list, uint32_t gpio_mask)
{
    mapping_t *mapping;

    /* Search the whole mapping sorted by decreasing simultaneous GPIO number
     * The whole mapping must be checked, as several GPIO combinations may be
     * active at the same time, and no longer matching combinations must be
     * deactivated
     */
    for (mapping = first_mapping(list); !last_mapping(list, mapping);
        mapping = next_mapping(mapping)) {
        if ((mapping->gpio_mask & gpio_mask) == mapping->gpio_mask)  {

            /* If the current GPIO mask contains the mapping GPIO mask */
            FK_DEBUG("Found matching mapping:\n");
#ifdef DEBUG_GPIO
            dump_mapping(mapping);
#endif // DEBUG_GPIO
            if (mapping->activated == false) {

                /* Activate mapping */
                mapping->activated = true;
                if (mapping->type == MAPPING_KEY) {

                    /* Send the key down event */
                    FK_DEBUG("\t--> Key press %d\n", mapping->value.keycode);
                    sendKey(mapping->value.keycode, 1);
                } else if (mapping->type == MAPPING_COMMAND) {

                    /* Execute the corresponding Shell command */
                    FK_DEBUG("\t--> Execute Shell command \"%s\"\n",
                    mapping->value.command);
                    system(mapping->value.command);
                }
            }

            /* Subtract the matching GPIOs from
             * the current GPIO mask and activate it
             */
            gpio_mask ^= mapping->gpio_mask;
        } else if (mapping->activated) {

            /* Non-matching activated mapping, deactivate it */
            FK_DEBUG("Found activated mapping:\n");
#ifdef DEBUG_GPIO
            dump_mapping(mapping);
#endif // DEBUG_GPIO
            mapping->activated = false;
            if (mapping->type == MAPPING_KEY) {

                /* Send the key up event */
                FK_DEBUG("\t--> Key release %d\n", mapping->value.keycode);
                sendKey(mapping->value.keycode, 0);
            }
        }
    }
}


/* Attempt to export + set direction for a single SoC GPIO (best-effort) */
static void init_soc_gpio(unsigned int gpio_num, int *out_fd)
{
    if (gpio_export(gpio_num) < 0) {
        FK_DEBUG("gpio_export(%u) failed (may already be claimed)\n", gpio_num);
    }
    if (gpio_set_dir(gpio_num, "in") < 0) {
        FK_DEBUG("gpio_set_dir(%u, in) failed\n", gpio_num);
    }
    *out_fd = open_soc_gpio_value(gpio_num);
}


/* Initialize the GPIO mapping */
bool init_gpio_mapping(const char *config_filename,
    mapping_list_t *mapping_list)
{
    int btn;

    init_mapping_list(mapping_list);

    /* Read the configuration file to get all valid GPIO mappings */
    if (parse_config_file(config_filename, mapping_list, &monitored_gpio_mask) ==
        false) {
        return false;
    }
#ifdef DEBUG_GPIO
    printf("\nGPIO Map:\n=========\n");
    dump_mapping_list(mapping_list);
#endif // DEBUG_GPIO

    /* Clear the current GPIO mask */
    current_gpio_mask = 0;

    /* Initialize all SoC GPIO value descriptors to invalid */
    for (btn = 0; btn < GPIO_LAST; btn++) {
        gpio_value_fd[btn] = -1;
    }

    /* Export & open SoC GPIOs for direct reading */
    for (btn = 0; btn < GPIO_LAST; btn++) {
        int gpio = button_soc_gpio[btn];
        if (gpio < 0) {
            continue;
        }
        init_soc_gpio((unsigned int)gpio, &gpio_value_fd[btn]);
    }

    /* Create the FIFO pseudo-file if it does not exist */
    FK_DEBUG("Create the FIFO pseudo-file if it does not exist\n");
    if (mkfifo(FIFO_FILE, O_RDWR | 0640) < 0 && errno != EEXIST) {
        FK_ERROR("Cannot create the \"%s\" FIFO: %s\n", FIFO_FILE,
            strerror(errno));
        return false;
    }

    /* Open the FIFO pseudo-file */
    FK_DEBUG("Open the FIFO pseudo-file\n");
    fd_fifo = open(FIFO_FILE, O_RDWR | O_NONBLOCK);
    if (fd_fifo < 0) {
        FK_ERROR("Cannot open the \"%s\" FIFO: %s\n", FIFO_FILE,
            strerror(errno));
        return false;
    }

    /* Clear buffer */
    total_bytes = 0;
    return true;
}


/* Deinitialize the GPIO mapping */
void deinit_gpio_mapping(void)
{
    int btn;

    /* Close all SoC GPIO value descriptors */
    for (btn = 0; btn < GPIO_LAST; btn++) {
        if (gpio_value_fd[btn] >= 0) {
            close(gpio_value_fd[btn]);
        }
    }

    /* Close the FIFO pseudo-file */
    FK_DEBUG("Close the FIFO pseudo-file \n");
    close(fd_fifo);
}


/* Handle the GPIO mapping (poll SoC GPIOs) */
void handle_gpio_mapping(mapping_list_t *list)
{
    int result, max_fd;
    ssize_t read_bytes;
    fd_set read_fds;
    uint32_t previous_gpio_mask;
    char *next_line;

    /* Remember the previous mask */
    previous_gpio_mask = current_gpio_mask;

    /* Listen to FIFO read availability */
    FD_ZERO(&read_fds);
    FD_SET(fd_fifo, &read_fds);

    /* Compute the maximum file descriptor number */
    max_fd = fd_fifo;

    /* Poll with short timeout — this sets the button scan rate */
    {
        struct timeval timeout = {0, POLL_INTERVAL_US};
        result = select(max_fd + 1, &read_fds, NULL, NULL, &timeout);
    }

    if (result < 0) {
        /* Error case */
        FK_ERROR("select: %s\n", strerror(errno));
        return;
    }

    /* Check if we received something from the FIFO */
    if (FD_ISSET(fd_fifo, &read_fds)) {
        while (true) {
            read_bytes = read(fd_fifo, &fifo_buffer[total_bytes],
                sizeof(fifo_buffer) - 1);
            if (read_bytes > 0) {
                total_bytes += (size_t) read_bytes;
            } else if (errno == EWOULDBLOCK) {

                /* Done reading */
                FK_DEBUG("Read %d bytes from FIFO: \"%.*s\"\n",
                    (int) total_bytes, (int) total_bytes, fifo_buffer);
                if (strtok_r(fifo_buffer, "\r\n", &next_line) != NULL) {
                    FK_DEBUG("Parse line \"%s\"\n", fifo_buffer);
                    if (parse_config_line(fifo_buffer, list,
                        &monitored_gpio_mask) == false) {
                        FK_ERROR("Error while parsing line \"%s\"\n",
                            fifo_buffer);
                    }
                    total_bytes -= next_line - fifo_buffer;
                    if (total_bytes != 0) {
                        memmove(fifo_buffer, next_line, total_bytes);
                    }
                }
                break;
            } else {
                FK_ERROR("Cannot read from FIFO: %s\n", strerror(errno));
                return;
            }
        }
    }

    /* Read the current SoC GPIO states */
    current_gpio_mask = read_soc_gpio_mask();
    current_gpio_mask &= monitored_gpio_mask;

    /* Apply the mapping for the current gpio mask */
    apply_mapping(list, current_gpio_mask);
    return;
}
