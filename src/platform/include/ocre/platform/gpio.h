/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_GPIO_H
#define OCRE_PLATFORM_GPIO_H

#include <stdbool.h>
#include <stdint.h>

/**
 * @file gpio.h
 * @brief The pins of the board, for the driver "gpio" of the virtual files
 *
 * All the levels are logical: true means active, such as a LED that is on or a button that is pressed. For the same
 * pin, these functions are never called at the same time.
 */

struct ocre_error;

/** A pin that is in use. Each platform defines what is in it. */
struct ocre_platform_gpio;

/** The resistor of a pin */
enum ocre_platform_gpio_pull {
	OCRE_PLATFORM_GPIO_PULL_NONE = 0,
	OCRE_PLATFORM_GPIO_PULL_UP,
	OCRE_PLATFORM_GPIO_PULL_DOWN,
};

/** The changes of an input to wait for */
enum ocre_platform_gpio_edge {
	OCRE_PLATFORM_GPIO_EDGE_NONE = 0,
	OCRE_PLATFORM_GPIO_EDGE_RISING,	 /**< It becomes active */
	OCRE_PLATFORM_GPIO_EDGE_FALLING, /**< It is not active anymore */
	OCRE_PLATFORM_GPIO_EDGE_BOTH,
};

/** Which pin, and how to use it. The driver has checked that the options fit together. */
struct ocre_platform_gpio_options {
	/**
	 * The name that the board gives to the pin, or NULL. Then the port and the number are not used. active_low and
	 * pull are only used on Linux, where the board does not say them.
	 */
	const char *name;

	const char *port;		   /**< Name of the port. Not NULL if there is no name */
	uint32_t number;		   /**< Of the pin in this port. The platform checks if it exists */
	bool active_low;		   /**< The pin is active when it is low */
	enum ocre_platform_gpio_pull pull; /**< Its resistor */

	bool output;			   /**< Otherwise, it is an input */
	enum ocre_platform_gpio_edge edge; /**< Only for an input */

	/**
	 * Called after a change, if the platform has no file descriptor for this. Check ocre_platform_gpio_changes().
	 * Only with edge. It is called from a thread, never from an interrupt, and not anymore after
	 * ocre_platform_gpio_close() returns.
	 */
	void (*changed)(void *arg);
	void *arg; /**< For changed() */
};

/**
 * @brief Start using a pin
 *
 * An output is then not active. Nobody else can have this pin until ocre_platform_gpio_close().
 *
 * @param options Which pin, and how to use it. The texts are only valid until this returns
 * @param[out] pin The pin. Release it with ocre_platform_gpio_close()
 * @param error The reason of a failure. Check ocre_error_set()
 *
 * @return 0 on success, or a negative errno value: -ENODEV if there is no such name or port, -EINVAL if the port does
 * not have this pin, -ENOTSUP if the platform or the pin cannot do what the options say, -EBUSY if somebody already
 * has this pin
 */
int ocre_platform_gpio_open(const struct ocre_platform_gpio_options *options, struct ocre_platform_gpio **pin,
			    struct ocre_error *error);

/**
 * @brief Tell if two containers want the same pin
 *
 * Only on Linux, where nobody holds the pin of a container that does not run. It does not change the pins.
 *
 * @param pin The pin of a new container. What is wrong with it is not told here
 * @param other The pin of another one
 * @param error The reason. Check ocre_error_set()
 *
 * @return -EBUSY if it is the same pin, or 0 if not, or if one of them cannot be found now
 */
int ocre_platform_gpio_conflict(const struct ocre_platform_gpio_options *pin,
				const struct ocre_platform_gpio_options *other, struct ocre_error *error);

/**
 * @brief Stop using a pin
 *
 * An output keeps its level, if the platform can do this.
 *
 * @param pin The pin. It is not valid anymore
 */
void ocre_platform_gpio_close(struct ocre_platform_gpio *pin);

/**
 * @brief Get the level of an input
 *
 * This is not what ocre_platform_gpio_changes() waits for: no change is lost.
 *
 * @param pin The pin
 *
 * @return 1 if it is active, 0 if it is not, or a negative errno value
 */
int ocre_platform_gpio_get(struct ocre_platform_gpio *pin);

/**
 * @brief Set the level of an output
 *
 * @param pin The pin
 * @param active The level
 *
 * @return 0 on success, or a negative errno value
 */
int ocre_platform_gpio_set(struct ocre_platform_gpio *pin, bool active);

/**
 * @brief Get how many changes there were since ocre_platform_gpio_open()
 *
 * Only for a pin with edge. It never blocks. The driver only compares it with the one from before, so it can start
 * again from 0, and several changes can count as one.
 *
 * @param pin The pin
 * @param[out] fd A file descriptor that can be read after the next change, for ocre_vfs_watch(). It belongs to the pin.
 * -1 if the platform calls changed() instead
 *
 * @return the number of changes
 */
unsigned int ocre_platform_gpio_changes(struct ocre_platform_gpio *pin, int *fd);

#endif /* OCRE_PLATFORM_GPIO_H */
