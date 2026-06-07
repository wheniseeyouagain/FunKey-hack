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
#include "gpio_axp209.h"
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

/* Short Power Enable Key (PEK) duration in microseconds */
#define SHORT_PEK_PRESS_DURATION_US             (200 * 1000)

/* AXP209 I2C PMIC interrupt pin */
#define GPIO_PIN_AXP209_INTERRUPT               ((('B' - '@') << 4) + 5) // PB5

/* Pseudo-bitmask for the short PEK key press */
#define SHORT_PEK_PRESS_GPIO_MASK               (1 << 5)

/* Shell command for shutdown upon receiving long PEK */
#define SHELL_COMMAND_SHUTDOWN                  "powerdown schedule 0.1"

/*
 * SoC GPIO numbers for the Allwinner V3s (kernel 4.14 pin numbering):
 *   PA=0-31, PB=32-63, PC=64-95, PD=96-127,
 *   PE=128-159, PF=160-191, PG=192-223
 *
 * Mapping from button_t enum to SoC GPIO sysfs number.
 * -1 means the button has no dedicated SoC GPIO (X, Y not in current DTS).
 */
static const int button_soc_gpio[] = {
    [GPIO_RIGHT] = 194,  // PG2
    [GPIO_DOWN]  = 195,  // PG3
    [GPIO_L]     = 32,   // PB0
    [GPIO_UP]    = 192,  // PG0
    [GPIO_LEFT]  = 193,  // PG1
    [GPIO_MENU]  = 148,  // PE20
    [GPIO_START] = 197,  // PG5
    [GPIO_FN]    = 196,  // PG4  (SELECT / FN modifier)
    [GPIO_NU1]   = -1,   // unused
    [GPIO_NU2]   = -1,   // unused
    [GPIO_NU3]   = -1,   // unused
    [GPIO_X]     = -1,   // X btn — not directly mapped in current DTS
    [GPIO_A]     = 166,  // PF6
    [GPIO_Y]     = -1,   // Y btn — not directly mapped in current DTS
    [GPIO_B]     = 150,  // PE22
    [GPIO_R]     = 33,   // PB1
};

/* Cached sysfs value file descriptors per GPIO (one per button_t slot) */
static int gpio_value_fd[GPIO_LAST];

/* AXP209 I2C PMIC pseudo-file descriptor */
static int fd_axp209;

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


/* Initialize the GPIO interrupt for the AXP209 PMIC chip */
static bool init_gpio_interrupt(int gpio, int *fd, const char *edge)
{
    FK_DEBUG("Initializing interrupt for GPIO P%c%d (%d)\n",
        (gpio / 16) + '@', gpio % 16, gpio);
    if (gpio_export(gpio) < 0) {
        return false;
    }

    /* Initializing the GPIO interrupt */
    if (*edge) {
        if (gpio_set_edge(gpio, edge) < 0) {
            return false;
        }
    }

    /* Open the GPIO pseudo-file */
    *fd = gpio_fd_open(gpio, O_RDONLY);
    FK_DEBUG("GPIO fd is: %d\n", *fd);
    if (*fd < 0) {
        return false;
    }
    return true;
}


/* Deinitialize the GPIO interrupt for the AXP209 PMIC chip */
static void deinit_gpio_interrupt(int fd)
{
    FK_DEBUG("DeInitializing interrupt for GPIO fd %d\n", fd);

    /* Close the GPIO pseudo-file */
    gpio_fd_close(fd);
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

    /* Initialize the AXP209 PMIC */
    if (axp209_init() == false) {
        return false;
    }

    /* Initialize the GPIO interrupt for the AXP209 chip */
    FK_DEBUG("Initialize interrupt for GPIO_PIN_AXP209_INTERRUPT\n");
    init_gpio_interrupt(GPIO_PIN_AXP209_INTERRUPT, &fd_axp209, "");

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

    /* Deinitialize the GPIO interrupt for the AXP209 PMIC chip */
    FK_DEBUG("DeInitiating interrupt for GPIO_PIN_AXP209_INTERRUPT\n");
    deinit_gpio_interrupt(fd_axp209);

    /* Deinitialize the AXP209 PMIC chip */
    axp209_deinit();

    /* Close the FIFO pseudo-file */
    FK_DEBUG("Close the FIFO pseudo-file \n");
    close(fd_fifo);
}


