/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/ipc/protocol.h>

#define MAGIC	       "ocre "

/* Longer than the first line of any message that we know */
#define FIRST_LINE_MAX 128

/* The same table is in docs/how-it-works/ControlProtocol.md. A test compares them. */
static const struct ocre_ipc_info requests[OCRE_IPC_REQUEST_COUNT] = {
	[OCRE_IPC_NONE] = {"none", {NULL}, 0, false, false},
	[OCRE_IPC_INFO] = {"info", {NULL}, 0, false, false},
	[OCRE_IPC_CONTAINERS] = {"containers", {"id"}, 0, false, false},
	[OCRE_IPC_CREATE] = {"create",
			     {"image", "id", "runtime", "entrypoint", "detached=1", "auto_remove=1", "interactive=1",
			      "restart", "arg*", "env*", "capability*", "mount*", "device*", "no_need*"},
			     1,
			     false,
			     false},
	[OCRE_IPC_START] = {"start",
			    {"id", "direct_stdin=1", "direct_stdout=1", "direct_stderr=1", "keep=1", "streams=inside",
			     "terminal_stdout=1", "terminal_stderr=1"},
			    1,
			    true,
			    true},
	[OCRE_IPC_WAIT] = {"wait", {"id"}, 1, false, true},
	/* These can wait too, but they are never refused because of this: if too many others wait, this is how a user
	 * ends the containers that they wait for. */
	[OCRE_IPC_STOP] = {"stop", {"id", "wait"}, 1, false, false},
	[OCRE_IPC_KILL] = {"kill", {"id", "wait"}, 1, false, false},
	[OCRE_IPC_PAUSE] = {"pause", {"id"}, 1, false, false},
	[OCRE_IPC_UNPAUSE] = {"unpause", {"id"}, 1, false, false},
	[OCRE_IPC_REMOVE] = {"remove", {"id"}, 1, false, false},
	[OCRE_IPC_ATTACH] = {"attach", {"id", "terminal=1", "keys", "streams=inside"}, 1, true, true},
	[OCRE_IPC_LOGS] = {"logs", {"id", "follow=1", "streams=inside"}, 1, true, true},
	[OCRE_IPC_IMAGES] = {"images", {"name"}, 0, false, false},
	[OCRE_IPC_INSPECT_IMAGE] = {"inspect_image", {"name"}, 1, false, false},
	[OCRE_IPC_PULL] = {"pull",
			   {"name", "platform", "plain_http=1", "if_registry=1", "streams=inside", "terminal_stderr=1"},
			   1,
			   true,
			   true},
	[OCRE_IPC_LOAD] = {"load", {"name", "url", "platform", "streams=inside", "terminal_stderr=1"}, 0, true, true},
	[OCRE_IPC_SAVE] = {"save", {"name*", "streams=inside"}, 1, true, true},
	[OCRE_IPC_TAG_IMAGE] = {"tag_image", {"name", "new_name"}, 2, false, false},
	[OCRE_IPC_REMOVE_IMAGE] = {"remove_image", {"name"}, 1, false, false},
	[OCRE_IPC_PRUNE_IMAGES] = {"prune_images", {"all=1", "dry_run=1"}, 0, false, false},
	[OCRE_IPC_VOLUMES] = {"volumes", {NULL}, 0, false, false},
	[OCRE_IPC_REMOVE_VOLUME] = {"remove_volume", {"name"}, 1, false, false},
	[OCRE_IPC_LOGIN] = {"login", {"registry", "user", "password"}, 3, false, true},
	[OCRE_IPC_LOGOUT] = {"logout", {"registry"}, 1, false, false},
};

/* What a program can use to know why a request was not served. They are also in the page. */
static const char *const reasons[] = {
	[OCRE_IPC_OK] = "",
	[OCRE_IPC_ERROR_MALFORMED] = "malformed",
	[OCRE_IPC_ERROR_VERSION] = "version",
	[OCRE_IPC_ERROR_UNKNOWN_REQUEST] = "unknown_request",
	[OCRE_IPC_ERROR_UNKNOWN_FIELD] = "unknown_field",
	[OCRE_IPC_ERROR_TOO_LARGE] = "too_large",
	[OCRE_IPC_ERROR_BUSY] = "busy",
	[OCRE_IPC_ERROR_CLOSING] = "closing",
	[OCRE_IPC_ERROR_NOT_FOUND] = "not_found",
	[OCRE_IPC_ERROR_EXISTS] = "exists",
	[OCRE_IPC_ERROR_IN_USE] = "in_use",
	[OCRE_IPC_ERROR_NOT_RUNNING] = "not_running",
	[OCRE_IPC_ERROR_FAILED] = "failed",
};

const struct ocre_ipc_info *ocre_ipc_get_info(enum ocre_ipc_request request)
{
	return &requests[request];
}

void ocre_ipc_clear(struct ocre_ipc_message *message)
{
	free(message->fields);

	*message = (struct ocre_ipc_message){0};
}

