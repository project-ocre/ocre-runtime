/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <unistd.h>

#include <zephyr/net/http/parser_url.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/net/http/client.h>
#include <zephyr/net/http/status.h>
#include <zephyr/sys/util.h>

#include <ocre/platform/download.h>

#define OCRE_DOWNLOAD_RESPONSE_BUFFER_SIZE (256)

/* For the complete answer */
#define TIMEOUT_MS			   (60 * MSEC_PER_SEC)

/* If the system crashes, this file is still there, and the next download replaces it. So there is never more than one.
 * The name of an image cannot begin with a dot.
 */
#define TEMPORARY_NAME			   ".download"

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

struct download {
	int fd;
	int messages;
	bool complete; /* We got everything, and it is in the file */
	bool failed;
};

static void message(int fd, const char *format, ...)
{
	char text[128];
	va_list args;

	va_start(args, format);
	int len = vsnprintf(text, sizeof(text), format, args);
	va_end(args);

	if (len > 0) {
		write(fd, text, MIN(len, (int)sizeof(text) - 1));
	}
}

static int write_all(int fd, const uint8_t *data, size_t len)
{
	while (len) {
		ssize_t written = write(fd, data, len);
		if (written <= 0) {
			return -1;
		}

		data += written;
		len -= written;
	}

	return 0;
}

/* The HTTP client ignores the result if this is the last part of the response, so also remember it */
static int response_cb(struct http_response *rsp, enum http_final_call final_data, void *user_data)
{
	struct download *download = user_data;

	if (download->failed) {
		return -1;
	}

	if (rsp->http_status_code != HTTP_200_OK) {
		message(download->messages, "Got invalid HTTP status code %d\n", rsp->http_status_code);
		download->failed = true;
		return -1;
	}

	if (rsp->body_frag_start && write_all(download->fd, rsp->body_frag_start, rsp->body_frag_len)) {
		message(download->messages, "Failed to write file: errno=%d\n", errno);
		download->failed = true;
		return -1;
	}

	download->complete = final_data == HTTP_DATA_FINAL;

	return 0;
}

