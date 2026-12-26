/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_FAKE_GPIO_H
#define OCRE_TEST_FAKE_GPIO_H

/* What the driver gpio uses of Zephyr. There is one port, "port0", with the pins 0 to 3. The other headers of
 * this directory only include this one. */

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CONTAINER_OF(pointer, type, member) ((type *)((char *)(pointer) - offsetof(type, member)))
#define BIT(n)				    (1U << (n))
#define MIN(a, b)			    ((a) < (b) ? (a) : (b))

/* Devices */

struct device {
	const char *name; /* Also its label */
	const void *config;
	int api;
	bool ready;
};

/* What the devicetree says. led0 is on pin 1, sw0 on pin 2, and the port of led1 is not ready. */

#define LISTIFY(count, function, separator, prefix) FAKE_PINS_##prefix
#define FAKE_PINS_led                                                                                                  \
	{.name = "led0", .port = "port0", .pin = 1, .flags = GPIO_ACTIVE_LOW}, {.name = "led1", .port = "broken"},
#define FAKE_PINS_sw {.name = "sw0", .port = "port0", .pin = 2, .flags = GPIO_ACTIVE_LOW | GPIO_PULL_UP},

const struct device *device_get_binding(const char *name);

#define DEVICE_API_IS(name, device) ((device)->api == FAKE_API_##name)

enum {
	FAKE_API_gpio,
	FAKE_API_uart,
};

const struct device *device_get_by_dt_nodelabel(const char *label);
bool device_is_ready(const struct device *device);

/* Atomic operations and locks */

typedef long atomic_t;
typedef long atomic_val_t;

#define atomic_inc(value)	  __atomic_fetch_add(value, 1, __ATOMIC_SEQ_CST)
#define atomic_get(value)	  __atomic_load_n(value, __ATOMIC_SEQ_CST)

#define K_FOREVER		  0
#define K_MUTEX_DEFINE(name)	  struct fake_mutex name = {PTHREAD_MUTEX_INITIALIZER}

#define k_mutex			  fake_mutex
#define k_mutex_init(lock)	  pthread_mutex_init(&(lock)->mutex, NULL)
#define k_mutex_lock(lock, limit) pthread_mutex_lock(&(lock)->mutex)
#define k_mutex_unlock(lock)	  pthread_mutex_unlock(&(lock)->mutex)

struct fake_mutex {
	pthread_mutex_t mutex;
};

/* The work queue. The work runs when the test says so. */

struct k_work {
	void (*handler)(struct k_work *work);
};

struct k_work_sync {
	int unused;
};

void k_work_init(struct k_work *work, void (*handler)(struct k_work *work));
int k_work_submit(struct k_work *work);
bool k_work_cancel_sync(struct k_work *work, struct k_work_sync *sync);

/* Lists */

typedef struct fake_node {
	struct fake_node *next;
} sys_snode_t;

typedef struct {
	sys_snode_t *first;
} sys_slist_t;

#define SYS_SLIST_FOR_EACH_CONTAINER(list, item, member)                                                               \
	for (sys_snode_t *node_ = (list)->first;                                                                       \
	     node_ && ((item) = CONTAINER_OF(node_, __typeof__(*(item)), member), true); node_ = node_->next)

void sys_slist_init(sys_slist_t *list);
void sys_slist_append(sys_slist_t *list, sys_snode_t *node);
bool sys_slist_find_and_remove(sys_slist_t *list, sys_snode_t *node);

/* Pins */

typedef uint8_t gpio_pin_t;
typedef uint32_t gpio_flags_t;
typedef uint16_t gpio_dt_flags_t;
typedef uint32_t gpio_port_pins_t;

#define GPIO_MAX_PINS_PER_PORT 32

enum {
	GPIO_ACTIVE_HIGH = 0,
	GPIO_ACTIVE_LOW = 1 << 0,
	GPIO_PULL_UP = 1 << 1,
	GPIO_PULL_DOWN = 1 << 2,
	GPIO_INPUT = 1 << 3,
	GPIO_OUTPUT_INACTIVE = 1 << 4,
	GPIO_INT_DISABLE = 1 << 5,
	GPIO_INT_EDGE_TO_ACTIVE = 1 << 6,
	GPIO_INT_EDGE_TO_INACTIVE = 1 << 7,
	GPIO_INT_EDGE_BOTH = GPIO_INT_EDGE_TO_ACTIVE | GPIO_INT_EDGE_TO_INACTIVE,
};

struct gpio_driver_config {
	gpio_port_pins_t port_pin_mask;
};

struct gpio_callback {
	void (*handler)(const struct device *port, struct gpio_callback *callback, gpio_port_pins_t pins);
	gpio_port_pins_t pins;
};

void gpio_init_callback(struct gpio_callback *callback,
			void (*handler)(const struct device *port, struct gpio_callback *callback,
					gpio_port_pins_t pins),
			gpio_port_pins_t pins);
int gpio_add_callback(const struct device *port, struct gpio_callback *callback);
int gpio_remove_callback(const struct device *port, struct gpio_callback *callback);
int gpio_pin_interrupt_configure(const struct device *port, gpio_pin_t pin, gpio_flags_t flags);
int gpio_pin_configure(const struct device *port, gpio_pin_t pin, gpio_flags_t flags);
int gpio_pin_get(const struct device *port, gpio_pin_t pin);
int gpio_pin_set(const struct device *port, gpio_pin_t pin, int value);

/* For the test */

#define FAKE_GPIO_USERS 2

struct fake_gpio {
	/* The next call fails with this error */
	int configure_error, callback_error, interrupt_error, get_error, set_error;

	int level;     /**< Logical level of the pin that was configured last */
	int unchanged; /**< How many times gpio_pin_set() was called with the level that it already had */
	int pin;
	gpio_flags_t flags;				  /**< With which it was configured */
	gpio_flags_t interrupt;				  /**< The same, for its interrupt */
	struct gpio_callback *callbacks[FAKE_GPIO_USERS]; /**< NULL where there is none */
	struct k_work *submitted[FAKE_GPIO_USERS];	  /**< They run in fake_gpio_run_work(). The same */
};

extern struct fake_gpio fake_gpio;

/** @brief Change the level of an input, and call the interrupt if it is enabled for this change */
void fake_gpio_change(int level);

/** @brief Do what the system work queue does */
void fake_gpio_run_work(void);

/** @brief How many callbacks the port has */
int fake_gpio_callbacks(void);

/** @brief How many works wait for fake_gpio_run_work() */
int fake_gpio_pending(void);

#endif /* OCRE_TEST_FAKE_GPIO_H */