void ocre_ipc_add(struct ocre_ipc_message *message, const char *name, const char *value)
{
	if (!value) {
		return;
	}

	const size_t size = strlen(name) + strlen("=") + strlen(value) + 1;

	char *fields = realloc(message->fields, message->size + size);
	if (!fields) {
		message->failed = true;
		return;
	}

	snprintf(fields + message->size, size, "%s=%s", name, value);
	message->fields = fields;
	message->size += size;
}

const char *ocre_ipc_next(const struct ocre_ipc_message *message, const char *field)
{
	field = field ? field + strlen(field) + 1 : message->fields;

	return field && field < message->fields + message->size ? field : NULL;
}

const char *ocre_ipc_get(const struct ocre_ipc_message *message, const char *name)
{
	const char *field = NULL;
	const char *value = NULL;

	while (!value && (field = ocre_ipc_next(message, field))) {
		value = ocre_ipc_value(field, name);
	}

	return value;
}

enum ocre_ipc_error ocre_ipc_encode(const struct ocre_ipc_message *message, bool answer, char **data, size_t *len)
{
	static const struct ocre_ipc_message failure = {.error = OCRE_IPC_ERROR_FAILED};

	/* Without one of its fields, it would tell something else */

	if (answer && message->failed) {
		message = &failure;
	}

	/* The longest message is the one where each byte needs a '\' */

	char *out = message->failed ? NULL : malloc(FIRST_LINE_MAX + 2 * message->size);
	if (!out) {
		return OCRE_IPC_ERROR_FAILED;
	}

	const char *type = !answer ? requests[message->request].name : message->error ? "error " : "ok";

	size_t n = snprintf(out, FIRST_LINE_MAX, MAGIC "%d %s%s\n", OCRE_IPC_VERSION, type,
			    answer ? reasons[message->error] : "");

	for (size_t i = 0; i < message->size; i++) {
		const char c = message->fields[i];

		if (c == '\\' || c == '\n') {
			out[n++] = '\\';
		}

		out[n++] = c == '\n' ? 'n' : c == '\0' ? '\n' : c;
	}

	out[n++] = '\n';

	if (!answer && n > OCRE_IPC_REQUEST_MAX) {
		free(out);
		return OCRE_IPC_ERROR_TOO_LARGE;
	}

	*data = out;
	*len = n;

	return OCRE_IPC_OK;
}

size_t ocre_ipc_find_end(const char *data, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		if (data[i] == '\n' && (i == 0 || data[i - 1] == '\n')) {
			return i + 1;
		}
	}

	return 0;
}

/* Make an answer that tells what is wrong with a message */
__attribute__((format(printf, 3, 4))) static enum ocre_ipc_error
refuse(struct ocre_ipc_message *message, enum ocre_ipc_error error, const char *format, ...)
{
	char text[256];
	va_list args;

	/* This can come from the message */

	va_start(args, format);
	vsnprintf(text, sizeof(text), format, args);
	va_end(args);

	ocre_ipc_clear(message);
	message->error = error;
	ocre_ipc_add(message, "message", text);

	return error;
}

/* Read "ocre VERSION TYPE", and get the type, which is the rest of the line */
static enum ocre_ipc_error decode_first_line(char *line, bool answer, struct ocre_ipc_message *message,
					     const char **type)
{
	char *end = NULL;
	const char *digits = line + strlen(MAGIC);

	if (strncmp(line, MAGIC, strlen(MAGIC)) || *digits < '0' || *digits > '9') {
		return refuse(message, OCRE_IPC_ERROR_MALFORMED, "This is not a message of Ocre");
	}

	const unsigned long version = strtoul(digits, &end, 10);

	if (*end != ' ') {
		return refuse(message, OCRE_IPC_ERROR_MALFORMED, "This is not a message of Ocre");
	}

	if (version != OCRE_IPC_VERSION) {
		return refuse(message, OCRE_IPC_ERROR_VERSION,
			      "ocred speaks version %lu of the protocol, and the client speaks version %lu",
			      answer ? version : OCRE_IPC_VERSION, answer ? OCRE_IPC_VERSION : version);
	}

	*type = end + 1;

	return OCRE_IPC_OK;
}

static enum ocre_ipc_error decode_type(const char *type, bool answer, struct ocre_ipc_message *message)
{
	const char *reason = answer && !strncmp(type, "error ", strlen("error ")) ? type + strlen("error ") : NULL;

	if (reason) {
		/* There can be more of them in the future, and then this is what they mean for us */

		message->error = OCRE_IPC_ERROR_FAILED;

		for (int i = 1; i < OCRE_IPC_ERROR_FAILED; i++) {
			if (!strcmp(reason, reasons[i])) {
				message->error = i;
			}
		}

		return OCRE_IPC_OK;
	}

	if (answer) {
		return !strcmp(type, "ok") ? OCRE_IPC_OK
					   : refuse(message, OCRE_IPC_ERROR_MALFORMED, "This is not an answer");
	}

