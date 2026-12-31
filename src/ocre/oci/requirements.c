/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>
#include <ocre/platform/config.h>
#include <ocre/platform/memory.h>

#include "../../common/version.h"
#include "../util/string_array.h"
#include "files.h"
#include "needs.h"
#include "requirements.h"

#ifdef CONFIG_OCRE_VFS
#include <ocre/vfs.h>

#include "../../vfs/vfs_container.h"
#endif

/* What a user can give for a protocol. "@" is the path. The words of the need come after it if "words" is set. */
static const struct {
	const char *protocol;
	const char *example;
	bool words;
} examples[] = {
	{"connection", "-D @=tcp_client,dst=HOST,port=PORT", false},
	{"server", "-D @=tcp_server,port=PORT", false},
	{"packets", "-D @=stream,name=NAME,packet", false},
	{"packet-server", "-D @=stream,name=NAME,packet,server", false},
	{"network", "-D @=net", false},
	{"topic", "-D @=messages,topic=NAME", true},
	{"topics", "-D @=messages", true},
	{"pin", "-D @=gpio,name=PIN", true},
	{"registers", "-D @=mmio,addr=ADDRESS,size=SIZE", true},
	{"file", "-v /FILE:@", true},
	{"directory", "-v VOLUME:@", true},
	{"device", "-v /dev/DEVICE:@", true},
};

/* The state while the needs are compared */
struct check {
	const struct ocre_oci_given *given;
	struct ocre_oci_requirements *requirements;
	bool *missing; /* One for each need */
	bool failed;   /* Something that is required is missing */
};

/* It is not on the stack, which is small on some devices. NULL if it is empty. */
struct line {
	char *text;
	size_t len;
	bool failed; /* There was not enough memory for all of it */
};

static void add(struct line *line, const char *format, ...) __attribute__((format(printf, 2, 3)));

static void add(struct line *line, const char *format, ...)
{
	va_list args;

	va_start(args, format);
	const int len = vsnprintf(NULL, 0, format, args);
	va_end(args);

	char *longer = len < 0 || line->failed ? NULL : realloc(line->text, line->len + len + 1);

	if (!longer) {
		line->failed = true;
		return;
	}

	va_start(args, format);
	vsnprintf(longer + line->len, len + 1, format, args);
	va_end(args);
	line->text = longer;
	line->len += len;
}

static const char *get_text(const struct line *line)
{
	return line->text ? line->text : "";
}

static void add_escaped(struct line *line, const char *text, const char *special)
{
	for (; *text; text++) {
		add(line, "%s%c", strchr(special, *text) ? "\\" : "", *text);
	}
}

static const char *find(const char *const *list, const char *text)
{
	for (; list && *list; list++) {
		if (!strcmp(*list, text)) {
			return *list;
		}
	}

	return NULL;
}

static bool has_word(const struct ocre_oci_need *need, const char *word)
{
	return find((const char *const *)need->words, word);
}

/* Compare the escaped path of a device with a path. Returns the rest of the device if it is the same path or one above
 * it, and NULL if not.
 */
static const char *compare_path(const char *device, const char *path, bool *above)
{
	const char *start = path;

	for (; *device != '='; device++, path++) {
		device += *device == '\\' ? 1 : 0;

		if (*device != *path) {
			return NULL;
		}
	}

	/* Everything is below "/" */

	*above = *path == '/' || (path == start + 1 && *path);

	return !*path || *above ? device : NULL;
}

/* If a directory of the host is above the path, the file can be there. Nobody can know this now. */
static bool has_path(const struct check *check, const char *path, bool of_host)
{
#ifdef CONFIG_OCRE_VFS_NET
	/* The short form of "-D /net=net" */

	if (!strcmp(path, "/net") && find(check->given->capabilities, "networking")) {
		return true;
	}
#endif

	for (const char *const *device = check->given->devices; device && *device; device++) {
		bool above = false;
		const char *driver = compare_path(*device, path, &above);

		if (driver && (!above || (of_host && !strncmp(driver, "=bind,", strlen("=bind,"))))) {
			return true;
		}
	}

	return false;
}

