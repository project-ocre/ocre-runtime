/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The LED and the button of the board as pins, with the same names as in Zephyr: /dev/led0 and /dev/sw0. So the same
 * command works on both systems. 1 means that the LED is on, or that the button is pressed.
 *
 * In the simulator and in QEMU, there is no LED and no button. There, sw0 is connected to led0.
 *
 * On the boards, the pins of the headers that nothing else uses are /dev/gpioN, where N is the number of the pin.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <nuttx/config.h>
#include <nuttx/board.h>
#include <nuttx/fs/fs.h>
#include <nuttx/ioexpander/gpio.h>
#include <nuttx/wqueue.h>

#if defined(CONFIG_ARCH_BOARD_PIMORONI_PICO_PLUS_2_W)
#include <nuttx/wireless/ieee80211/bcmf_gpio.h>
#include <nuttx/wireless/ieee80211/bcmf_gspi.h>
#endif

#include "pins.h"

/* The button. Without a debounced level from the board, it is connected to the LED. */

struct button {
	struct gpio_dev_s dev; /* Has to be the first one */
	volatile pin_interrupt_t callback;
	bool enabled;
	bool level;
#ifdef CONFIG_ARCH_IRQBUTTONS
	struct work_s work;
#endif
};

static struct button button;

/* Not called by an interrupt */
static void button_changed(bool level)
{
	if (level == button.level) {
		return;
	}

	button.level = level;

	const bool wanted = button.dev.gp_pintype == GPIO_INTERRUPT_BOTH_PIN ||
			    button.dev.gp_pintype == (level ? GPIO_INTERRUPT_RISING_PIN : GPIO_INTERRUPT_FALLING_PIN);

	/* Another thread can remove it at any time */

	const pin_interrupt_t callback = button.callback;

	if (button.enabled && callback && wanted) {
		callback(&button.dev, 0);
	}
}

#ifdef CONFIG_ARCH_IRQBUTTONS

static void read_button(void *arg)
{
	button_changed(board_buttons() & 1);
}

/* Reading the level can take some milliseconds, because the contacts bounce */
static int button_interrupt(int irq, void *context, void *arg)
{
	return work_queue(LPWORK, &button.work, read_button, NULL, 0);
}

static int start_button(void)
{
	board_button_initialize();

	int rc = board_button_irq(0, button_interrupt, NULL);

	/* Get the first level after this and not now, because the resistor needs a moment to pull the pin up */

	return rc < 0 ? rc : button_interrupt(0, NULL, NULL);
}

static int button_read(struct gpio_dev_s *dev, bool *value)
{
	*value = board_buttons() & 1;

	return 0;
}

#else

static int start_button(void)
{
	return 0;
}

static int button_read(struct gpio_dev_s *dev, bool *value)
{
	*value = button.level;

	return 0;
}

#endif

static int button_attach(struct gpio_dev_s *dev, pin_interrupt_t callback)
{
	button.callback = callback;

	return 0;
}

static int button_enable(struct gpio_dev_s *dev, bool enable)
{
	button.enabled = enable;

	return 0;
}

static int button_set_type(struct gpio_dev_s *dev, enum gpio_pintype_e type)
{
	if (type != GPIO_INTERRUPT_RISING_PIN && type != GPIO_INTERRUPT_FALLING_PIN &&
	    type != GPIO_INTERRUPT_BOTH_PIN) {
		return -ENOTSUP;
	}

	button.dev.gp_pintype = type;

	return 0;
}

static const struct gpio_operations_s button_operations = {
	.go_read = button_read,
	.go_attach = button_attach,
	.go_enable = button_enable,
	.go_setpintype = button_set_type,
};

/* The LED */

#if defined(CONFIG_ARCH_BOARD_PIMORONI_PICO_PLUS_2_W)

/* It is on a pin of the Wi-Fi chip */

extern gspi_dev_t *g_cyw43439;

static int start_led(void)
{
	return g_cyw43439 ? 0 : -ENODEV;
}

static int led_write(struct gpio_dev_s *dev, bool value)
{
	bool level;

	/* The first time, this starts the chip, which takes a moment. Do it now, and not when the container already
	 * runs. NuttX itself only starts it for a 1.
	 */

	int rc = value ? 0 : bcmf_get_gpio(g_cyw43439->priv, 0, &level);

	return rc ? rc : bcmf_set_gpio(g_cyw43439->priv, 0, value);
}

