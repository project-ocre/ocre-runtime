/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <linux/gpio.h>

#include <ocre/error.h>
#include <ocre/platform/gpio.h>

/*
 * Each chip is a device, /dev/gpiochipN, and the pins of it are its lines. The kernel gives a line to only one program
 * at a time, and takes it back when this program ends.
 */

/* The unit tests have their own */

#ifndef OCRE_LINUX_DEV
#define OCRE_LINUX_DEV "/dev"
#endif

#define CHIP_PREFIX "gpiochip"

/* This is how the kernel tells others who has the line. So this is also how we know that it is a container. */

#define CONSUMER    "ocre"

/* As many as the kernel keeps for one line. If there are more, it forgets some. */

#define EVENTS	    16

struct ocre_platform_gpio {
	int fd; /* Of the line, and not of the chip */
	unsigned int changes;
};

/* A line that was found */

struct line {
	int chip;		       /* File descriptor */
	char name[GPIO_MAX_NAME_SIZE]; /* Of the chip, and not of the device: this can be a symbolic link */
	uint32_t number;
};

static bool is_chip(const char *name)
{
	const size_t len = strlen(CHIP_PREFIX);

	if (strncmp(name, CHIP_PREFIX, len) || !name[len]) {
		return false;
	}

	for (name += len; *name; name++) {
		if (!isdigit((unsigned char)*name)) {
			return false;
		}
	}

	return true;
}

/* Only for the names that is_chip() accepts, because opening another device can have an effect. Returns the file
 * descriptor.
 */
static int open_chip(const char *name, struct gpiochip_info *info)
{
	char path[PATH_MAX];

	memset(info, 0, sizeof(*info));

	if (snprintf(path, sizeof(path), OCRE_LINUX_DEV "/%s", name) >= (int)sizeof(path)) {
		return -ENAMETOOLONG;
	}

	const int fd = open(path, O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		return -errno;
	}

	if (ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, info) < 0) {
		close(fd);
		return -ENODEV;
	}

	return fd;
}

static int get_line_info(int chip, uint32_t number, struct gpio_v2_line_info *info, struct ocre_error *error)
{
	*info = (struct gpio_v2_line_info){.offset = number};

	if (ioctl(chip, GPIO_V2_GET_LINEINFO_IOCTL, info) >= 0) {
		return 0;
	}

	const int saved_errno = errno;

	/* The line exists, so the kernel does not know the request */

	if (saved_errno == EINVAL || saved_errno == ENOTTY) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The driver 'gpio' needs Linux 5.10 or newer");
		return -ENOTSUP;
	}

	return -saved_errno;
}

/* Returns how many lines of the chip have this name, and gives the last one */
static int find_line_in_chip(int chip, uint32_t lines, const char *name, uint32_t *number, struct ocre_error *error)
{
	int count = 0;

	for (uint32_t i = 0; i < lines; i++) {
		struct gpio_v2_line_info info;

		const int rc = get_line_info(chip, i, &info, error);
		if (rc) {
			return rc;
		}

		if (!strncmp(info.name, name, sizeof(info.name))) {
			*number = i;
			count++;
		}
	}

	return count;
}

/* A board can have a symbolic link with the old name of a chip. If the device with the real name is also there, the
 * link is not another chip.
 */
static bool is_link(const char *entry, const struct gpiochip_info *info)
{
	char path[PATH_MAX];

	if (!strncmp(entry, info->name, sizeof(info->name))) {
		return false;
	}

	snprintf(path, sizeof(path), OCRE_LINUX_DEV "/%.*s", (int)sizeof(info->name), info->name);

	return !access(path, F_OK);
}

/* Look in all the chips: for the line with this name, or without a name for the chip with this label. Returns how many
 * there are, and opens the first one. If there is none, denied is a chip that this user cannot open.
 */
static int search(const char *label, const char *name, struct line *line, uint32_t *lines, char *denied, size_t size,
		  struct ocre_error *error)
{
	int count = 0;
	int rc = 0;
	const struct dirent *entry;
	DIR *dir = opendir(OCRE_LINUX_DEV);

	*denied = '\0';

