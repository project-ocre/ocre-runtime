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
 * The board registers each pin as a device in /dev, with its type. Some boards allow to change the type.
 *
 * With a name, the device has the logical level, and the board has chosen the resistor. The pin N of the port is the
 * device /dev/gpioN. This is what gpio_pin_register() of NuttX calls it, and there is only one port. Here, the options
 * say if it is active when it is low, and its resistor.
 */

#define PORT "gpio0"

struct ocre_platform_gpio {
	struct ocre_platform_gpio *next;
	char path[32];
	int fd;
	bool active_low;

	/* Only with edge. Reading the level also takes the event from the file descriptor, so this is another one. */

	int edge_fd;	  /* -1 without edge */
	bool poll_failed; /* It was already in the log */
	pid_t program;	  /* If it has ended without closing the pin, NuttX has done it */
	unsigned int changes;

	/* If this has changed an input, it becomes the same again at the end. Its type also decides about its resistor.
	 */

	bool restores_type;
	enum gpio_pintype_e first_type;
};

/* The pins that are in use. Each one has only one owner. */

static struct ocre_platform_gpio *used_pins;
static pthread_mutex_t used_pins_lock = PTHREAD_MUTEX_INITIALIZER;

static int get_path(const struct ocre_platform_gpio_options *options, char *path, size_t size, struct ocre_error *error)
{
	const char *name = options->name;

	if (name) {
		if (!*name || strchr(name, '/') || snprintf(path, size, "/dev/%s", name) >= (int)size) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The name of a pin cannot be '%s'", name);
			return -ENODEV;
		}

		return 0;
	}

	if (strcmp(options->port, PORT)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no GPIO port '%s'. On NuttX, it is always " PORT,
			       options->port);
		return -ENODEV;
	}

	snprintf(path, size, "/dev/gpio%u", (unsigned int)options->number);

	return 0;
}

static int open_device(const struct ocre_platform_gpio_options *options, const char *path, struct ocre_error *error)
{
	enum gpio_pintype_e type;

	int fd = open(path, O_RDWR | O_CLOEXEC);
	if (fd < 0 && errno != ENOENT) {
		const int rc = -errno;

		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to open '%s': %s", path, strerror(-rc));
		return rc;
	}

	if (fd < 0 && options->name) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "This board does not have a pin with the name '%s'",
			       options->name);
		return -ENODEV;
	}

	if (fd < 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The port '%s' does not have pin %u", options->port,
			       (unsigned int)options->number);
		return -EINVAL;
	}

	if (ioctl(fd, GPIOC_PINTYPE, (unsigned long)(uintptr_t)&type) < 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "'%s' is not a pin", path);
		close(fd);
		return -ENODEV;
	}

	return fd;
}

/* The type that a pin has to have. For an input without edge, this includes the resistor. */
static enum gpio_pintype_e get_type(const struct ocre_platform_gpio_options *options)
{
	static const enum gpio_pintype_e inputs[] = {
		[OCRE_PLATFORM_GPIO_PULL_NONE] = GPIO_INPUT_PIN,
		[OCRE_PLATFORM_GPIO_PULL_UP] = GPIO_INPUT_PIN_PULLUP,
		[OCRE_PLATFORM_GPIO_PULL_DOWN] = GPIO_INPUT_PIN_PULLDOWN,
	};

	if (options->output) {
		return GPIO_OUTPUT_PIN;
	}

	switch (options->edge) {
		case OCRE_PLATFORM_GPIO_EDGE_RISING:
			return options->active_low ? GPIO_INTERRUPT_FALLING_PIN : GPIO_INTERRUPT_RISING_PIN;
		case OCRE_PLATFORM_GPIO_EDGE_FALLING:
			return options->active_low ? GPIO_INTERRUPT_RISING_PIN : GPIO_INTERRUPT_FALLING_PIN;
		case OCRE_PLATFORM_GPIO_EDGE_BOTH:
			return GPIO_INTERRUPT_BOTH_PIN;
		default:
			return inputs[options->pull];
	}
}

/* If nobody can change the type of the pin, this is enough. The resistor is not checked. */
static bool is_suitable(enum gpio_pintype_e type, const struct ocre_platform_gpio_options *options)
{
	const bool is_output = type == GPIO_OUTPUT_PIN || type == GPIO_OUTPUT_PIN_OPENDRAIN;

	if (options->output || options->edge != OCRE_PLATFORM_GPIO_EDGE_NONE) {
		return type == get_type(options) || (options->output && is_output);
	}

	/* The level can be read from all the ones that are not an output */

	return !is_output;
}

