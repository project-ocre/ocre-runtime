/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <nuttx/ioexpander/gpio.h>

#include <ocre/error.h>
#include <ocre/platform/config.h>
#include <ocre/platform/gpio.h>
#include <ocre/platform/log.h>

LOG_MODULE_REGISTER(platform_gpio, CONFIG_OCRE_LOG_LEVEL);

/*
 * The board gives each pin a name, and registers it as a device in /dev, with its type. Some boards allow to change the
 * type. The device has the logical level, so there is nothing that says if a pin is active when it is low.
 */

struct ocre_platform_gpio {
	struct ocre_platform_gpio *next;
	char path[32];
	int fd;

	/* Only with edge. Reading the level also takes the event from the file descriptor, so this is another one. */

	int edge_fd;	  /* -1 without edge */
	bool poll_failed; /* It was already in the log */
	unsigned int changes;
};

/* The pins that are in use. Each one has only one owner. */

static struct ocre_platform_gpio *used_pins;
static pthread_mutex_t used_pins_lock = PTHREAD_MUTEX_INITIALIZER;

static int open_device(const char *name, char *path, size_t size, struct ocre_error *error)
{
	enum gpio_pintype_e type;

	if (!*name || strchr(name, '/') || snprintf(path, size, "/dev/%s", name) >= (int)size) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The name of a pin cannot be '%s'", name);
		return -ENODEV;
	}

	int fd = open(path, O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "This board does not have a pin with the name '%s'", name);
		return -ENODEV;
	}

	if (ioctl(fd, GPIOC_PINTYPE, (unsigned long)(uintptr_t)&type) < 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "'%s' is not a pin", path);
		close(fd);
		return -ENODEV;
	}

	return fd;
}

static bool is_suitable(enum gpio_pintype_e type, const struct ocre_platform_gpio_options *options)
{
	if (options->output) {
		return type == GPIO_OUTPUT_PIN || type == GPIO_OUTPUT_PIN_OPENDRAIN;
	}

	switch (options->edge) {
		case OCRE_PLATFORM_GPIO_EDGE_RISING:
			return type == GPIO_INTERRUPT_RISING_PIN;
		case OCRE_PLATFORM_GPIO_EDGE_FALLING:
			return type == GPIO_INTERRUPT_FALLING_PIN;
		case OCRE_PLATFORM_GPIO_EDGE_BOTH:
			return type == GPIO_INTERRUPT_BOTH_PIN;
		default:
			/* The level can be read from all the ones that are not an output */
			return type != GPIO_OUTPUT_PIN && type != GPIO_OUTPUT_PIN_OPENDRAIN;
	}
}

/* Returns false if somebody already has this pin */
static bool take_pin(struct ocre_platform_gpio *gpio)
{
	pthread_mutex_lock(&used_pins_lock);

	const struct ocre_platform_gpio *other = used_pins;
	while (other && strcmp(other->path, gpio->path)) {
		other = other->next;
	}

	if (!other) {
		gpio->next = used_pins;
		used_pins = gpio;
	}

	pthread_mutex_unlock(&used_pins_lock);

	return !other;
}

static void release_pin(struct ocre_platform_gpio *gpio)
{
	pthread_mutex_lock(&used_pins_lock);

	struct ocre_platform_gpio **position = &used_pins;
	while (*position != gpio) {
		position = &(*position)->next;
	}
	*position = gpio->next;

	pthread_mutex_unlock(&used_pins_lock);
}

static int set_type(const struct ocre_platform_gpio *gpio, const struct ocre_platform_gpio_options *options)
{
	static const enum gpio_pintype_e inputs[] = {
		[OCRE_PLATFORM_GPIO_EDGE_NONE] = GPIO_INPUT_PIN,
		[OCRE_PLATFORM_GPIO_EDGE_RISING] = GPIO_INTERRUPT_RISING_PIN,
		[OCRE_PLATFORM_GPIO_EDGE_FALLING] = GPIO_INTERRUPT_FALLING_PIN,
		[OCRE_PLATFORM_GPIO_EDGE_BOTH] = GPIO_INTERRUPT_BOTH_PIN,
	};
	enum gpio_pintype_e type;

	if (ioctl(gpio->fd, GPIOC_PINTYPE, (unsigned long)(uintptr_t)&type) < 0) {
		return -errno;
	}

	if (is_suitable(type, options)) {
		return 0;
	}

	type = options->output ? GPIO_OUTPUT_PIN : inputs[options->edge];

	return ioctl(gpio->fd, GPIOC_SETPINTYPE, (unsigned long)type) < 0 ? -errno : 0;
}