	while (dir && rc >= 0 && (entry = readdir(dir))) {
		struct gpiochip_info info;
		uint32_t number = 0;

		if (!is_chip(entry->d_name)) {
			continue;
		}

		const int chip = open_chip(entry->d_name, &info);
		if (chip == -EACCES || chip == -EPERM) {
			snprintf(denied, size, "%s", entry->d_name);
		}

		if (chip < 0) {
			continue;
		}

		if (is_link(entry->d_name, &info)) {
			close(chip);
			continue;
		}

		rc = name ? find_line_in_chip(chip, info.lines, name, &number, error)
			  : !strncmp(info.label, label, sizeof(info.label));

		if (rc <= 0) {
			close(chip);
			continue;
		}

		if (count) {
			close(chip);
		} else {
			*line = (struct line){.chip = chip, .number = number};
			memcpy(line->name, info.name, sizeof(line->name));
			line->name[sizeof(line->name) - 1] = '\0';
			*lines = info.lines;
		}

		count += rc;
	}

	if (dir) {
		closedir(dir);
	}

	if (rc < 0 && count) {
		close(line->chip);
	}

	return rc < 0 ? rc : count;
}

static int set_unusable(const char *chip, int rc, struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "Cannot use '" OCRE_LINUX_DEV "/%s': %s", chip, strerror(-rc));

	return rc;
}

static int find_by_name(const char *name, struct line *line, struct ocre_error *error)
{
	char denied[NAME_MAX + 1];
	uint32_t lines;

	/* Most of the lines have no name, and this is not one of them */

	const int count = *name ? search(NULL, name, line, &lines, denied, sizeof(denied), error) : 0;
	if (count < 0 || count == 1) {
		return count < 0 ? count : 0;
	}

	if (count > 1) {
		close(line->chip);
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "There are %d pins with the name '%s'. Use the options port and pin", count, name);
		return -EINVAL;
	}

	if (*name && *denied) {
		return set_unusable(denied, -EACCES, error);
	}

	ocre_error_set(error, OCRE_ERROR_FAILED, "This board does not have a pin with the name '%s'", name);

	return -ENODEV;
}

/* The port is the name of the device, or the label of the chip. Only the label is always the same. */
static int find_by_port(const char *port, uint32_t number, struct line *line, struct ocre_error *error)
{
	char denied[NAME_MAX + 1] = "";
	struct gpiochip_info info;
	uint32_t lines = 0;
	int count = 1;

	if (is_chip(port)) {
		line->chip = open_chip(port, &info);
		if (line->chip < 0 && line->chip != -ENOENT && line->chip != -ENODEV) {
			return set_unusable(port, line->chip, error);
		}

		count = line->chip >= 0;
		memcpy(line->name, info.name, sizeof(line->name));
		line->name[sizeof(line->name) - 1] = '\0';
		lines = info.lines;
	} else {
		count = search(port, NULL, line, &lines, denied, sizeof(denied), error);
	}

	if (count > 1) {
		close(line->chip);
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "There are %d GPIO ports '%s'. Use the name of the device, such as gpiochip0", count,
			       port);
		return -EINVAL;
	}

	if (!count && *denied) {
		return set_unusable(denied, -EACCES, error);
	}

	if (!count) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no GPIO port '%s'", port);
		return -ENODEV;
	}

	if (number >= lines) {
		close(line->chip);
		ocre_error_set(error, OCRE_ERROR_FAILED, "The port '%s' does not have pin %u", port,
			       (unsigned int)number);
		return -EINVAL;
	}

	line->number = number;

	return 0;
}

/* The chip has to be closed */
static int find_line(const struct ocre_platform_gpio_options *options, struct line *line, struct ocre_error *error)
{
	return options->name ? find_by_name(options->name, line, error)
			     : find_by_port(options->port, options->number, line, error);
}

static void set_owned(const struct line *line, struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "A container already has pin %u of '%s'", (unsigned int)line->number,
		       line->name);
}

static void set_busy(const struct line *line, struct ocre_error *error)
{
	struct gpio_v2_line_info info;

	if (get_line_info(line->chip, line->number, &info, error)) {
		return;
	}

	if (!strncmp(info.consumer, CONSUMER, sizeof(info.consumer))) {
		set_owned(line, error);
	} else {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Pin %u of '%s' is in use by '%.*s'",
			       (unsigned int)line->number, line->name, (int)sizeof(info.consumer),
			       *info.consumer ? info.consumer : "the kernel");
	}
}

