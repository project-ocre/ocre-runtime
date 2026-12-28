/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver gpio on Linux. The chips are usual files, and ioctl() is a fake of the kernel. Check gpio.c for the rest
 * of the driver.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <linux/gpio.h>

#include <unity.h>

#include "files.h"
#include "mounted.h"
#include "worker.h"

#include "../../../src/vfs/drivers.h"

/* In the directory of the test. Check CMakeLists.txt. */

#define DEV   OCRE_LINUX_DEV "/"

#define LINES 4

struct fake_line {
	const char *name;
	const char *consumer; /* Of somebody else, or NULL */
	int pipe;	      /* The end of the test. The driver has the other one. 0 if nobody requested the line. */
	uint64_t flags;
	int level;
};

static struct fake_chip {
	const char *name; /* NULL if there are no more */
	const char *label;
	struct fake_line lines[LINES];
} chips[4];

static const char *denied;	/* This file cannot be opened */
static unsigned long old_errno; /* What an old kernel returns for the new requests, or 0 */
static int request_error;
static atomic_int level_error; /* Another thread can wait for the pin */

int __real_open(const char *path, int flags, ...);

int __wrap_open(const char *path, int flags, ...)
{
	va_list args;

	va_start(args, flags);
	const mode_t mode = flags & O_CREAT ? va_arg(args, mode_t) : 0;
	va_end(args);

	if (denied && !strcmp(path, denied)) {
		errno = EACCES;
		return -1;
	}

	return __real_open(path, flags, mode);
}

/* What the file is, also through a symbolic link */
static struct fake_chip *get_chip(int fd)
{
	char link[32], path[256];

	snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);

	const ssize_t len = readlink(link, path, sizeof(path) - 1);
	TEST_ASSERT_GREATER_THAN_INT(0, len);
	path[len] = '\0';

	for (struct fake_chip *chip = chips; chip->name; chip++) {
		if (!strcmp(strrchr(path, '/') + 1, chip->name)) {
			return chip;
		}
	}

	return NULL;
}

/* The kernel takes a line back when its file descriptor is closed */
static bool is_requested(struct fake_line *line)
{
	struct pollfd pfd = {.fd = line->pipe};

	if (line->pipe && poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLERR)) {
		close(line->pipe);
		line->pipe = 0;
	}

	return line->pipe;
}

static struct fake_line *get_line(int fd)
{
	struct stat st, other;

	TEST_ASSERT_EQUAL_INT(0, fstat(fd, &st));

	for (struct fake_chip *chip = chips; chip->name; chip++) {
		for (int i = 0; i < LINES; i++) {
			if (is_requested(&chip->lines[i]) && !fstat(chip->lines[i].pipe, &other) &&
			    st.st_ino == other.st_ino) {
				return &chip->lines[i];
			}
		}
	}

	TEST_FAIL_MESSAGE("This is not a line");

	return NULL;
}

static int fail(int error)
{
	errno = error;

	return -1;
}

static int request_line(struct fake_chip *chip, struct gpio_v2_line_request *request)
{
	struct fake_line *line = &chip->lines[request->offsets[0]];
	int ends[2];

	TEST_ASSERT_EQUAL_INT(1, request->num_lines);
	TEST_ASSERT_LESS_THAN_UINT32(LINES, request->offsets[0]);
	TEST_ASSERT_EQUAL_STRING("ocre", request->consumer);
	TEST_ASSERT_EQUAL_INT(0, request->config.num_attrs);

	if (line->consumer || is_requested(line)) {
		return fail(EBUSY);
	}

	if (request_error) {
		return fail(request_error);
	}

	TEST_ASSERT_EQUAL_INT(0, pipe(ends));
	line->pipe = ends[1];
	line->flags = request->config.flags;
	line->level = line->flags & GPIO_V2_LINE_FLAG_OUTPUT ? 0 : line->level;
	request->fd = ends[0];

	return 0;
}

