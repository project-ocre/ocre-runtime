/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <openssl/ssl.h>

#include <unity.h>

#include <ocre/ipc/channel.h>
#include <ocre/platform/random.h>
#include <ocre/platform/tls.h>

/* Both ends of an encrypted connection, in this thread */
static int sockets[2];
static struct ocre_platform_tls *client;
static struct ocre_platform_tls *server;

static struct ocre_platform_tls_key client_key;
static struct ocre_platform_tls_key server_key;
static char asked_name[100];

static int find_key(void *arg, const char *name, struct ocre_platform_tls_key *key)
{
	TEST_ASSERT_EQUAL_PTR(sockets, arg);
	/* As ocre_ipc_key_read() does it */

	memset(key, 0, sizeof(*key));
	strcpy(asked_name, name);

	if (strcmp(name, server_key.name)) {
		return 1;
	}

	*key = server_key;

	return 0;
}

void setUp(void)
{
	signal(SIGPIPE, SIG_IGN);
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sockets));

	/* Each run has another one, so there is no key in the repository */

	client_key = (struct ocre_platform_tls_key){.name = "laptop"};
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_random(client_key.key, sizeof(client_key.key)));
	server_key = client_key;
	client = NULL;
	server = NULL;
	asked_name[0] = '\0';
}

void tearDown(void)
{
	ocre_platform_tls_close(client);
	ocre_platform_tls_close(server);
	close(sockets[0]);
	close(sockets[1]);
}

static void open_client(void)
{
	client = ocre_platform_tls_open(sockets[0], &client_key, NULL, NULL);
	TEST_ASSERT_NOT_NULL(client);
}

static void open_server(void)
{
	server = ocre_platform_tls_open(sockets[1], NULL, find_key, sockets);
	TEST_ASSERT_NOT_NULL(server);
}

static bool is_waiting(enum ocre_platform_tls_status status)
{
	return status == OCRE_PLATFORM_TLS_WANT_READ || status == OCRE_PLATFORM_TLS_WANT_WRITE;
}

/* Both take turns until nobody has to wait for the other one anymore */
static void check_handshake(enum ocre_platform_tls_status expected_client,
			    enum ocre_platform_tls_status expected_server)
{
	enum ocre_platform_tls_status client_status = OCRE_PLATFORM_TLS_WANT_WRITE;
	enum ocre_platform_tls_status server_status = OCRE_PLATFORM_TLS_WANT_READ;

	for (int i = 0; i < 10 && (is_waiting(client_status) || is_waiting(server_status)); i++) {
		client_status = is_waiting(client_status) ? ocre_platform_tls_handshake(client) : client_status;
		server_status = is_waiting(server_status) ? ocre_platform_tls_handshake(server) : server_status;
	}

	TEST_ASSERT_EQUAL_INT(expected_server, server_status);
	TEST_ASSERT_EQUAL_INT(expected_client, client_status);
}

static void test_right_key(void)
{
	char text[10] = {0};

	open_client();
	open_server();
	check_handshake(OCRE_PLATFORM_TLS_READY, OCRE_PLATFORM_TLS_READY);
	TEST_ASSERT_EQUAL_STRING("laptop", asked_name);

	/* Nothing to receive yet */

	TEST_ASSERT_EQUAL_INT(-1, ocre_platform_tls_receive(server, text, sizeof(text)));
	TEST_ASSERT_EQUAL_INT(EAGAIN, errno);

	TEST_ASSERT_EQUAL_INT(5, ocre_platform_tls_send(client, "hello", 5));

	/* In parts. poll() does not tell about the second one. */

	TEST_ASSERT_FALSE(ocre_platform_tls_has_data(server));
	TEST_ASSERT_EQUAL_INT(2, ocre_platform_tls_receive(server, text, 2));
	TEST_ASSERT_TRUE(ocre_platform_tls_has_data(server));
	TEST_ASSERT_EQUAL_INT(3, ocre_platform_tls_receive(server, text + 2, 8));
	TEST_ASSERT_FALSE(ocre_platform_tls_has_data(server));
	TEST_ASSERT_EQUAL_STRING("hello", text);

	/* The end of one side. The other one can still send. */

	ocre_platform_tls_shutdown(client);
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_tls_receive(server, text, sizeof(text)));
	TEST_ASSERT_EQUAL_INT(3, ocre_platform_tls_send(server, "bye", 3));
	TEST_ASSERT_EQUAL_INT(3, ocre_platform_tls_receive(client, text, sizeof(text)));
}

/* What goes through the network has nothing of what we send */
static void test_encrypted(void)
{
	char data[4096];

	open_client();
	open_server();
	check_handshake(OCRE_PLATFORM_TLS_READY, OCRE_PLATFORM_TLS_READY);
	TEST_ASSERT_EQUAL_INT(14, ocre_platform_tls_send(client, "TOKEN=password", 14));

	const ssize_t n = recv(sockets[1], data, sizeof(data), 0);

	TEST_ASSERT_GREATER_THAN_INT(14, n);
	TEST_ASSERT_NULL(memmem(data, n, "TOKEN", 5));
	TEST_ASSERT_NULL(memmem(data, n, "password", 8));
}

static void test_wrong_key(void)
{
	client_key.key[31] ^= 1;
	open_client();
	open_server();
	check_handshake(OCRE_PLATFORM_TLS_REFUSED, OCRE_PLATFORM_TLS_REFUSED);
}