static uint64_t get_flags(const struct ocre_platform_gpio_options *options)
{
	static const uint64_t pulls[] = {
		/* As it is, because the board can have chosen it */
		[OCRE_PLATFORM_GPIO_PULL_NONE] = 0,
		[OCRE_PLATFORM_GPIO_PULL_UP] = GPIO_V2_LINE_FLAG_BIAS_PULL_UP,
		[OCRE_PLATFORM_GPIO_PULL_DOWN] = GPIO_V2_LINE_FLAG_BIAS_PULL_DOWN,
	};
	static const uint64_t edges[] = {
		[OCRE_PLATFORM_GPIO_EDGE_NONE] = 0,
		[OCRE_PLATFORM_GPIO_EDGE_RISING] = GPIO_V2_LINE_FLAG_EDGE_RISING,
		[OCRE_PLATFORM_GPIO_EDGE_FALLING] = GPIO_V2_LINE_FLAG_EDGE_FALLING,
		[OCRE_PLATFORM_GPIO_EDGE_BOTH] = GPIO_V2_LINE_FLAG_EDGE_RISING | GPIO_V2_LINE_FLAG_EDGE_FALLING,
	};

	/* The kernel sets an output to not active, without another option */

	return (options->output ? GPIO_V2_LINE_FLAG_OUTPUT : GPIO_V2_LINE_FLAG_INPUT) |
	       (options->active_low ? GPIO_V2_LINE_FLAG_ACTIVE_LOW : 0) | pulls[options->pull] | edges[options->edge];
}

/* Returns the file descriptor of the line */
static int request_line(const struct line *line, uint64_t flags, struct ocre_error *error)
{
	struct gpio_v2_line_request request = {
		.offsets = {line->number},
		.num_lines = 1,
		.consumer = CONSUMER,
		.config = {.flags = flags},
	};

	int rc = ioctl(line->chip, GPIO_V2_GET_LINE_IOCTL, &request) < 0 ? -errno : 0;

	/* Only for the changes, because nothing else waits */

	if (!rc && fcntl(request.fd, F_SETFL, O_NONBLOCK) < 0) {
		rc = -errno;
		close(request.fd);
	}

	if (rc == -EBUSY) {
		set_busy(line, error);
	} else if (rc) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to configure pin %u of '%s': %s",
			       (unsigned int)line->number, line->name, strerror(-rc));
	}

	return rc ? rc : request.fd;
}

int ocre_platform_gpio_open(const struct ocre_platform_gpio_options *options, struct ocre_platform_gpio **pin,
			    struct ocre_error *error)
{
	struct gpio_v2_line_info info;
	struct line line;

	int rc = find_line(options, &line, error);
	if (rc) {
		return rc;
	}

	struct ocre_platform_gpio *gpio = calloc(1, sizeof(*gpio));

	/* This also tells if the kernel is too old, which the request could not */

	rc = gpio ? get_line_info(line.chip, line.number, &info, error) : -ENOMEM;
	if (!rc) {
		rc = request_line(&line, get_flags(options), error);
	}

	close(line.chip);

	if (rc < 0) {
		free(gpio);
		return rc;
	}

	gpio->fd = rc;
	*pin = gpio;

	return 0;
}

int ocre_platform_gpio_conflict(const struct ocre_platform_gpio_options *pin,
				const struct ocre_platform_gpio_options *other, struct ocre_error *error)
{
	struct line line, other_line;

	if (find_line(pin, &line, NULL)) {
		return 0;
	}

	close(line.chip);

	if (find_line(other, &other_line, NULL)) {
		return 0;
	}

	close(other_line.chip);

	if (line.number != other_line.number || strcmp(line.name, other_line.name)) {
		return 0;
	}

	set_owned(&line, error);

	return -EBUSY;
}

void ocre_platform_gpio_close(struct ocre_platform_gpio *pin)
{
	/* What happens to the level of an output depends on the driver of the chip */

	close(pin->fd);
	free(pin);
}

int ocre_platform_gpio_get(struct ocre_platform_gpio *pin)
{
	struct gpio_v2_line_values values = {.mask = 1};

	return ioctl(pin->fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &values) < 0 ? -errno : (int)(values.bits & 1);
}

int ocre_platform_gpio_set(struct ocre_platform_gpio *pin, bool active)
{
	struct gpio_v2_line_values values = {.mask = 1, .bits = active};

	return ioctl(pin->fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &values) < 0 ? -errno : 0;
}

unsigned int ocre_platform_gpio_changes(struct ocre_platform_gpio *pin, int *fd)
{
	struct gpio_v2_line_event events[EVENTS];

	/* If the chip is gone, the file descriptor can always be read. Then this is a change too, so that who waits for
	 * it gets the error of ocre_platform_gpio_get(), and does not wait forever.
	 */

	if (read(pin->fd, events, sizeof(events)) >= 0 || errno != EAGAIN) {
		pin->changes++;
	}

	*fd = pin->fd;

	return pin->changes;
}