int __wrap_ioctl(int fd, unsigned long number, ...)
{
	va_list args;

	va_start(args, number);
	void *arg = va_arg(args, void *);
	va_end(args);

	if (number == GPIO_V2_LINE_GET_VALUES_IOCTL || number == GPIO_V2_LINE_SET_VALUES_IOCTL) {
		struct gpio_v2_line_values *values = arg;

		TEST_ASSERT_EQUAL_UINT64(1, values->mask);

		const int error = level_error;

		if (error) {
			return fail(error);
		}

		if (number == GPIO_V2_LINE_GET_VALUES_IOCTL) {
			values->bits = get_line(fd)->level;
		} else {
			get_line(fd)->level = (int)values->bits;
		}

		return 0;
	}

	struct fake_chip *chip = get_chip(fd);

	if (!chip) {
		return fail(ENOTTY);
	}

	if (number == GPIO_GET_CHIPINFO_IOCTL) {
		struct gpiochip_info *info = arg;

		snprintf(info->name, sizeof(info->name), "%s", chip->name);
		snprintf(info->label, sizeof(info->label), "%s", chip->label);
		info->lines = LINES;

		return 0;
	}

	if (old_errno) {
		return fail((int)old_errno);
	}

	if (number == GPIO_V2_GET_LINE_IOCTL) {
		return request_line(chip, arg);
	}

	TEST_ASSERT_TRUE(number == GPIO_V2_GET_LINEINFO_IOCTL);

	struct gpio_v2_line_info *info = arg;
	struct fake_line *line = &chip->lines[info->offset];
	const char *consumer = is_requested(line) ? "ocre" : line->consumer;

	TEST_ASSERT_LESS_THAN_UINT32(LINES, info->offset);
	snprintf(info->name, sizeof(info->name), "%s", line->name ? line->name : "");
	snprintf(info->consumer, sizeof(info->consumer), "%s", consumer ? consumer : "");

	return 0;
}

static void change(struct fake_line *line, int level, int count)
{
	line->level = level;

	for (int i = 0; i < count; i++) {
		const struct gpio_v2_line_event event = {.id = level ? GPIO_V2_LINE_EVENT_RISING_EDGE
								     : GPIO_V2_LINE_EVENT_FALLING_EDGE};

		TEST_ASSERT_EQUAL_INT(sizeof(event), write(line->pipe, &event, sizeof(event)));
	}
}

static void create_device(const char *name)
{
	char path[64];

	snprintf(path, sizeof(path), DEV "%s", name);

	const int fd = __real_open(path, O_CREAT | O_WRONLY | O_TRUNC, 0600);

	TEST_ASSERT_GREATER_OR_EQUAL_INT_MESSAGE(0, fd, path);
	close(fd);
}

static int fds;

void setUp(void)
{
	static const struct fake_chip board[] = {
		{"gpiochip0", "soc", {{"GPIO0"}, {"led0"}, {"SAME"}, {"ACT", "heartbeat"}}},
		{"gpiochip1", "expander", {{NULL}, {NULL, ""}, {"SAME"}, {"button"}}},
		{"gpiochip12", "expander", {{NULL}, {"TWICE"}, {"TWICE"}, {NULL}}},
	};

	memset(chips, 0, sizeof(chips));
	memcpy(chips, board, sizeof(board));
	denied = NULL;
	old_errno = 0;
	request_error = 0;
	level_error = 0;

	TEST_ASSERT_EQUAL_INT(0, system("rm -rf " OCRE_LINUX_DEV " && mkdir " OCRE_LINUX_DEV));
	create_device("gpiochip0");
	create_device("gpiochip1");
	create_device("gpiochip12");

	/* As on a board whose chips had other numbers before. They must not be more pins with the same name. Two of
	 * them, because nobody knows which one of the chips is found first.
	 */

	TEST_ASSERT_EQUAL_INT(0, symlink("gpiochip0", DEV "gpiochip4"));
	TEST_ASSERT_EQUAL_INT(0, symlink("gpiochip1", DEV "gpiochip5"));

	/* These are not chips. If something opened them, the fake would not know them. */

	create_device("gpiochip");
	create_device("gpiochip0x");
	create_device("watchdog");
	fds = count_open_fds();
}