/* The files of the image are over the root directory of the container, but not over its volumes */
static bool is_in_image(const struct check *check, const char *path)
{
	char name[OCRE_OCI_MAX_NEED_SIZE + 1];
	const size_t len = strcspn(path + 1, "/");

	if (!check->given->files || !len || len >= sizeof(name)) {
		return false;
	}

	for (const char *const *volume = check->given->volumes; volume && *volume; volume++) {
		const size_t volume_len = strlen(*volume);

		if (!strncmp(*volume, path, volume_len) && (!path[volume_len] || path[volume_len] == '/')) {
			return false;
		}
	}

	memcpy(name, path + 1, len);
	name[len] = '\0';

	return ocre_oci_files_find(check->given->files, name);
}

/* Nobody has to give a file of the image if the program only reads it */
static bool has_file(const struct check *check, const struct ocre_oci_need *need)
{
	const bool is_directory = !strcmp(need->protocol, "directory");

	if ((!is_directory && strcmp(need->protocol, "file")) || !has_word(need, "ro") || !check->given->files) {
		return false;
	}

	const struct ocre_oci_file *file = ocre_oci_files_find(check->given->files, need->subject);

	return file && (file->type == OCRE_OCI_DIRECTORY) == is_directory;
}

/* The root directory of the container does not count where the image has files */
static bool has_only_root(const struct check *check, const char *path)
{
	for (const char *const *device = check->given->devices; device && *device; device++) {
		bool above;

		if (strncmp(*device, "/=", strlen("/=")) && compare_path(*device, path, &above)) {
			return false;
		}
	}

	return true;
}

static bool has_mount(const struct check *check, const struct ocre_oci_need *need)
{
	if (has_only_root(check, need->subject)) {
		if (has_file(check, need)) {
			return true;
		}

		if (is_in_image(check, need->subject)) {
			return false;
		}
	}

	return has_path(check, need->subject,
			!strcmp(need->protocol, "file") || !strcmp(need->protocol, "directory") ||
				!strcmp(need->protocol, "device"));
}

static bool has_variable(const struct check *check, const char *name)
{
	const size_t len = strlen(name);

	for (const char *const *variable = check->given->environment; variable && *variable; variable++) {
		if (!strncmp(*variable, name, len) && (*variable)[len] == '=') {
			return true;
		}
	}

	return false;
}

/* The memory of a small device can be in many pieces, so only an allocation tells if it is enough */
static bool has_memory(const struct check *check, uint64_t size)
{
#ifdef __linux__
	(void)check;
	(void)size;

	return true;
#else
	if (size > SIZE_MAX) {
		return false;
	}

	void *program = ocre_platform_malloc(check->given->program_size + 1);
	void *memory = ocre_platform_malloc((size_t)size);
	const bool enough = program && memory;

	ocre_platform_free(memory);
	ocre_platform_free(program);

	return enough;
#endif
}

/* The parser has already checked that this is a version */
static bool has_version(const char *needed)
{
	const char *own = OCRE_VERSION_STRING;

	for (int i = 0; i < 3; i++) {
		char *own_end;
		char *needed_end;
		const unsigned long a = strtoul(own, &own_end, 10);
		const unsigned long b = strtoul(needed, &needed_end, 10);

		if (a != b) {
			return a > b;
		}

		own = own_end + (*own_end == '.');
		needed = needed_end + (*needed_end == '.');
	}

	return true;
}

static bool is_there(const struct check *check, const struct ocre_oci_need *need)
{
	switch (need->kind) {
		case OCRE_OCI_NEED_MOUNT:
			return has_mount(check, need);
		case OCRE_OCI_NEED_ENV:
			return has_variable(check, need->subject);
		case OCRE_OCI_NEED_CAPABILITY:
			return find(check->given->capabilities, need->subject);
		case OCRE_OCI_NEED_MEMORY:
			return has_memory(check, need->size);
		case OCRE_OCI_NEED_OCRE:
			return has_version(need->subject);
		default:
			return false;
	}
}

/* The third column of the list, such as "pin,out". The second one is the subject. */
static void add_kind(struct line *line, const struct ocre_oci_need *need)
{
	add(line, "%s", need->kind == OCRE_OCI_NEED_MOUNT ? need->protocol : need->key);

	for (const char **word = need->words; word && *word; word++) {
		add(line, ",%s", *word);
	}
}