static int led_read(struct gpio_dev_s *dev, bool *value)
{
	return bcmf_get_gpio(g_cyw43439->priv, 0, value);
}

#elif defined(CONFIG_WS2812)

/* It can have any color. Here, it is white, and not very bright. */

#define BRIGHTNESS 16

static struct file led_file;
static bool led_level;

static int led_write(struct gpio_dev_s *dev, bool value)
{
	const uint8_t level = value ? BRIGHTNESS : 0;
	const uint8_t colors[4] = {level, level, level, 0};

	/* It is always the first LED */

	off_t position = file_seek(&led_file, 0, SEEK_SET);
	ssize_t size = position < 0 ? position : file_write(&led_file, colors, sizeof(colors));
	if (size < 0) {
		return (int)size;
	}

	led_level = value;

	return 0;
}

static int led_read(struct gpio_dev_s *dev, bool *value)
{
	*value = led_level;

	return 0;
}

static int start_led(void)
{
	/* Not a file descriptor, because this is used by other programs */

	int rc = file_open(&led_file, "/dev/leds0", O_RDWR);

	return rc < 0 ? rc : led_write(NULL, false);
}

#else

static bool led_level;

static int start_led(void)
{
	return 0;
}

static int led_write(struct gpio_dev_s *dev, bool value)
{
	led_level = value;
	button_changed(value);

	return 0;
}

static int led_read(struct gpio_dev_s *dev, bool *value)
{
	*value = led_level;

	return 0;
}

#endif

static const struct gpio_operations_s led_operations = {
	.go_read = led_read,
	.go_write = led_write,
};

static struct gpio_dev_s led = {
	.gp_pintype = GPIO_OUTPUT_PIN,
	.gp_ops = &led_operations,
};

/* The other pins of the board */

#if defined(CONFIG_RP23XX_IOEXPANDER)

struct ioexpander_dev_s *rp23xx_ioexpander_initialize(void);

#define initialize_pins rp23xx_ioexpander_initialize

/* Without the console (0 and 1), the Wi-Fi chip (23, 24, 25 and 29), the button (45) and the PSRAM (47) */

static const uint8_t free_pins[] = {2,	3,  4,	5,  6,	7,  8,	9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
				    22, 26, 27, 28, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 46};

#elif defined(CONFIG_ESP32S3_IOEXPANDER)

struct ioexpander_dev_s *esp32s3_ioexpander_initialize(void);

#define initialize_pins esp32s3_ioexpander_initialize

#ifdef CONFIG_ESP32S3_DEVKITC_1_V10
#define NOT_THE_LED 38
#else
#define NOT_THE_LED 48
#endif

/* Without the button (0), USB (19 and 20), the flash and the PSRAM (26 to 37), and the console (43 and 44) */

static const uint8_t free_pins[] = {1,	2,  3,	4,  5,	6,  7,	8,  9,	10, 11, 12, 13,		14,
				    15, 16, 17, 18, 21, 39, 40, 41, 42, 45, 46, 47, NOT_THE_LED};

#endif

#ifdef initialize_pins
static int register_free_pins(void)
{
	struct ioexpander_dev_s *pins = initialize_pins();
	int rc = pins ? 0 : -ENOMEM;

	for (size_t i = 0; i < sizeof(free_pins) && !rc; i++) {
		char path[16];

		/* NuttX has some examples with these names, which are other pins */

		snprintf(path, sizeof(path), "/dev/gpio%d", free_pins[i]);
		unregister_driver(path);
		rc = gpio_lower_half(pins, free_pins[i], GPIO_INPUT_PIN, free_pins[i]);
	}

	return rc;
}
#endif

static void show_error(const char *name, int rc)
{
	if (rc < 0) {
		printf("Failed to register the pin '%s': %s\n", name, strerror(-rc));
	}
}

void ocre_firmware_register_pins(void)
{
	int rc = start_led();

	show_error("led0", rc < 0 ? rc : gpio_pin_register_byname(&led, "led0"));

	button.dev.gp_pintype = GPIO_INTERRUPT_BOTH_PIN;
	button.dev.gp_ops = &button_operations;
	rc = start_button();
	show_error("sw0", rc < 0 ? rc : gpio_pin_register_byname(&button.dev, "sw0"));

#ifdef initialize_pins
	show_error("gpio", register_free_pins());
#endif
}