/* This looks the same as a wrong key */
static void test_unknown_name(void)
{
	strcpy(client_key.name, "other");
	open_client();
	open_server();
	check_handshake(OCRE_PLATFORM_TLS_REFUSED, OCRE_PLATFORM_TLS_REFUSED);
	TEST_ASSERT_EQUAL_STRING("other", asked_name);
}

static void test_client_without_tls(void)
{
	open_server();
	TEST_ASSERT_EQUAL_INT(14, send(sockets[0], "ocre 1 info\n\nx", 14, 0));
	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_TLS_NO_TLS, ocre_platform_tls_handshake(server));
}

static void test_server_without_tls(void)
{
	open_client();
	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_TLS_WANT_READ, ocre_platform_tls_handshake(client));
	TEST_ASSERT_EQUAL_INT(23, send(sockets[1], "ocre 1 error malformed\n", 23, 0));
	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_TLS_NO_TLS, ocre_platform_tls_handshake(client));
}

static void test_other_side_gone(void)
{
	char byte;

	open_client();
	open_server();
	check_handshake(OCRE_PLATFORM_TLS_READY, OCRE_PLATFORM_TLS_READY);

	/* As after a crash: without a goodbye */

	shutdown(sockets[0], SHUT_RDWR);
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_tls_receive(server, &byte, 1));

	/* What it still sends can go nowhere */

	TEST_ASSERT_EQUAL_INT(-1, ocre_platform_tls_send(server, "x", 1));
	TEST_ASSERT_EQUAL_INT(EPIPE, errno);
	ocre_platform_tls_shutdown(server);
}

static void test_gone_in_handshake(void)
{
	open_server();
	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_TLS_WANT_READ, ocre_platform_tls_handshake(server));
	shutdown(sockets[0], SHUT_RDWR);
	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_TLS_FAILED, ocre_platform_tls_handshake(server));
}

/* Another client, with settings that ours never uses */
static void check_other_client(int version)
{
	SSL_CTX *context = SSL_CTX_new(TLS_client_method());
	SSL *ssl = SSL_new(context);
	enum ocre_platform_tls_status status = OCRE_PLATFORM_TLS_WANT_READ;

	TEST_ASSERT_EQUAL_INT(1, SSL_set_max_proto_version(ssl, version));
	TEST_ASSERT_EQUAL_INT(1, SSL_set_fd(ssl, sockets[0]));
	SSL_set_verify(ssl, SSL_VERIFY_NONE, NULL);
	open_server();

	for (int i = 0; i < 5 && is_waiting(status); i++) {
		TEST_ASSERT_NOT_EQUAL_INT(1, SSL_connect(ssl));
		status = ocre_platform_tls_handshake(server);
	}

	TEST_ASSERT_FALSE(is_waiting(status));
	TEST_ASSERT_NOT_EQUAL_INT(OCRE_PLATFORM_TLS_READY, status);
	SSL_free(ssl);
	SSL_CTX_free(context);
}

static void test_old_version(void)
{
	check_other_client(TLS1_2_VERSION);
}

static void test_without_a_key(void)
{
	check_other_client(TLS1_3_VERSION);
}

/* A lot of data, in both directions at once, through channels. So the sockets are full from time to time. */
static void test_channels(void)
{
	static struct ocre_ipc_channel a, b;
	static char expected[200000];
	size_t sent = 0;
	size_t received = 0;

	open_client();
	open_server();

	const int size = 4096;

	setsockopt(sockets[0], SOL_SOCKET, SO_SNDBUF, &size, sizeof(size));
	ocre_ipc_channel_open(&a, sockets[0], client, 1000000);
	ocre_ipc_channel_open(&b, sockets[1], server, 1000000);
	client = NULL;
	server = NULL;
	memset(expected, 'x', sizeof(expected));
	memcpy(expected, "ocre 1 ok\nid=", 13);
	memcpy(expected + sizeof(expected) - 2, "\n\n", 2);

	for (int i = 0; i < 100000 && !b.has_message; i++) {
		struct pollfd pfds[OCRE_IPC_CHANNEL_PFDS];

		if (a.tls_status == OCRE_PLATFORM_TLS_READY) {
			sent += ocre_ipc_channel_send(&a, expected + sent, sizeof(expected) - sent);
		}

		ocre_ipc_channel_get_events(&a, pfds);
		poll(pfds, OCRE_IPC_CHANNEL_PFDS, 0);
		TEST_ASSERT_EQUAL_INT(0, ocre_ipc_channel_handle(&a, pfds));

		/* The other one is slower */

		if (i % 3 == 0) {
			ocre_ipc_channel_get_events(&b, pfds);
			poll(pfds, OCRE_IPC_CHANNEL_PFDS, 0);
			TEST_ASSERT_EQUAL_INT(0, ocre_ipc_channel_handle(&b, pfds));
		}
	}

	received = b.message_len;
	TEST_ASSERT_TRUE(b.has_message);
	TEST_ASSERT_EQUAL_INT(sizeof(expected), received);
	TEST_ASSERT_EQUAL_MEMORY(expected, b.message, received);
	ocre_ipc_channel_shutdown(&a);
	ocre_ipc_channel_close(&a);
	ocre_ipc_channel_close(&b);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_right_key);
	RUN_TEST(test_encrypted);
	RUN_TEST(test_wrong_key);
	RUN_TEST(test_unknown_name);
	RUN_TEST(test_client_without_tls);
	RUN_TEST(test_server_without_tls);
	RUN_TEST(test_other_side_gone);
	RUN_TEST(test_gone_in_handshake);
	RUN_TEST(test_old_version);
	RUN_TEST(test_without_a_key);
	RUN_TEST(test_channels);
	return UNITY_END();
}