	for (int i = OCRE_IPC_NONE + 1; i < OCRE_IPC_REQUEST_COUNT; i++) {
		if (!strcmp(type, requests[i].name)) {
			message->request = i;
			return OCRE_IPC_OK;
		}
	}

	return refuse(message, OCRE_IPC_ERROR_UNKNOWN_REQUEST, "There is no request '%s'", type);
}

/* The other direction of ocre_ipc_encode() */
static enum ocre_ipc_error decode_fields(const char *data, const char *end, struct ocre_ipc_message *message)
{
	bool in_name = true;

	if (data == end) {
		return OCRE_IPC_OK;
	}

	message->fields = malloc(end - data);
	if (!message->fields) {
		return refuse(message, OCRE_IPC_ERROR_FAILED, "Not enough memory for the message");
	}

	for (; data < end; data++) {
		char c = *data;

		if (c == '\n') {
			if (in_name) {
				return refuse(message, OCRE_IPC_ERROR_MALFORMED, "There is a line without '='");
			}

			c = '\0';
			in_name = true;
		} else if (c == '=') {
			in_name = false;
		} else if (c == '\\' && !in_name) {
			/* There is always another one, because the last one is the end of the line */

			data++;

			if (*data != 'n' && *data != '\\') {
				return refuse(message, OCRE_IPC_ERROR_MALFORMED, "Only 'n' and '\\' can follow a '\\'");
			}

			c = *data == 'n' ? '\n' : '\\';
		}

		message->fields[message->size++] = c;
	}

	return OCRE_IPC_OK;
}

/* Find a field in the table. Returns its position, or negative if the request does not have it. The rule is what comes
 * after its name there.
 */
static int find_field(const struct ocre_ipc_info *info, const char *field, const char **rule)
{
	const size_t len = strcspn(field, "=");

	for (int i = 0; info->fields[i]; i++) {
		if (strcspn(info->fields[i], "=*") == len && !strncmp(info->fields[i], field, len)) {
			*rule = info->fields[i] + len;
			return i;
		}
	}

	return -1;
}

/* So a setting is never lost without a message, for example if the client is newer */
static enum ocre_ipc_error check_fields(struct ocre_ipc_message *message)
{
	unsigned int found = 0;
	const char *rule = NULL;
	const char *field = NULL;
	const struct ocre_ipc_info *info = &requests[message->request];

	while ((field = ocre_ipc_next(message, field))) {
		const int len = strcspn(field, "=");
		const int i = find_field(info, field, &rule);

		if (i < 0) {
			return refuse(message, OCRE_IPC_ERROR_UNKNOWN_FIELD, "The request '%s' has no field '%.*s'",
				      info->name, len, field);
		}

		if (*rule == '=' && strcmp(field + len, rule)) {
			return refuse(message, OCRE_IPC_ERROR_MALFORMED, "The field '%.*s' can only be %s", len, field,
				      rule + 1);
		}

		if (*rule != '*' && (found & (1U << i))) {
			return refuse(message, OCRE_IPC_ERROR_MALFORMED, "The field '%.*s' is there more than once",
				      len, field);
		}

		found |= 1U << i;
	}

	for (int i = 0; i < info->required; i++) {
		if (!(found & (1U << i))) {
			return refuse(message, OCRE_IPC_ERROR_MALFORMED, "The request '%s' needs the field '%s'",
				      info->name, info->fields[i]);
		}
	}

	return OCRE_IPC_OK;
}

enum ocre_ipc_error ocre_ipc_decode(const char *data, size_t len, bool answer, struct ocre_ipc_message *message)
{
	char line[FIRST_LINE_MAX];
	const char *type = NULL;
	enum ocre_ipc_error error;

	*message = (struct ocre_ipc_message){0};

	const char *line_end = memchr(data, '\n', len < sizeof(line) ? len : sizeof(line));
	if (!line_end) {
		return refuse(message, OCRE_IPC_ERROR_MALFORMED, "This is not a message of Ocre");
	}

	memcpy(line, data, line_end - data);
	line[line_end - data] = '\0';

	/* The first line is the same in all the versions, and maybe nothing else */

	if ((error = decode_first_line(line, answer, message, &type))) {
		return error;
	}

	if (!answer && len > OCRE_IPC_REQUEST_MAX) {
		return refuse(message, OCRE_IPC_ERROR_TOO_LARGE, "The request is larger than %d bytes",
			      OCRE_IPC_REQUEST_MAX);
	}

	if (ocre_ipc_find_end(data, len) != len || memchr(data, '\0', len)) {
		return refuse(message, OCRE_IPC_ERROR_MALFORMED,
			      "There is a zero byte in the message, or something after it");
	}

	if ((error = decode_type(type, answer, message)) ||
	    (error = decode_fields(line_end + 1, data + len - 1, message))) {
		return error;
	}

	return answer ? OCRE_IPC_OK : check_fields(message);
}