static int add_line(char ***list, struct line *line)
{
	const int rc = line->failed ? -1 : ocre_util_string_array_append(list, get_text(line));

	free(line->text);

	return rc;
}

static int add_warning(struct check *check, const struct ocre_oci_need *need)
{
	struct line line = {0};

	if (!need->known) {
		add(&line, "This Ocre does not know '");
		add_kind(&line, need);
		add(&line, "', which the image can also use ('%s')", need->name);
	} else {
		add(&line, "The image can also use '%s': %s, ", need->name, need->subject);
		add_kind(&line, need);
	}

	return add_line(&check->requirements->warnings, &line);
}

/* Compare the text up to one of the delimiters with a word, without the '\\' that can be before each character. Returns
 * the delimiter, or the end of the text. */
static const char *compare_word(const char *text, const char *delimiters, const char *word, bool *same)
{
	*same = true;

	while (*text && !strchr(delimiters, *text)) {
		text += text[0] == '\\' && text[1] ? 1 : 0;
		*same = *same && *word && *word == *text;
		word += *same ? 1 : 0;
		text++;
	}

	*same = *same && !*word;

	return text;
}

/* Tell if the option "ro" of the driver "bind" is there, which can also be "ro=" */
static bool has_option_ro(const char *driver)
{
	bool same;
	const char *text = compare_word(driver + 1, ",", "bind", &same);

	if (!same) {
		return false;
	}

	while (*text) {
		bool ignored;

		text = compare_word(text + 1, "=,", "ro", &same);
		if (same) {
			return true;
		}

		text = *text == '=' ? compare_word(text, ",", "", &ignored) : text;
	}

	return false;
}

/* Tell if what is mounted for this path is read-only. The mount with the longest path counts. */
static bool is_read_only(const struct check *check, const char *path)
{
	size_t longest = 0;
	bool read_only = false;

	for (const char *const *device = check->given->devices; device && *device; device++) {
		bool above;
		const char *driver = compare_path(*device, path, &above);

		if (driver && (size_t)(driver - *device) > longest) {
			longest = driver - *device;
			read_only = has_option_ro(driver);
		}
	}

	return read_only;
}

/* A program that has a volume wants to write there */
static int add_volume_warnings(struct check *check)
{
	for (const char *const *volume = check->given->volumes; volume && *volume; volume++) {
		struct line line = {0};

		if (is_read_only(check, *volume)) {
			add(&line, "The container cannot write in '%s', because it is mounted with 'ro'", *volume);
		} else if (!has_path(check, *volume, true)) {
			add(&line, "The container cannot write in '%s'. Use '-v NAME:%s', or '-k filesystem'", *volume,
			    *volume);
		} else {
			continue;
		}

		if (add_line(&check->requirements->warnings, &line)) {
			return -1;
		}
	}

	return 0;
}

#ifdef CONFIG_OCRE_VFS
/* For example, there could be no good random numbers. Then this is the same as if there was no driver. */
static bool can_mount(const char *device)
{
	struct ocre_vfs *vfs = ocre_vfs_create((const char *const[]){device, NULL}, NULL, NULL, NULL);

	if (!vfs) {
		return false;
	}

	ocre_vfs_destroy(vfs);

	return true;
}
#endif

/* A file that gives nothing from outside. Nobody has to allow it. Returns 1 if there is none, and negative on failure.
 */
static int add_automatic(struct check *check, const struct ocre_oci_need *need)
{
#ifdef CONFIG_OCRE_VFS
	const struct ocre_vfs_driver *driver;
	char *const *other;

	if (need->kind != OCRE_OCI_NEED_MOUNT || need->words[0]) {
		return 1;
	}

	for (unsigned int i = 0; (driver = ocre_vfs_driver_for(need->protocol, i)); i++) {
		if (driver->flags & OCRE_VFS_REACHES_NOTHING) {
			struct line device = {0};

			add_escaped(&device, need->subject, "=,\\");
			add(&device, "=%s", driver->name);

			/* Two needs can be the same file */

			for (other = check->requirements->devices; !device.failed && other && *other; other++) {
				if (!strcmp(*other, device.text)) {
					free(device.text);
					return 0;
				}
			}

			if (!device.failed && !can_mount(device.text)) {
				free(device.text);
				continue;
			}

			return add_line(&check->requirements->devices, &device);
		}
	}
#else
	(void)check;
	(void)need;
#endif

	return 1;
}