/* Returns false if somebody already has this pin */
static bool take_pin(struct ocre_platform_gpio *gpio)
{
	pthread_mutex_lock(&used_pins_lock);

	/* All of them are from the same program, because only one can use the library at a time */

	if (used_pins && used_pins->program != getpid()) {
		used_pins = NULL;
	}

	const struct ocre_platform_gpio *other = used_pins;
	while (other && strcmp(other->path, gpio->path)) {
		other = other->next;
	}

	if (!other) {
		gpio->program = getpid();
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

/* An output is not active at first, also not for a moment. If the pin cannot do this, the caller sets the level later.
 */
static int make_output(const struct ocre_platform_gpio *gpio)
{
	if (!ioctl(gpio->fd, GPIOC_SETOUTPUT, (unsigned long)gpio->active_low)) {
		return 0;
	}

	return errno != ENOSYS || ioctl(gpio->fd, GPIOC_SETPINTYPE, (unsigned long)GPIO_OUTPUT_PIN) < 0 ? -errno : 0;
}

static int set_type(struct ocre_platform_gpio *gpio, const struct ocre_platform_gpio_options *options)
{
	enum gpio_pintype_e type;

	if (ioctl(gpio->fd, GPIOC_PINTYPE, (unsigned long)(uintptr_t)&type) < 0) {
		return -errno;
	}

	const bool suitable = is_suitable(type, options);

	/* With a name, the board knows better what the pin needs */

	if (options->name && suitable) {
		return 0;
	}

	const int rc = options->output								 ? make_output(gpio)
		       : ioctl(gpio->fd, GPIOC_SETPINTYPE, (unsigned long)get_type(options)) < 0 ? -errno
												 : 0;

	/* The board does not allow to change it */

	if (rc == -ENOSYS && suitable && options->pull == OCRE_PLATFORM_GPIO_PULL_NONE) {
		return 0;
	}

	gpio->first_type = type;
	gpio->restores_type = !rc && !options->output && type != GPIO_OUTPUT_PIN && type != GPIO_OUTPUT_PIN_OPENDRAIN;

	return rc;
}

/* The types with an interrupt do not say which resistor the pin has */
static int set_pull(const struct ocre_platform_gpio *gpio, const struct ocre_platform_gpio_options *options)
{
	static const enum gpio_pull_e pulls[] = {
		[OCRE_PLATFORM_GPIO_PULL_NONE] = GPIO_PULL_NONE,
		[OCRE_PLATFORM_GPIO_PULL_UP] = GPIO_PULL_UP,
		[OCRE_PLATFORM_GPIO_PULL_DOWN] = GPIO_PULL_DOWN,
	};

	if (options->name || options->edge == OCRE_PLATFORM_GPIO_EDGE_NONE) {
		return 0;
	}

	if (ioctl(gpio->fd, GPIOC_SETPULL, (unsigned long)pulls[options->pull]) < 0) {
		return errno == ENOSYS && options->pull == OCRE_PLATFORM_GPIO_PULL_NONE ? 0 : -errno;
	}

	return 0;
}

static int configure_pin(struct ocre_platform_gpio *gpio, const struct ocre_platform_gpio_options *options)
{
	int rc = set_type(gpio, options);

	if (!rc) {
		rc = set_pull(gpio, options);
	}

	if (!rc && options->output) {
		rc = ocre_platform_gpio_set(gpio, false);
	}

	if (!rc && options->edge != OCRE_PLATFORM_GPIO_EDGE_NONE) {
		gpio->edge_fd = open(gpio->path, O_RDWR | O_CLOEXEC);

		/* Without a signal, because poll() also tells when there was an interrupt */

		if (gpio->edge_fd < 0 || ioctl(gpio->edge_fd, GPIOC_REGISTER, 0UL) < 0) {
			rc = -errno;

			/* It is not registered, so close_files() must not take this back */

			if (gpio->edge_fd >= 0) {
				close(gpio->edge_fd);
				gpio->edge_fd = -1;
			}
		}
	}

	return rc;
}

static void close_files(const struct ocre_platform_gpio *gpio)
{
	if (gpio->edge_fd >= 0) {
		ioctl(gpio->edge_fd, GPIOC_UNREGISTER, 0UL);
		close(gpio->edge_fd);
	}

	/* The next container can have the option "name", and then it expects what the board has chosen. NuttX does
	 * nothing if the type is still the same, but the resistor can be another one.
	 */

	if (gpio->restores_type) {
		const enum gpio_pintype_e other =
			gpio->first_type == GPIO_INPUT_PIN ? GPIO_INPUT_PIN_PULLDOWN : GPIO_INPUT_PIN;

		(void)ioctl(gpio->fd, GPIOC_SETPINTYPE, (unsigned long)other);
		(void)ioctl(gpio->fd, GPIOC_SETPINTYPE, (unsigned long)gpio->first_type);
	}

	close(gpio->fd);
}

int ocre_platform_gpio_open(const struct ocre_platform_gpio_options *options, struct ocre_platform_gpio **pin,
			    struct ocre_error *error)
{
	struct ocre_platform_gpio *gpio = calloc(1, sizeof(*gpio));
	if (!gpio) {
		return -ENOMEM;
	}

	int rc = get_path(options, gpio->path, sizeof(gpio->path), error);
	if (!rc) {
		rc = open_device(options, gpio->path, error);
	}

	if (rc < 0) {
		free(gpio);
		return rc;
	}

	gpio->fd = rc;
	gpio->edge_fd = -1;
	gpio->active_low = options->active_low;

	/* Without "/dev/", as in the option name */

	const char *name = gpio->path + strlen("/dev/");

	if (!take_pin(gpio)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "A container already has the pin '%s'", name);
		close_files(gpio);
		free(gpio);
		return -EBUSY;
	}

	rc = configure_pin(gpio, options);
	if (rc) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The pin '%s' cannot be used in this way: %s", name,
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
	close_files(pin);
	release_pin(pin);
	free(pin);
}

int ocre_platform_gpio_get(struct ocre_platform_gpio *pin)
{
	bool level;

	return ioctl(pin->fd, GPIOC_READ, (unsigned long)(uintptr_t)&level) < 0 ? -errno : level != pin->active_low;
}

int ocre_platform_gpio_set(struct ocre_platform_gpio *pin, bool active)
{
	return ioctl(pin->fd, GPIOC_WRITE, (unsigned long)(active != pin->active_low)) < 0 ? -errno : 0;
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
