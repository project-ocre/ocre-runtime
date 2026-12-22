/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Zephyr does not have a driver for the external RAM of the RP2350. So, start it with the code of the Raspberry Pi SDK,
 * and add it to the shared heap.
 */

#include <errno.h>

#include <zephyr/init.h>
#include <zephyr/irq.h>
#include <zephyr/logging/log.h>
#include <zephyr/multi_heap/shared_multi_heap.h>

#include <hardware/flash.h>
#include <hardware/gpio.h>
#include <hardware/psram.h>
#include <hardware/regs/addressmap.h>

LOG_MODULE_REGISTER(ocre_psram, CONFIG_OCRE_LOG_LEVEL);

/* The chip select 0 (the flash) uses the first 16 MB of the window, and the chip select 1 uses the next 16 MB */
#define PSRAM_BASE (XIP_BASE + 0x1000000)

static size_t start_psram(void)
{
	/* The flash is on the same bus. Nothing can run from it while the SDK configures the bus */
	unsigned int key = irq_lock();

	flash_devinfo_set_cs_gpio(1, CONFIG_OCRE_RP2350_PSRAM_CS_GPIO);
	gpio_set_function(CONFIG_OCRE_RP2350_PSRAM_CS_GPIO, GPIO_FUNC_XIP_CS1);

	size_t size = psram_detect_size();
	if (size) {
		/* The SDK uses this size to restore the external RAM each time that the flash is written */
		flash_devinfo_set_cs_size(1, flash_devinfo_bytes_to_size(size));

		if (psram_configure_params(PICO_DEFAULT_PSRAM_MAX_FREQ, PICO_DEFAULT_PSRAM_MAX_SELECT,
					   PICO_DEFAULT_PSRAM_MIN_DESELECT) != PICO_OK ||
		    psram_reinitialize() != PICO_OK) {
			size = 0;
		}
	}

	irq_unlock(key);

	return size;
}

static int init_psram(void)
{
	/* Without any memory the allocations fail, but without this they crash */
	shared_multi_heap_pool_init();

	size_t size = start_psram();
	if (!size) {
		LOG_ERR("External RAM not found on GPIO %d", CONFIG_OCRE_RP2350_PSRAM_CS_GPIO);
		return -ENODEV;
	}

	struct shared_multi_heap_region region = {
		.attr = SMH_REG_ATTR_EXTERNAL,
		.addr = PSRAM_BASE,
		.size = size,
	};

	int rc = shared_multi_heap_add(&region, NULL);
	if (rc) {
		LOG_ERR("Failed to add the external RAM to the shared heap: %d", rc);
		return rc;
	}

	LOG_INF("External RAM: %zu KB", size / 1024);

	return 0;
}

SYS_INIT(init_psram, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEVICE);