static size_t widest(size_t width, const char *text)
{
	const size_t len = strlen(text);

	return len > width ? len : width;
}

static void explain_one(const struct ocre_oci_need *need, const size_t widths[3], struct ocre_error *error)
{
	struct line kind = {0};

	add_kind(&kind, need);

	/* Without the last column, there are no spaces at the end */

	ocre_error_add_line(error, "  %-*s   %-*s   %-*s%s%s", (int)widths[0], need->name, (int)widths[1],
			    need->subject, need->about ? (int)widths[2] : 0, get_text(&kind), need->about ? "   " : "",
			    need->about ? need->about : "");
	free(kind.text);
}

/* The table with everything that is missing. The columns are as wide as their longest text. */
static void explain(const struct check *check, const struct ocre_oci_need *needs, size_t count,
		    struct ocre_error *error)
{
	size_t widths[3] = {0};

	for (size_t i = 0; i < count; i++) {
		if (check->missing[i]) {
			struct line kind = {0};

			add_kind(&kind, &needs[i]);
			widths[0] = widest(widths[0], needs[i].name);
			widths[1] = widest(widths[1], needs[i].subject);
			widths[2] = widest(widths[2], get_text(&kind));
			free(kind.text);
		}
	}

	ocre_error_set(error, OCRE_ERROR_FAILED, "The image needs more than what was given.");

	for (int optional = 0; optional < 2; optional++) {
		bool title = optional;

		for (size_t i = 0; i < count; i++) {
			if (!check->missing[i] || needs[i].optional != optional) {
				continue;
			}

			if (title) {
				ocre_error_add_line(error, "Optional:");
				title = false;
			}

			explain_one(&needs[i], widths, error);
		}
	}
}

/* The option for the command. Returns false if there is none that helps. */
static bool add_option(struct line *line, const struct ocre_oci_need *need)
{
	if (need->kind == OCRE_OCI_NEED_ENV) {
		add(line, "-e %s=VALUE", need->subject);
		return true;
	}

	if (need->kind == OCRE_OCI_NEED_CAPABILITY) {
		add(line, "-k %s", need->subject);
		return true;
	}

	if (need->kind != OCRE_OCI_NEED_MOUNT) {
		return false;
	}

	for (size_t i = 0; i < sizeof(examples) / sizeof(examples[0]); i++) {
		if (strcmp(examples[i].protocol, need->protocol)) {
			continue;
		}

		const bool volume = examples[i].example[1] == 'v';
		const char *at = strchr(examples[i].example, '@');

		add(line, "%.*s", (int)(at - examples[i].example), examples[i].example);
		add_escaped(line, need->subject, volume ? "" : "=,\\");
		add(line, "%s", at + 1);

		for (const char **word = need->words; examples[i].words && *word; word++) {
			/* The driver "gpio" wants to know which one */

			add(line, "%s%s%s", volume ? ":" : ",", *word, strcmp(*word, "edge") ? "" : "=both");
		}

		return true;
	}

#ifdef CONFIG_OCRE_VFS
	const struct ocre_vfs_driver *driver = ocre_vfs_driver_for(need->protocol, 0);

	if (driver) {
		add(line, "-D ");
		add_escaped(line, need->subject, "=,\\");
		add(line, "=%s", driver->name);
		return true;
	}
#endif

	return false;
}

/* The user copies this to a shell. Most values need no quotes there. */
static void add_value(struct line *line, const char *text)
{
	if (!text[strcspn(text, " \t\n\\\"'`$&|;<>()*?[]#~!{}")]) {
		add(line, "%s", text);
		return;
	}

	add(line, "'");

	for (; *text; text++) {
		if (*text == '\'') {
			add(line, "'\\''");
		} else {
			add(line, "%c", *text);
		}
	}

	add(line, "'");
}

static void add_example(const struct check *check, const struct ocre_oci_need *needs, size_t count,
			struct ocre_error *error)
{
	bool any = false;
	struct line command = {0};

	add(&command, "  ocre run ");