static int download_file(const char *url, const char *filepath, int messages)
{
	int rc = -1;
	int fd = -1;
	int sock = -1;
	char *hostname = NULL;
	struct addrinfo *res = NULL;
	char *response = NULL;

	/* Parse URL */

	struct http_parser_url parsed_url;
	http_parser_url_init(&parsed_url);
	http_parser_parse_url(url, strlen(url), 0, &parsed_url);

	if (!(parsed_url.field_set & (1 << UF_SCHEMA))) {
		message(messages, "Missing URL schema. Use 'http:// in URL\n");
		goto finish;
	}

	if (!(parsed_url.field_set & (1 << UF_PATH))) {
		message(messages, "Missing URL path. Use 'http://<url>/<path> in URL\n");
		goto finish;
	}

	uint16_t port = 0;
	char port_str[6];

	if (!strncmp("http", url + parsed_url.field_data[UF_SCHEMA].off, parsed_url.field_data[UF_SCHEMA].len)) {
		port = 80;
		strcpy(port_str, "80");
		// } else if (!strncmp("https", url + parsed_url.field_data[UF_SCHEMA].off,
		// 		    parsed_url.field_data[UF_SCHEMA].len)) {
		// 	port = 443;
		// 	strcpy(port_str, "443");
	} else {
		message(messages, "Unsupported URL schema: '%s'\n", url + parsed_url.field_data[UF_SCHEMA].off);
		goto finish;
	}

	if (parsed_url.field_set & (1 << UF_PORT)) {
		if (parsed_url.field_data[UF_PORT].len >= sizeof(port_str)) {
			message(messages, "Invalid port in URL\n");
			goto finish;
		}

		port = parsed_url.port;
		memcpy(port_str, url + parsed_url.field_data[UF_PORT].off, parsed_url.field_data[UF_PORT].len);
		port_str[parsed_url.field_data[UF_PORT].len] = '\0';
	}

	if (!(parsed_url.field_set & (1 << UF_HOST))) {
		message(messages, "Missing URL host. Use 'http://<url> in URL\n");
		goto finish;
	}

	response = malloc(OCRE_DOWNLOAD_RESPONSE_BUFFER_SIZE);
	if (!response) {
		message(messages, "Failed to allocate memory for response buffer\n");
		goto finish;
	}

	/* Resolve hostname */

	hostname = malloc(parsed_url.field_data[UF_HOST].len + 1);
	if (!hostname) {
		message(messages, "Failed to allocate memory for hostname\n");
		goto finish;
	}

	memcpy(hostname, url + parsed_url.field_data[UF_HOST].off, parsed_url.field_data[UF_HOST].len);
	hostname[parsed_url.field_data[UF_HOST].len] = '\0';

	static struct addrinfo hints;
	int st;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	st = getaddrinfo(hostname, port_str, &hints, &res);

	if (st != 0) {
		message(messages, "Unable to resolve address: %s\n", hostname);
		goto finish;
	}

	/* Create file */

	fd = open(filepath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
	if (fd < 0) {
		message(messages, "Failed to create file '%s'\n", filepath);
		goto finish;
	}

	/* Socket */

	sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);

	if (sock < 0) {
		message(messages, "Error %d on socket()\n", sock);
		goto finish;
	}

	/* Connection */

	st = connect(sock, res->ai_addr, res->ai_addrlen);
	if (st < 0) {
		message(messages, "Error %d on connect(), errno: %d\n", st, errno);
		goto finish;
	}

	/* HTTP Request */

	struct http_request req;

	memset(&req, 0, sizeof(req));

	req.method = HTTP_GET;
	req.url = url + parsed_url.field_data[UF_PATH].off;
	req.host = hostname;
	req.protocol = "HTTP/1.1";
	req.response = response_cb;
	req.recv_buf = (uint8_t *)response;
	req.recv_buf_len = OCRE_DOWNLOAD_RESPONSE_BUFFER_SIZE;

	struct download download = {.fd = fd, .messages = messages};

	st = http_client_req(sock, &req, TIMEOUT_MS, &download);
	if (st < 0) {
		message(messages, "HTTP Client error %d\n", st);
		goto finish;
	}

	if (download.failed || !download.complete) {
		goto finish;
	}

	rc = 0;

finish:

	/* This writes what is still in the buffers, so it can fail too */

	if (fd >= 0 && close(fd) && !rc) {
		message(messages, "Failed to write file: errno=%d\n", errno);
		rc = -1;
	}

	if (sock >= 0) {
		close(sock);
	}

	if (rc) {
		unlink(filepath);
	}

	if (res) {
		freeaddrinfo(res);
	}

	free(hostname);

	free(response);

	return rc;
}

int ocre_platform_download_file(const char *url, const char *filepath, int messages)
{
	int rc = -1;

	if (pthread_mutex_trylock(&mutex)) {
		message(messages, "Another download is still running\n");
		return -1;
	}

	const char *name = strrchr(filepath, '/');
	const size_t directory_len = name ? name + 1 - filepath : 0;

	char *temporary = malloc(directory_len + sizeof(TEMPORARY_NAME));
	if (!temporary) {
		message(messages, "Failed to allocate memory for the path of the file\n");
		goto finish;
	}

	memcpy(temporary, filepath, directory_len);
	strcpy(temporary + directory_len, TEMPORARY_NAME);

	/* The final name only exists after the download is complete */

	rc = download_file(url, temporary, messages);
	if (!rc && rename(temporary, filepath)) {
		message(messages, "Failed to create file '%s'\n", filepath);
		unlink(temporary);
		rc = -1;
	}

	free(temporary);

finish:
	pthread_mutex_unlock(&mutex);

	return rc;
}