static int configure_pin(struct ocre_platform_gpio *gpio, const struct ocre_platform_gpio_options *options)
{
	int rc = set_type(gpio, options);

	if (!rc && options->output) {
		rc = ocre_platform_gpio_set(gpio, false);
	}

	if (!rc && options->edge != OCRE_PLATFORM_GPIO_EDGE_NONE) {
		gpio->edge_fd = open(gpio->path, O_RDWR | O_CLOEXEC);

		/* Without a signal, because poll() also tells when there was an interrupt */

		if (gpio->edge_fd < 0 || ioctl(gpio->edge_fd, GPIOC_REGISTER, 0UL) < 0) {
			rc = -errno;
		}
	}

	return rc;
}

static void close_files(const struct ocre_platform_gpio *gpio)
{
	close(gpio->fd);

	if (gpio->edge_fd >= 0) {
		close(gpio->edge_fd);
	}
}

int ocre_platform_gpio_open(const struct ocre_platform_gpio_options *options, struct ocre_platform_gpio **pin,
			    struct ocre_error *error)
{
	if (!options->name) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "On NuttX, a pin only has a name. Use name=NAME for the device /dev/NAME");
		return -ENOTSUP;
	}

	struct ocre_platform_gpio *gpio = calloc(1, sizeof(*gpio));
	if (!gpio) {
		return -ENOMEM;
	}

	int rc = open_device(options->name, gpio->path, sizeof(gpio->path), error);
	if (rc < 0) {
		free(gpio);
		return rc;
	}

	gpio->fd = rc;
	gpio->edge_fd = -1;

	if (!take_pin(gpio)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "A container already has the pin '%s'", options->name);
		close_files(gpio);
		free(gpio);
		return -EBUSY;
	}

	rc = configure_pin(gpio, options);
	if (rc) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The pin '%s' cannot be used in this way: %s", options->name,
			       strerror(-rc));
		close_files(gpio);
		release_pin(gpio);
		free(gpio);
		return rc;
	}

	*pin = gpio;

	return 0;
}

void ocre_platform_gpio_close(struct ocre_platform_gpio *pin)
{
	if (pin->edge_fd >= 0) {
		ioctl(pin->edge_fd, GPIOC_UNREGISTER, 0UL);
	}

	close_files(pin);
	release_pin(pin);
	free(pin);
}

int ocre_platform_gpio_get(struct ocre_platform_gpio *pin)
{
	bool level;

	return ioctl(pin->fd, GPIOC_READ, (unsigned long)(uintptr_t)&level) < 0 ? -errno : level;
}

int ocre_platform_gpio_set(struct ocre_platform_gpio *pin, bool active)
{
	return ioctl(pin->fd, GPIOC_WRITE, (unsigned long)active) < 0 ? -errno : 0;
}

unsigned int ocre_platform_gpio_changes(struct ocre_platform_gpio *pin, int *fd)
{
	struct pollfd pfd = {.fd = pin->edge_fd, .events = POLLIN};
	bool level;

	/* There was an interrupt since the last time that this file descriptor was read */

	int rc = poll(&pfd, 1, 0);

	if (rc > 0 && (pfd.revents & POLLIN)) {
		ioctl(pin->edge_fd, GPIOC_READ, (unsigned long)(uintptr_t)&level);
		pin->changes++;
	} else if (rc < 0 && !pin->poll_failed) {
		/* Without this, the pin only looks as if it never changed */

		pin->poll_failed = true;
		LOG_ERR("Failed to look for a change of a pin: errno=%d. CONFIG_DEV_GPIO_NPOLLWAITERS can be too small",
			errno);
	}

	*fd = pin->edge_fd;

	return pin->changes;
}