	for (size_t i = 0; i < count; i++) {
		struct line option = {0};

		if (check->missing[i] && !needs[i].optional && add_option(&option, &needs[i])) {
			/* It is a letter, and what comes after it */

			const char *text = option.failed ? "-D " : option.text;

			add(&command, "%.3s", text);
			add_value(&command, text + 3);
			add(&command, " ");
			command.failed |= option.failed;
			any = true;
		}

		free(option.text);
	}

	if (any && !command.failed) {
		ocre_error_add_line(error, "For example:");
		ocre_error_add_line(error, "%s%s", command.text, check->given->image);
	}

	free(command.text);
}

/* Read the needs, without the ones that are switched off. Returns how many, or negative on failure. */
static int read_needs(const char *const *texts, const struct ocre_oci_given *given, struct ocre_oci_need *needs,
		      struct ocre_error *error)
{
	int count = 0;
	const bool none = find(given->no_needs, "all");

	/* A mistake must not stay hidden */

	for (const char *const *name = given->no_needs; name && *name; name++) {
		bool found = !strcmp(*name, "all");
		const size_t len = strlen(*name);

		for (const char *const *text = texts; !found && text && *text; text++) {
			found = !strncmp(*text, *name, len) && (*text)[len] == '=';
		}

		if (!found) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The image has no need '%s'", *name);
			return -1;
		}
	}

	for (; !none && texts && *texts; texts++) {
		char name[64];
		const size_t len = strcspn(*texts, "=");

		snprintf(name, sizeof(name), "%.*s", (int)len, *texts);

		if (find(given->no_needs, name)) {
			continue;
		}

		const int rc = ocre_oci_need_parse(name, (*texts)[len] ? *texts + len + 1 : "", &needs[count], error);

		if (rc < 0) {
			while (count) {
				ocre_oci_need_free(&needs[--count]);
			}

			return -1;
		}

		count += !rc;
	}

	return count;
}

int ocre_oci_requirements_check(const char *const *texts, const struct ocre_oci_given *given,
				struct ocre_oci_requirements *requirements, struct ocre_error *error)
{
	int ret = -1;
	size_t max = 0;
	struct check check = {.given = given, .requirements = requirements};

	*requirements = (struct ocre_oci_requirements){0};

	while (texts && texts[max]) {
		max++;
	}

	struct ocre_oci_need *needs = calloc(max + 1, sizeof(*needs));

	check.missing = calloc(max + 1, sizeof(*check.missing));

	if (!needs || !check.missing) {
		free(needs);
		goto no_memory;
	}

	requirements->needs = needs;

	const int count = read_needs(texts, given, needs, error);

	if (count < 0) {
		goto finish;
	}

	requirements->count = count;

	for (int i = 0; i < count; i++) {
		const struct ocre_oci_need *need = &needs[i];

		if (!need->known && !need->optional) {
			struct line kind = {0};

			add_kind(&kind, need);
			ocre_error_set(error, OCRE_ERROR_FAILED,
				       "The image needs a newer Ocre: it does not know %s'%s' ('%s')",
				       need->kind == OCRE_OCI_NEED_MOUNT ? "the protocol " : "", get_text(&kind),
				       need->name);
			free(kind.text);
			goto finish;
		}

		if (need->known && is_there(&check, need)) {
			continue;
		}

		const int rc = need->known ? add_automatic(&check, need) : 1;

		if (rc < 0) {
			goto no_memory;
		}

		check.missing[i] = rc;
		check.failed = check.failed || (rc && !need->optional);
	}

	for (int i = 0; i < count && !check.failed; i++) {
		if (check.missing[i] && add_warning(&check, &needs[i])) {
			goto no_memory;
		}
	}

	if (!check.failed && add_volume_warnings(&check)) {
		goto no_memory;
	}

	if (check.failed) {
		explain(&check, needs, count, error);
		add_example(&check, needs, count, error);
	} else {
		ret = 0;
	}

	goto finish;

no_memory:
	ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");

finish:
	free(check.missing);

	return ret;
}

void ocre_oci_requirements_clear(struct ocre_oci_requirements *requirements)
{
	for (size_t i = 0; i < requirements->count; i++) {
		ocre_oci_need_free(&requirements->needs[i]);
	}

	free(requirements->needs);
	ocre_util_string_array_free(requirements->devices);
	ocre_util_string_array_free(requirements->warnings);
	*requirements = (struct ocre_oci_requirements){0};
}