/* Handle the GPIO mapping (poll SoC GPIOs, respond to AXP209 interrupts) */
void handle_gpio_mapping(mapping_list_t *list)
{
    int result, max_fd;
    ssize_t read_bytes;
    fd_set read_fds, except_fds;
    uint32_t previous_gpio_mask;
    bool axp209_interrupt = false;
    char *next_line;

    /* Remember the previous mask */
    previous_gpio_mask = current_gpio_mask;

    /* Listen to FIFO read availability */
    FD_ZERO(&read_fds);
    FD_SET(fd_fifo, &read_fds);

    /* Listen to AXP209 interrupt */
    FD_ZERO(&except_fds);
    FD_SET(fd_axp209, &except_fds);

    /* Compute the maximum file descriptor number */
    max_fd = (fd_fifo > fd_axp209) ? fd_fifo : fd_axp209;

    /* Poll with short timeout — this sets the button scan rate */
    {
        struct timeval timeout = {0, POLL_INTERVAL_US};
        result = select(max_fd + 1, &read_fds, NULL, &except_fds, &timeout);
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

    /* Check if an interrupt arrived on the AXP209 line (PB5) */
    {
        int fd;
        char buffer[2];

        for (fd = 0; fd <= max_fd; fd++) {
            if (FD_ISSET(fd, &except_fds)) {
                lseek(fd, 0, SEEK_SET);
                if (read(fd, &buffer, 2) != 2) {
                    FK_ERROR("read: %s\n", strerror(errno));
                    break;
                }
                if (fd == fd_axp209) {
                    FK_DEBUG("Found interrupt generated by AXP209\r\n");
                    axp209_interrupt = true;
                }
            }
        }
    }

    /* Process the AXP209 interrupts, if any */
    if (axp209_interrupt) {
        int val_int_bank_3;
        mapping_t *mapping;

        FK_DEBUG("Processing AXP209 interrupt\n");
        val_int_bank_3 = axp209_read_interrupt_bank_3();
        if (val_int_bank_3 < 0) {
            FK_DEBUG("Could not read AXP209 by I2C\n");
            return;
        }

        /* Process the Power Enable Key (PEK) short keypress */
        if (val_int_bank_3 & AXP209_INTERRUPT_PEK_SHORT_PRESS) {
            FK_DEBUG("AXP209 short PEK key press detected\n");
            mapping = find_mapping(list, SHORT_PEK_PRESS_GPIO_MASK);
            if (mapping != NULL) {
                FK_DEBUG("Found matching mapping:\n");
#ifdef DEBUG_GPIO
                dump_mapping(mapping);
#endif // DEBUG_GPIO
                if (mapping->type == MAPPING_KEY) {
                    FK_DEBUG("\t--> Key press and release %d\n",
                        mapping->value.keycode);
                    sendKey(mapping->value.keycode, 1);
                    usleep(SHORT_PEK_PRESS_DURATION_US);
                    sendKey(mapping->value.keycode, 0);
                } else if (mapping->type == MAPPING_COMMAND) {
                    FK_DEBUG("\t--> Execute Shell command \"%s\"\n",
                        mapping->value.command);
                    system(mapping->value.command);
                }
            }
        }

        /* Process the Power Enable Key (PEK) long keypress */
        if (val_int_bank_3 & AXP209_INTERRUPT_PEK_LONG_PRESS) {
            FK_DEBUG("AXP209 long PEK key press detected\n");
            FK_DEBUG("\t--> Execute Shell command \"%s\"\n",
                SHELL_COMMAND_SHUTDOWN);
            system(SHELL_COMMAND_SHUTDOWN);
        }
    }

    /* Read the current SoC GPIO states */
    current_gpio_mask = read_soc_gpio_mask();
    current_gpio_mask &= monitored_gpio_mask;

    /* Apply the mapping for the current gpio mask */
    apply_mapping(list, current_gpio_mask);
    return;
}
