/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef TEST_PINS_H
#define TEST_PINS_H

/*
 * The pins that the suite of the virtual files controls. They are the pins of the port GPIO_PORT, and:
 *
 * - LOW_LED_PIN has the name led1. It is an output, and the LED is on when the pin is low.
 * - BUTTON_PIN has the name sw0. It is active when it is low, and has a resistor that pulls it up.
 *
 * On Zephyr, they are the ones of the driver gpio_emul, and boards/native_sim_64.overlay says this. On NuttX, this file
 * has its own ones, because the levels of the simulated ones of NuttX cannot be changed.
 */

#define GPIO_PORT   "gpio0"
#define BUTTON_PIN  5
#define LOW_LED_PIN 6

#ifdef __ZEPHYR__

#include <zephyr/drivers/gpio/gpio_emul.h>

/* Another name of the pin 0 */
#define PIN_0_NAME  "led0"

/* This exists, but it is something else */
#define NO_PIN_NAME "sw1"

#define PINS	    DEVICE_DT_GET(DT_NODELABEL(gpio0))

static int create_pins(void)
{
	/* The devicetree has them */

	return 0;
}

static void set_input(int pin, int level)
{
	TEST_ASSERT_EQUAL_INT(0, gpio_emul_input_set(PINS, pin, level));
}

static int get_output(int pin)
{
	return gpio_emul_output_get(PINS, pin);
}

/* A number that is different if the pin is used in another way */
static unsigned int get_pin_setup(int pin)
{
	gpio_flags_t flags = 0;

	TEST_ASSERT_EQUAL_INT(0, gpio_emul_flags_get(PINS, pin, &flags));

	return flags;
}

static int has_pull_up(int pin)
{
	return (get_pin_setup(pin) & GPIO_PULL_UP) != 0;
}

/* Zephyr sets the level and the direction together */
static bool was_low(int pin)
{
	(void)pin;

	return false;
}

/* In the simulator, usleep() would need at least 10 ms */
static void wait_1_ms(void)
{
	k_busy_wait(1000);
}

#else

#include <nuttx/arch.h>
#include <nuttx/fs/fs.h>
#include <nuttx/ioexpander/gpio.h>

#define PIN_0_NAME  "gpio0"
#define NO_PIN_NAME "console"

struct test_pin {
	struct gpio_dev_s dev; /* Has to be the first one */
	bool active_low;       /* The device has the logical level */
	volatile bool level;
	volatile bool enabled;
	volatile pin_interrupt_t callback;
	enum gpio_pull_e pull;
	bool was_low;	   /* Since the last call of was_low(), as an output */
	bool attach_fails; /* As if there were too many interrupts */
	bool enable_fails;
};

static struct test_pin pins[7];

static int read_pin(struct gpio_dev_s *dev, bool *value)
{
	const struct test_pin *pin = (struct test_pin *)dev;

	*value = pin->level != pin->active_low;

	return 0;
}

static int write_pin(struct gpio_dev_s *dev, bool value)
{
	struct test_pin *pin = (struct test_pin *)dev;

	pin->level = value != pin->active_low;
	pin->was_low = pin->was_low || !pin->level;

	return 0;
}

static int attach_pin(struct gpio_dev_s *dev, pin_interrupt_t callback)
{
	struct test_pin *pin = (struct test_pin *)dev;

	if (callback && pin->attach_fails) {
		return -EIO;
	}

	pin->callback = callback;

	return 0;
}

static int enable_pin(struct gpio_dev_s *dev, bool enable)
{
	struct test_pin *pin = (struct test_pin *)dev;

	if (enable && pin->enable_fails) {
		return -EIO;
	}

	pin->enabled = enable;

	return 0;
}

/* As gpio_lower_half.c, an interrupt first has a resistor that pulls the pin down. An output first has its last level.
 */
static int set_pin_type(struct gpio_dev_s *dev, enum gpio_pintype_e type)
{
	struct test_pin *pin = (struct test_pin *)dev;

	dev->gp_pintype = type;
	pin->was_low = pin->was_low || (type == GPIO_OUTPUT_PIN && !pin->level);
	pin->pull = type >= GPIO_INTERRUPT_PIN || type == GPIO_INPUT_PIN_PULLDOWN ? GPIO_PULL_DOWN
		    : type == GPIO_INPUT_PIN_PULLUP				  ? GPIO_PULL_UP
										  : GPIO_PULL_NONE;

	return 0;
}

static int set_pin_pull(struct gpio_dev_s *dev, enum gpio_pull_e pull)
{
	((struct test_pin *)dev)->pull = pull;

	return 0;
}

static int make_pin_output(struct gpio_dev_s *dev, bool value)
{
	dev->gp_pintype = GPIO_OUTPUT_PIN;
	((struct test_pin *)dev)->pull = GPIO_PULL_NONE;

	return write_pin(dev, value);
}

static int create_pins(void)
{
	static const struct gpio_operations_s operations = {
		.go_read = read_pin,
		.go_write = write_pin,
		.go_attach = attach_pin,
		.go_enable = enable_pin,
		.go_setpintype = set_pin_type,
		.go_setpull = set_pin_pull,
		.go_setoutput = make_pin_output,
	};
	char path[16];

	for (int i = 0; i < 7; i++) {
		pins[i].dev.gp_ops = &operations;
		pins[i].active_low = i == BUTTON_PIN || i == LOW_LED_PIN;

		/* The simulator has some with these names */

		snprintf(path, sizeof(path), "/dev/gpio%d", i);
		unregister_driver(path);
	}

	pins[LOW_LED_PIN].dev.gp_pintype = GPIO_OUTPUT_PIN;
	pins[BUTTON_PIN].dev.gp_pintype = GPIO_INTERRUPT_BOTH_PIN;
	pins[BUTTON_PIN].pull = GPIO_PULL_UP;

	int rc = gpio_pin_register_byname(&pins[LOW_LED_PIN].dev, "led1");

	if (!rc) {
		rc = gpio_pin_register_byname(&pins[BUTTON_PIN].dev, "sw0");
	}

	for (int i = 0; !rc && i < BUTTON_PIN; i++) {
		rc = gpio_pin_register(&pins[i].dev, i);
	}

	return rc;
}

static void set_input(int number, int level)
{
	struct test_pin *pin = &pins[number];
	const bool changed = pin->level != level;
	const bool active = level != pin->active_low;
	const pin_interrupt_t callback = pin->callback;
	const int type = pin->dev.gp_pintype;

	pin->level = level;

	if (changed && pin->enabled && callback &&
	    (type == GPIO_INTERRUPT_BOTH_PIN ||
	     type == (active ? GPIO_INTERRUPT_RISING_PIN : GPIO_INTERRUPT_FALLING_PIN))) {
		callback(&pin->dev, 0);
	}
}

static int get_output(int pin)
{
	return pins[pin].level;
}

static unsigned int get_pin_setup(int pin)
{
	return pins[pin].dev.gp_pintype * GPIO_NPULLS + pins[pin].pull;
}

static int has_pull_up(int pin)
{
	return pins[pin].pull == GPIO_PULL_UP;
}

/* Tells if an output had this level, also if it was only for a moment */
static bool was_low(int pin)
{
	const bool ret = pins[pin].was_low;

	pins[pin].was_low = false;

	return ret;
}

static void wait_1_ms(void)
{
	up_udelay(1000);
}

#endif

#endif /* TEST_PINS_H */