void tearDown(void)
{
	mounted_destroy();

	/* All the lines and chips were closed, also after an error */

	for (struct fake_chip *chip = chips; chip->name; chip++) {
		for (int i = 0; i < LINES; i++) {
			TEST_ASSERT_FALSE(is_requested(&chip->lines[i]));
		}
	}

	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

/* It must be refused, with this reason */
static void refuses(const char *device, const char *reason)
{
	char text[128];
	struct ocre_error error = {0};

	snprintf(text, sizeof(text), "/f=gpio,%s", device);
	TEST_ASSERT_NULL_MESSAGE(ocre_vfs_create((const char *[]){text, NULL}, NULL, NULL, &error), device);
	TEST_ASSERT_EQUAL_STRING(reason, error.text);
	ocre_error_clear(&error);
}

static void test_find(void)
{
	static const struct {
		const char *device;
		int chip, line;
	} cases[] = {
		{"port=gpiochip0,pin=0", 0, 0},
		{"port=gpiochip12,pin=3", 2, 3},
		{"port=gpiochip4,pin=1", 0, 1},
		{"port=soc,pin=1", 0, 1},
		{"name=led0", 0, 1},
		{"name=button", 1, 3},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char device[64];

		snprintf(device, sizeof(device), "gpio,%s", cases[i].device);
		TEST_ASSERT_TRUE_MESSAGE(mounted_create(device), device);
		TEST_ASSERT_TRUE_MESSAGE(is_requested(&chips[cases[i].chip].lines[cases[i].line]), device);
		mounted_destroy();
	}

	refuses("port=gpiochip9,pin=0", "There is no GPIO port 'gpiochip9'");
	refuses("port=missing,pin=0", "There is no GPIO port 'missing'");
	refuses("port=watchdog,pin=0", "There is no GPIO port 'watchdog'");
	refuses("port=../gpiochip0,pin=0", "There is no GPIO port '../gpiochip0'");
	refuses("port=,pin=0", "There is no GPIO port ''");
	refuses("port=soc,pin=4", "The port 'soc' does not have pin 4");
	refuses("port=gpiochip0,pin=4294967295", "The port 'gpiochip0' does not have pin 4294967295");
	refuses("port=expander,pin=0",
		"There are 2 GPIO ports 'expander'. Use the name of the device, such as gpiochip0");
	refuses("name=missing", "This board does not have a pin with the name 'missing'");
	refuses("name=", "This board does not have a pin with the name ''");
	refuses("name=SAME", "There are 2 pins with the name 'SAME'. Use the options port and pin");
	refuses("name=TWICE", "There are 2 pins with the name 'TWICE'. Use the options port and pin");

	/* A computer without pins */

	TEST_ASSERT_EQUAL_INT(0, system("rm -rf " OCRE_LINUX_DEV));
	refuses("name=led0", "This board does not have a pin with the name 'led0'");
	refuses("port=gpiochip0,pin=0", "There is no GPIO port 'gpiochip0'");
}

static void test_permission(void)
{
	denied = DEV "gpiochip1";

	/* What is in the other chips can be used */

	TEST_ASSERT_TRUE(mounted_create("gpio,name=led0"));
	mounted_destroy();

	/* This one could be in the chip that cannot be opened */

	refuses("name=button", "Cannot use '" DEV "gpiochip1': Permission denied");
	refuses("port=missing,pin=0", "Cannot use '" DEV "gpiochip1': Permission denied");
	refuses("port=gpiochip1,pin=0", "Cannot use '" DEV "gpiochip1': Permission denied");
}

static void test_flags(void)
{
	static const struct {
		const char *options;
		uint64_t flags;
	} cases[] = {
		{"", GPIO_V2_LINE_FLAG_INPUT},
		{",out", GPIO_V2_LINE_FLAG_OUTPUT},
		{",out,low", GPIO_V2_LINE_FLAG_OUTPUT | GPIO_V2_LINE_FLAG_ACTIVE_LOW},
		{",pull=down", GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_BIAS_PULL_DOWN},
		{",low,pull=up,edge=rising", GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_ACTIVE_LOW |
						     GPIO_V2_LINE_FLAG_BIAS_PULL_UP | GPIO_V2_LINE_FLAG_EDGE_RISING},
		{",edge=falling", GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_EDGE_FALLING},
		{",edge=both",
		 GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_EDGE_RISING | GPIO_V2_LINE_FLAG_EDGE_FALLING},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char device[96];

		snprintf(device, sizeof(device), "gpio,port=gpiochip0,pin=0%s", cases[i].options);
		TEST_ASSERT_TRUE_MESSAGE(mounted_create(device), device);
		TEST_ASSERT_EQUAL_HEX64_MESSAGE(cases[i].flags, chips[0].lines[0].flags, device);
		mounted_destroy();
	}
}

/* The kernel only knows the name of a line. So the rest is in the options, as with a port. */
static void test_options_with_name(void)
{
	TEST_ASSERT_TRUE(mounted_create("gpio,name=button,low,pull=up,edge=falling"));
	TEST_ASSERT_EQUAL_HEX64(GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_ACTIVE_LOW |
					GPIO_V2_LINE_FLAG_BIAS_PULL_UP | GPIO_V2_LINE_FLAG_EDGE_FALLING,
				chips[1].lines[3].flags);
	mounted_destroy();
	TEST_ASSERT_TRUE(mounted_create("gpio,name=led0,low,out"));
	TEST_ASSERT_EQUAL_HEX64(GPIO_V2_LINE_FLAG_OUTPUT | GPIO_V2_LINE_FLAG_ACTIVE_LOW, chips[0].lines[1].flags);
	mounted_destroy();

	refuses("name=led0,low=1", "The pin is given by name=NAME, or by port=LABEL, pin=NUMBER, low and pull=up|down");
	refuses("name=led0,pull=left", "Invalid value for the option 'pull': 'left'");
	refuses("name=led0,port=soc", "The option 'port' is not possible together with name");
	refuses("name=led0,pin=1", "The option 'pin' is not possible together with name");
}

static void test_busy(void)
{
	refuses("name=ACT", "Pin 3 of 'gpiochip0' is in use by 'heartbeat'");

	/* The kernel does not always tell a name */

	refuses("port=gpiochip1,pin=1", "Pin 1 of 'gpiochip1' is in use by 'the kernel'");

	TEST_ASSERT_TRUE(mounted_create("gpio,name=led0,out"));
	refuses("name=led0,out", "A container already has pin 1 of 'gpiochip0'");
	refuses("port=gpiochip4,pin=1", "A container already has pin 1 of 'gpiochip0'");

	/* The other pins of the chip are free */

	struct ocre_vfs *other = ocre_vfs_create((const char *[]){"/x=gpio,name=GPIO0", NULL}, NULL, NULL, NULL);

	TEST_ASSERT_NOT_NULL(other);
	ocre_vfs_destroy(other);
}

static void test_refused_by_kernel(void)
{
	static const int old[] = {EINVAL, ENOTTY};

	for (int i = 0; i < 2; i++) {
		old_errno = old[i];
		refuses("name=led0", "The driver 'gpio' needs Linux 5.10 or newer");
		refuses("port=gpiochip0,pin=1", "The driver 'gpio' needs Linux 5.10 or newer");
	}

	/* The chip was removed just now */

	old_errno = ENODEV;
	refuses("port=gpiochip0,pin=1", "Cannot mount '/f=gpio,port=gpiochip0,pin=1': No such device");
	old_errno = 0;

	/* It has no interrupts */

	request_error = ENXIO;
	refuses("name=led0,edge=both", "Failed to configure pin 1 of 'gpiochip0': No such device or address");
	request_error = 0;
	mounted_create_no_memory("gpio,name=led0,edge=both");
}

static int read_text(struct ocre_vfs_file *file, char *text)
{
	const int size = (int)ocre_vfs_read(file, text, 3, 0, true, NULL);

	text[size > 0 ? size : 0] = '\0';

	return size;
}

static void test_levels(void)
{
	struct ocre_vfs_file *file;
	char text[4];

	TEST_ASSERT_TRUE(mounted_create("gpio,name=led0,out"));
	TEST_ASSERT_EQUAL_INT(0, mounted_open_path("value", OCRE_VFS_READ | OCRE_VFS_WRITE, false, &file));
	TEST_ASSERT_EQUAL_INT(1, mounted_write(file, "1"));
	TEST_ASSERT_EQUAL_INT(1, chips[0].lines[1].level);
	TEST_ASSERT_EQUAL_INT(6, mounted_write(file, "toggle"));
	TEST_ASSERT_EQUAL_INT(0, chips[0].lines[1].level);
	level_error = EIO;
	TEST_ASSERT_EQUAL_INT(-EIO, mounted_write(file, "1"));
	level_error = 0;
	ocre_vfs_close(file);
	mounted_destroy();

	TEST_ASSERT_TRUE(mounted_create("gpio,name=button"));
	TEST_ASSERT_EQUAL_INT(0, mounted_open_path("value", OCRE_VFS_READ, false, &file));

	for (int level = 0; level < 2; level++) {
		chips[1].lines[3].level = level;
		TEST_ASSERT_EQUAL_INT(2, read_text(file, text));
		TEST_ASSERT_EQUAL_STRING(level ? "1\n" : "0\n", text);
	}

	level_error = EIO;
	TEST_ASSERT_EQUAL_INT(-EIO, read_text(file, text));
	ocre_vfs_close(file);
}

static int wait_for_edge(void *file)
{
	char text[2];
	const int size = (int)ocre_vfs_read(file, text, sizeof(text), 0, false, NULL);

	return size == 2 ? text[0] : size;
}

static void test_changes(void)
{
	struct ocre_vfs_file *file;
	struct fake_line *line = &chips[1].lines[3];
	struct worker worker;
	char text[4];

	TEST_ASSERT_TRUE(mounted_create("gpio,name=button,edge=both"));
	TEST_ASSERT_EQUAL_INT(0, mounted_open_path("edge", OCRE_VFS_READ, false, &file));
	TEST_ASSERT_EQUAL_INT(-EAGAIN, read_text(file, text));

	/* The file descriptor of the line wakes it up */

	worker_start(&worker, wait_for_edge, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	change(line, 1, 1);
	TEST_ASSERT_EQUAL_INT('1', worker_join(&worker));

	/* As many as the kernel keeps are one */

	change(line, 0, 16);
	TEST_ASSERT_EQUAL_INT(2, read_text(file, text));
	TEST_ASSERT_EQUAL_STRING("0\n", text);
	TEST_ASSERT_EQUAL_INT(-EAGAIN, read_text(file, text));

	/* The chip is unplugged. Then the line can always be read, and who waits gets an error. */

	worker_start(&worker, wait_for_edge, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	level_error = ENODEV;
	close(line->pipe);
	line->pipe = 0;
	TEST_ASSERT_EQUAL_INT(-ENODEV, worker_join(&worker));
	ocre_vfs_close(file);
}

/* The devices of a container that does not run. Nothing is requested for this. */

static void test_conflict(void)
{
	static const struct {
		const char *one, *other;
		const char *reason; /* NULL if there is none */
	} cases[] = {
		/* The same pin */
		{"port=gpiochip0,pin=1,out", "port=gpiochip0,pin=1", "A container already has pin 1 of 'gpiochip0'"},
		{"port=soc,pin=1", "port=gpiochip0,pin=1,edge=both", "A container already has pin 1 of 'gpiochip0'"},
		{"port=gpiochip4,pin=1", "name=led0", "A container already has pin 1 of 'gpiochip0'"},
		/* Also while somebody else has it */
		{"name=ACT", "port=soc,pin=3,low,pull=up", "A container already has pin 3 of 'gpiochip0'"},
		/* Others */
		{"port=gpiochip0,pin=1", "port=gpiochip0,pin=2", NULL},
		{"port=gpiochip0,pin=1", "port=gpiochip1,pin=1", NULL},
		/* One of them does not exist now, or not only once */
		{"name=led0", "port=gpiochip9,pin=1", NULL},
		{"name=led0", "name=missing", NULL},
		{"port=missing,pin=1", "port=missing,pin=1", NULL},
		{"port=expander,pin=1", "port=expander,pin=1", NULL},
		/* It is wrong */
		{"name=led0", "port=gpiochip0", NULL},
		{"name=led0,pin=1", "name=led0", NULL},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char one[96], other[96];
		struct ocre_error error = {0};

		snprintf(one, sizeof(one), "/a=gpio,%s", cases[i].one);
		snprintf(other, sizeof(other), "/b=gpio,%s", cases[i].other);

		/* There can be other devices before it, and some of them are not for this driver, or cannot be used */

		const char *devices[] = {"/n=null", one, NULL};
		const char *others[] = {"/n=null", "wrong", "/w=missing,name=led0", other, NULL};

		TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i].reason ? -EBUSY : 0, ocre_vfs_conflict(devices, others, &error),
					      cases[i].one);
		TEST_ASSERT_EQUAL_STRING(cases[i].reason, error.text);
		ocre_error_clear(&error);
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_find);
	RUN_TEST(test_permission);
	RUN_TEST(test_flags);
	RUN_TEST(test_options_with_name);
	RUN_TEST(test_busy);
	RUN_TEST(test_refused_by_kernel);
	RUN_TEST(test_levels);
	RUN_TEST(test_changes);
	RUN_TEST(test_conflict);

	return UNITY_END();
}
