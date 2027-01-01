/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The "ocre" command of the firmware. It has to answer in the shell where it was typed, and not in the console. */

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/shell/shell_dummy.h>

#include <unity.h>

#include <ocre/ocre.h>
#include <ocre/platform/local.h>
#include <ocre/platform/peer.h>
#include <ocre/runtime/wamr/wasip1.h>
#include <ocre/shell/zephyr.h>

#include "../../apps/cli_wasm.h"
#include "../../apps/image.h"

#define TIMEOUT_MS 20000

static struct ocre_context *ocre;

/* A complete shell, like the one of SSH, where the test is the user */
struct user {
	const struct shell *sh;
	shell_transport_handler_t handler;
	void *context;
	struct k_mutex mutex;
	char keys[64]; /* What is typed, and not read yet */
	size_t keys_len;
	char screen[4096];
	size_t screen_len;
	bool is_stuck; /* It does not take more output */
	bool is_gone;  /* The connection was lost */
};

static int user_init(const struct shell_transport *transport, const void *config, shell_transport_handler_t handler,
		     void *context)
{
	struct user *user = transport->ctx;

	k_mutex_init(&user->mutex);
	user->handler = handler;
	user->context = context;

	return 0;
}

static int user_uninit(const struct shell_transport *transport)
{
	return 0;
}

static int user_enable(const struct shell_transport *transport, bool blocking)
{
	return 0;
}

static int user_write(const struct shell_transport *transport, const void *data, size_t len, size_t *written)
{
	struct user *user = transport->ctx;

	k_mutex_lock(&user->mutex, K_FOREVER);

	if (user->is_stuck) {
		k_mutex_unlock(&user->mutex);
		*written = 0;
		return 0;
	}

	size_t count = MIN(len, sizeof(user->screen) - 1 - user->screen_len);

	memcpy(user->screen + user->screen_len, data, count);
	user->screen_len += count;
	user->screen[user->screen_len] = '\0';

	k_mutex_unlock(&user->mutex);

	*written = len;
	user->handler(SHELL_TRANSPORT_EVT_TX_RDY, user->context);

	return 0;
}

static int user_read(const struct shell_transport *transport, void *data, size_t size, size_t *len)
{
	struct user *user = transport->ctx;

	k_mutex_lock(&user->mutex, K_FOREVER);

	if (user->is_gone) {
		k_mutex_unlock(&user->mutex);
		return -EINVAL;
	}

	*len = MIN(size, user->keys_len);
	memcpy(data, user->keys, *len);
	user->keys_len -= *len;
	memmove(user->keys, user->keys + *len, user->keys_len);

	k_mutex_unlock(&user->mutex);

	return 0;
}

static const struct shell_transport_api user_api = {
	.init = user_init,
	.uninit = user_uninit,
	.enable = user_enable,
	.write = user_write,
	.read = user_read,
};

static struct user alice, bob;

static struct shell_transport alice_transport = {.api = &user_api, .ctx = &alice};
static struct shell_transport bob_transport = {.api = &user_api, .ctx = &bob};

SHELL_DEFINE(alice_shell, "alice:~$ ", &alice_transport, 1, 0, SHELL_FLAG_OLF_CRLF);
SHELL_DEFINE(bob_shell, "bob:~$ ", &bob_transport, 1, 0, SHELL_FLAG_OLF_CRLF);

static void type(struct user *user, const char *text)
{
	k_mutex_lock(&user->mutex, K_FOREVER);
	TEST_ASSERT_LESS_OR_EQUAL_size_t(sizeof(user->keys) - user->keys_len, strlen(text));
	memcpy(user->keys + user->keys_len, text, strlen(text));
	user->keys_len += strlen(text);
	k_mutex_unlock(&user->mutex);

	user->handler(SHELL_TRANSPORT_EVT_RX_RDY, user->context);
}

/* Wait until the user sees this, and forget everything until there */
static void expect(struct user *user, const char *text)
{
	for (int i = 0; i < TIMEOUT_MS / 10; i++) {
		k_mutex_lock(&user->mutex, K_FOREVER);

		char *found = strstr(user->screen, text);
		if (found) {
			found += strlen(text);
			user->screen_len -= found - user->screen;
			memmove(user->screen, found, user->screen_len + 1);
		}

		k_mutex_unlock(&user->mutex);

		if (found) {
			return;
		}

		k_msleep(10);
	}

	printf("Expected: '%s'\n", text);
	TEST_FAIL_MESSAGE(user->screen);
}

static const struct shell *sh;

void setUp(void)
{
	sh = shell_backend_dummy_get_ptr();

	/* It starts in its own thread, and does not print anything before that */

	while (!shell_ready(sh)) {
		k_msleep(1);
	}

	shell_backend_dummy_clear_output(sh);
}

static void start_user(struct user *user, const struct shell *user_shell, const char *prompt)
{
	struct shell_backend_config_flags flags = SHELL_DEFAULT_BACKEND_CONFIG_FLAGS;

	/* Only what is written, without colors */

	flags.use_colors = 0;
	flags.use_vt100 = 0;

	if (!user->sh) {
		user->sh = user_shell;
		TEST_ASSERT_EQUAL_INT(0, shell_init(user_shell, NULL, flags, false, 0));
		expect(user, prompt);
	}
}

static void start_users(void)
{
	start_user(&alice, &alice_shell, "alice:~$ ");
	start_user(&bob, &bob_shell, "bob:~$ ");
}

void tearDown(void)
{
}

/* Returns what the command wrote to its shell. It is valid until the next command. */
static const char *run(const char *command, int expected_rc)
{
	size_t size;

	shell_backend_dummy_clear_output(sh);

	int rc = shell_execute_cmd(sh, command);
	const char *output = shell_backend_dummy_get_output(sh, &size);

	TEST_ASSERT_EQUAL_INT_MESSAGE(expected_rc, rc, output);

	return output;
}

static void assert_contains(const char *expected, const char *output)
{
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, expected), output);
}

static void test_result(void)
{
	const char *version = run("ocre version", 0);

	assert_contains("Ocre version:", version);
	assert_contains("Mode: monolithic\r\n", version);
	assert_contains("print_args", run("ocre image ls", 0));
	assert_contains("ID\tSTATUS\tIMAGE", run("ocre ps", 0));
}

static void test_errors(void)
{
	assert_contains("Usage: ocre", run("ocre", 1));
	assert_contains("Invalid command: 'ocre nothing'", run("ocre nothing", 1));
	assert_contains("Failed to get container: Container 'nothing' does not exist", run("ocre kill nothing", 1));
	assert_contains("The URL is not valid", run("ocre load http:///image.tar", 1));
}

/* Longer than the buffers in the way */
static void test_long_message(void)
{
	char command[256];
	char name[201];

	memset(name, 'x', sizeof(name) - 1);
	name[sizeof(name) - 1] = '\0';
	snprintf(command, sizeof(command), "ocre kill %s", name);

	assert_contains(name, run(command, 1));
}

/* The options have to work in each command, not only in the first one */
static void test_container(void)
{
	for (int i = 0; i < 2; i++) {
		assert_contains("id", run("ocre run -d -n id print_args one", 0));
		assert_contains("0", run("ocre wait id", 0));
		assert_contains("id\tEXITED\tprint_args", run("ocre ps", 0));
		assert_contains("argv[1]=one\r\n", run("ocre logs id", 0));
		assert_contains("id", run("ocre rm id", 0));
	}
}

/* Nobody can type or press Ctrl-C there, so this waits until the container has ended */
static void test_foreground_without_user(void)
{
	assert_contains("argv[1]=one\r\n", run("ocre run --rm print_args one", 0));

	/* It reads its input, which is at its end. Otherwise, this would never return. */

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_STRING("\r\n", run(i ? "ocre start id" : "ocre run -n id cat", 0));
		assert_contains("id\tEXITED\tcat", run("ocre ps", 0));
	}

	run("ocre rm id", 0);
	TEST_ASSERT_NULL(strstr(run("ocre ps", 0), "print_args"));
}

static void test_attach(void)
{
	start_users();

	type(&alice, "ocre run -d -i -n id cat\r");
	expect(&alice, "\nid\r\n");
	type(&alice, "ocre attach id\r");
	type(&bob, "ocre attach id\r");
	expect(&alice, "Attached to 'id'");
	expect(&alice, "kills it.\r\n");
	expect(&bob, "Attached to 'id'");
	expect(&bob, "kills it.\r\n");
	k_msleep(200);

	/* Who types sees it, and all of them get the answer */

	type(&alice, "helo\177lo\r");
	expect(&alice, "helo\b \blo\r\nhello\r\n");
	expect(&bob, "hello\r\n");
	type(&bob, "two\r");
	expect(&bob, "two\r\ntwo\r\n");
	expect(&alice, "two\r\n");

	/* One of them leaves, and can use the shell again */

	type(&bob, "\030");
	k_msleep(100);
	type(&bob, "d");
	expect(&bob, "still running");
	expect(&bob, "bob:~$ ");
	type(&bob, "ocre ps\r");
	expect(&bob, "id\tRUNNING\tcat");

	/* The other one kills the container */

	type(&alice, "\003");
	expect(&alice, "alice:~$ ");
	type(&alice, "ocre wait id\r");
	expect(&alice, "137\r\n");
	type(&alice, "ocre logs id\r");
	expect(&alice, "hello\r\ntwo\r\n");
	type(&alice, "ocre rm id\r");
	expect(&alice, "id\r\n");
	expect(&alice, "alice:~$ ");
}

/* The line does not fit in the buffers on the way to the container */
static void test_attach_long_line(void)
{
	char line[101];

	start_users();
	memset(line, 'x', sizeof(line) - 1);
	line[sizeof(line) - 1] = '\0';

	type(&alice, "ocre run -d -i -n id cat\r");
	expect(&alice, "\nid\r\n");
	type(&alice, "ocre attach --detach-keys ctrl-a id\r");
	expect(&alice, "Attached");

	for (int i = 0; i < 100; i += 10) {
		type(&alice, line + 90);
		k_msleep(50);
	}

	type(&alice, "\r");
	expect(&alice, "x\r\nxxxxx");
	expect(&alice, "x\r\n");
	type(&alice, "\001");
	expect(&alice, "alice:~$ ");
	type(&alice, "ocre kill id\r");
	expect(&alice, "id\r\n");
	type(&alice, "ocre wait id\r");
	expect(&alice, "137\r\n");
	type(&alice, "ocre rm id\r");
	expect(&alice, "id\r\n");
	expect(&alice, "alice:~$ ");
}

/* Each one follows the logs in their own shell, and Ctrl-C only stops this */
static void test_follow_logs(void)
{
	start_users();

	write_image(ocre, "cli", cli_wasm, sizeof(cli_wasm));
	type(&alice, "ocre run -d -n id cli tick\r");
	expect(&alice, "\nid\r\n");
	expect(&alice, "alice:~$ ");
	type(&bob, "ocre logs -f id\r");
	expect(&bob, "tick 001");
	expect(&bob, "tick 003");
	type(&bob, "\003");
	expect(&bob, "bob:~$ ");
	type(&bob, "ocre ps id\r");
	expect(&bob, "id\tRUNNING");

	/* The container never writes to a shell that is not attached */

	TEST_ASSERT_NULL(strstr(alice.screen, "tick 0"));

	/* It has no input, so this only shows the output */

	type(&alice, "ocre attach id\r");
	expect(&alice, "Attached");
	type(&alice, "nothing\r");
	expect(&alice, "tick 0");
	TEST_ASSERT_NULL(strstr(alice.screen, "nothing"));
	type(&bob, "ocre kill id\r");
	expect(&alice, "alice:~$ ");
	type(&alice, "ocre rm id\r");
	expect(&alice, "id\r\n");
	expect(&bob, "bob:~$ ");
}

/* The output of a container that is not detached is also for the shell where it was started */
static void test_foreground(void)
{
	start_users();

	type(&bob, "ocre run --rm print_args one\r");
	expect(&bob, "argv[1]=one\r\n");
	expect(&bob, "bob:~$ ");

	/* It can be started again from another one */

	type(&bob, "ocre create -n id print_args two\r");
	expect(&bob, "id\r\n");
	expect(&bob, "bob:~$ ");

	struct user *const users[] = {&alice, &bob, &alice};

	for (size_t i = 0; i < sizeof(users) / sizeof(users[0]); i++) {
		type(users[i], "ocre start id\r");
		expect(users[i], "argv[1]=two\r\n");
		expect(users[i], ":~$ ");
		TEST_ASSERT_NULL(strstr(users[i == 1 ? 0 : 1]->screen, "two"));
	}

	type(&bob, "ocre rm id\r");
	expect(&bob, "id\r\n");
	expect(&bob, "bob:~$ ");
}

/* A container that is not detached reads what is typed in the shell that has started it */
static void test_input(void)
{
	static const char *const commands[] = {"ocre run -n id cli cat\r", "ocre start id\r"};

	start_users();
	write_image(ocre, "cli", cli_wasm, sizeof(cli_wasm));

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		/* As if somebody pastes all of this */

		type(&alice, commands[i]);
		type(&alice, "helo\177lo\r");
		expect(&alice, "helo\b \blo\r\nhello\r\n");

		/* It is only the input of this one. After its end, this is also true for the shell. */

		type(&bob, "ocre version\r");
		expect(&bob, "Mode: monolithic\r\n");
		expect(&bob, "bob:~$ ");
		type(&alice, "\004");
		expect(&alice, "alice:~$ ");
		type(&alice, "retval\r");
		expect(&alice, "\n0\r\n");
		expect(&alice, "alice:~$ ");
		assert_contains("hello\r\n", run("ocre logs id", 0));
	}

	type(&alice, "ocre rm id\r");
	expect(&alice, "\nid\r\n");
	expect(&alice, "alice:~$ ");
}

/* What a container does not read */
static void test_unread_input(void)
{
	char line[61];

	start_users();
	write_image(ocre, "cli", cli_wasm, sizeof(cli_wasm));

	/* It ends soon, so this is the next command */

	type(&alice, "ocre run --rm cli out one exit 3\r");
	type(&alice, "retval\r");
	expect(&alice, "\none\r\n");
	expect(&alice, "alice:~$ retval\r\n3\r\n");
	expect(&alice, "alice:~$ ");

	/* Later, somebody has to look for Ctrl-C. Then it is for the container, which has space for it, and not for the
	 * shell.
	 */

	type(&alice, "ocre run -n id cli out ready wait\r");
	expect(&alice, "ready\r\n");
	k_msleep(1500);
	type(&alice, "ocre rm id\r");
	expect(&alice, "ocre rm id\r\n");
	assert_contains("id", run("ocre kill id", 0));
	expect(&alice, "alice:~$ ");
	k_msleep(500);
	TEST_ASSERT_EQUAL_STRING("", alice.screen);
	assert_contains("id\tSTOPPED\tcli", run("ocre ps", 0));

	/* There is no space for more, and Ctrl-C still works */

	memset(line, 'x', sizeof(line) - 2);
	strcpy(line + sizeof(line) - 2, "\r");
	type(&alice, "ocre start id\r");
	expect(&alice, "ready\r\n");

	for (int i = 0; i < 20; i++) {
		for (int j = 0; j < TIMEOUT_MS / 10 && alice.keys_len; j++) {
			k_msleep(10);
		}

		type(&alice, line);
	}

	assert_contains("id\tRUNNING\tcli", run("ocre ps", 0));
	k_msleep(2000);
	TEST_ASSERT_EQUAL_size_t(0, alice.keys_len);
	type(&alice, "\003");
	expect(&alice, "alice:~$ ");
	assert_contains("137", run("ocre wait id", 0));
	assert_contains("id", run("ocre rm id", 0));
}

/* The real runtime engine, but the program only runs when the test says it, as if the container was very large */

static atomic_t is_held, is_starting;

static void *slow_create(const struct ocre_runtime_create_args *args)
{
	return ocre_wamr_vtable.create(args);
}

static int slow_destroy(void *context)
{
	return ocre_wamr_vtable.destroy(context);
}

static int slow_execute(void *context, int stdin_fd, sem_t *sem)
{
	atomic_set(&is_starting, true);

	while (atomic_get(&is_held)) {
		k_msleep(10);
	}

	return ocre_wamr_vtable.thread_execute(context, stdin_fd, sem);
}

static int slow_kill(void *context)
{
	return ocre_wamr_vtable.kill(context);
}

static const struct ocre_runtime_vtable slow_vtable = {
	.runtime_name = "slow/wasip1",
	.create = slow_create,
	.destroy = slow_destroy,
	.thread_execute = slow_execute,
	.kill = slow_kill,
};

/* Start a container, type something, and let its program run when the shell would look for Ctrl-C if it was not for a
 * container
 */
static void run_slow(const char *command, const char *keys)
{
	atomic_set(&is_starting, false);
	atomic_set(&is_held, true);
	type(&alice, command);
	type(&alice, keys);

	for (int i = 0; i < TIMEOUT_MS / 10 && !atomic_get(&is_starting); i++) {
		k_msleep(10);
	}

	k_msleep(1500);

	const size_t keys_len = alice.keys_len;

	atomic_set(&is_held, false);
	TEST_ASSERT_TRUE(atomic_get(&is_starting));
	TEST_ASSERT_EQUAL_size_t(strlen(keys), keys_len);
}

/* What the user types while a container starts is not lost, also if this needs more than one second */
static void test_slow_start(void)
{
	start_users();
	write_image(ocre, "cli", cli_wasm, sizeof(cli_wasm));

	run_slow("ocre run --rm -r slow/wasip1 cli cat\r", "hello\r\004");
	expect(&alice, "\nhello\r\nhello\r\n");
	expect(&alice, "alice:~$ ");

	/* The program does not read, so this is the next command */

	run_slow("ocre run --rm -r slow/wasip1 cli out one exit 3\r", "retval\r");
	expect(&alice, "\none\r\n");
	expect(&alice, "alice:~$ retval\r\n3\r\n");
	expect(&alice, "alice:~$ ");

	/* Ctrl-C is not lost either */

	run_slow("ocre run --rm -r slow/wasip1 cli out one wait\r", "\003");
	expect(&alice, "alice:~$ ");
	type(&alice, "retval\r");
	expect(&alice, "130\r\n");
	expect(&alice, "alice:~$ ");
}

/* The user does not want to wait anymore. This only ends a container that is not detached. */
static void test_ctrl_c(void)
{
	start_users();

	write_image(ocre, "cli", cli_wasm, sizeof(cli_wasm));
	type(&bob, "ocre create -n id cli tick\r");
	expect(&bob, "\nid\r\n");
	expect(&bob, "bob:~$ ");

	for (int i = 0; i < 2; i++) {
		type(&bob, i ? "ocre start id\r" : "ocre run --rm cli tick\r");
		expect(&bob, "tick 001");
		type(&bob, "\003");
		expect(&bob, "bob:~$ ");
		type(&bob, "retval\r");
		expect(&bob, "130\r\n");
		expect(&bob, "bob:~$ ");
	}

	type(&bob, "ocre ps\r");
	expect(&bob, "id\tSTOPPED\tcli\r\n");
	expect(&bob, "bob:~$ ");
	TEST_ASSERT_NULL(strstr(bob.screen, "tick"));
	type(&bob, "ocre rm id\r");
	expect(&bob, "\nid\r\n");
	expect(&bob, "bob:~$ ");

	type(&alice, "ocre run -d -n id cli tick\r");
	expect(&alice, "\nid\r\n");
	expect(&alice, "alice:~$ ");

	static const char *const commands[] = {"ocre wait id\r", "ocre logs -f id\r"};

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		type(&bob, commands[i]);
		expect(&bob, "id\r\n");

		/* No other key ends it, and these ones are not for the next command either */

		k_msleep(1500);
		type(&bob, "xyz");
		k_msleep(500);
		TEST_ASSERT_NULL(strstr(bob.screen, "bob:~$ "));
		type(&bob, "\003");
		expect(&bob, "bob:~$ ");
		type(&bob, "retval\r");
		expect(&bob, "130\r\n");
		expect(&bob, "bob:~$ ");
	}

	type(&bob, "ocre ps\r");
	expect(&bob, "id\tRUNNING\tcli");
	expect(&bob, "bob:~$ ");

	/* What is typed at the beginning of a command is for the next one */

	type(&bob, "ocre kill id\rocre rm id\r");
	expect(&bob, "ocre kill id\r\nid\r\n");
	expect(&bob, "bob:~$ ocre rm id\r\nid\r\n");
	expect(&bob, "bob:~$ ");
}

static void set_stuck(struct user *user, bool is_stuck)
{
	k_mutex_lock(&user->mutex, K_FOREVER);
	user->is_stuck = is_stuck;
	k_mutex_unlock(&user->mutex);

	if (!is_stuck) {
		user->handler(SHELL_TRANSPORT_EVT_TX_RDY, user->context);
	}
}

/* If a terminal does not take the output, its container continues, and the others can control it */
static void test_stuck_terminal(void)
{
	start_users();

	type(&bob, "ocre run -n id cli tick\r");
	expect(&bob, "tick 001");
	set_stuck(&bob, true);

	/* Until it waits for the terminal */

	k_msleep(1000);

	assert_contains("id\tRUNNING", run("ocre ps", 0));
	assert_contains("id", run("ocre kill id", 0));
	assert_contains("137", run("ocre wait id", 0));

	set_stuck(&bob, false);
	expect(&bob, "bob:~$ ");

	/* The rest of the output of the first command is not here */

	type(&bob, "ocre rm id\r");
	expect(&bob, "\nid\r\n");
	expect(&bob, "bob:~$ ");

	/* The output comes back together with the terminal, also after the time when it is thrown away */

	type(&bob, "ocre run --rm cli tick\r");
	expect(&bob, "tick 001");
	set_stuck(&bob, true);
	k_msleep(7000);
	set_stuck(&bob, false);
	expect(&bob, "tick 0");
	expect(&bob, "tick 0");
	type(&bob, "\003");
	expect(&bob, "bob:~$ ");
}

/* The shell of a lost connection can only end after its command */
static void test_lost_terminal(void)
{
	start_users();

	type(&bob, "ocre run -n id cli tick\r");
	expect(&bob, "tick 001");

	k_mutex_lock(&bob.mutex, K_FOREVER);
	bob.is_gone = true;
	k_mutex_unlock(&bob.mutex);

	expect(&bob, "bob:~$ ");

	k_mutex_lock(&bob.mutex, K_FOREVER);
	bob.is_gone = false;
	k_mutex_unlock(&bob.mutex);

	assert_contains("137", run("ocre wait id", 0));
	assert_contains("id", run("ocre rm id", 0));

	/* The same if it reads. This is not the end of its input. */

	type(&bob, "ocre run -n id cli out ready cat\r");
	expect(&bob, "ready\r\n");
	type(&bob, "one\r");
	expect(&bob, "one\r\none\r\n");

	k_mutex_lock(&bob.mutex, K_FOREVER);
	bob.is_gone = true;
	k_mutex_unlock(&bob.mutex);

	expect(&bob, "bob:~$ ");

	k_mutex_lock(&bob.mutex, K_FOREVER);
	bob.is_gone = false;
	k_mutex_unlock(&bob.mutex);

	assert_contains("137", run("ocre wait id", 0));
	assert_contains("id", run("ocre rm id", 0));

	/* A detached container continues */

	type(&bob, "ocre run -d -n id cli tick\r");
	expect(&bob, "\nid\r\n");
	expect(&bob, "bob:~$ ");
	type(&bob, "ocre logs -f id\r");
	expect(&bob, "tick 001");

	k_mutex_lock(&bob.mutex, K_FOREVER);
	bob.is_gone = true;
	k_mutex_unlock(&bob.mutex);

	expect(&bob, "bob:~$ ");

	k_mutex_lock(&bob.mutex, K_FOREVER);
	bob.is_gone = false;
	k_mutex_unlock(&bob.mutex);

	assert_contains("id\tRUNNING", run("ocre ps", 0));
	assert_contains("id", run("ocre kill id", 0));
	assert_contains("id", run("ocre rm id", 0));
}

/* Without a keyboard, there would be no way to leave */
static void test_no_keyboard(void)
{
	assert_contains("id", run("ocre run -d -i -n id cat", 0));
	assert_contains("not possible to attach", run("ocre attach id", 1));
	assert_contains("not possible to follow", run("ocre logs -f id", 1));
	assert_contains("id", run("ocre kill id", 0));
	assert_contains("137", run("ocre wait id", 0));
	assert_contains("id", run("ocre rm id", 0));
}

static void *serve(void *arg)
{
	ocre_shell_zephyr_serve(arg);

	return NULL;
}

/* A write or a read can be for only a part, if the rest is at the beginning of the buffer */
static void send_through_pipe(const int ends[2], const char *sent, size_t size)
{
	static char received[1000];
	size_t written = 0, len = 0;

	while (written < size) {
		const ssize_t n = write(ends[1], sent + written, size - written);

		TEST_ASSERT_GREATER_THAN_INT(0, n);
		written += n;
	}

	while (len < size) {
		const ssize_t n = read(ends[0], received + len, sizeof(received) - len);

		TEST_ASSERT_GREATER_THAN_INT(0, n);
		len += n;
	}

	TEST_ASSERT_EQUAL_size_t(size, len);
	TEST_ASSERT_EQUAL_MEMORY(sent, received, size);
}

/* A pipe has the size that the caller wants, and goes only in one direction */
static void test_pipe(void)
{
	static char sent[1000];
	static const size_t sizes[] = {1, 256, sizeof(sent)};

	for (size_t i = 0; i < sizeof(sent); i++) {
		sent[i] = i % 251;
	}

	for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		int ends[2];
		char data;
		const size_t size = sizes[i];

		TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_pipe(ends, size));

		struct pollfd pfd = {.fd = ends[1], .events = POLLOUT};

		TEST_ASSERT_EQUAL_INT(1, poll(&pfd, 1, 0));
		TEST_ASSERT_EQUAL_INT(-1, write(ends[0], "x", 1));
		TEST_ASSERT_EQUAL_INT(EBADF, errno);

		for (int j = 0; j < 3; j++) {
			send_through_pipe(ends, sent, size / 2 + 1);
		}

		send_through_pipe(ends, sent, size);

		/* It is full */

		for (size_t len = 0; len < size;) {
			const ssize_t n = write(ends[1], sent, sizeof(sent));

			TEST_ASSERT_GREATER_THAN_INT(0, n);
			len += n;
			TEST_ASSERT_LESS_OR_EQUAL_size_t(size, len);
		}

		TEST_ASSERT_EQUAL_INT(0, poll(&pfd, 1, 0));
		TEST_ASSERT_EQUAL_INT(-1, write(ends[1], "x", 1));
		TEST_ASSERT_EQUAL_INT(EAGAIN, errno);
		TEST_ASSERT_EQUAL_INT(1, read(ends[0], &data, 1));
		TEST_ASSERT_EQUAL_INT(1, write(ends[1], "x", 1));
		TEST_ASSERT_EQUAL_INT(0, close(ends[0]));
		TEST_ASSERT_EQUAL_INT(0, close(ends[1]));
	}
}

/* If somebody waits for what is written to a pipe */
static void test_wanted(void)
{
	int ends[2];
	char data;

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_pipe(ends, 16));
		TEST_ASSERT_FALSE(ocre_platform_local_is_wanted(ends[1]));
		TEST_ASSERT_EQUAL_INT(1, write(ends[1], "x", 1));
		TEST_ASSERT_FALSE(ocre_platform_local_is_wanted(ends[1]));

		if (i) {
			struct pollfd pfd = {.fd = ends[0], .events = POLLIN};

			TEST_ASSERT_EQUAL_INT(1, poll(&pfd, 1, 0));
		} else {
			TEST_ASSERT_EQUAL_INT(1, read(ends[0], &data, 1));
		}

		TEST_ASSERT_TRUE(ocre_platform_local_is_wanted(ends[1]));
		TEST_ASSERT_EQUAL_INT(0, close(ends[0]));
		TEST_ASSERT_EQUAL_INT(0, close(ends[1]));
		TEST_ASSERT_FALSE(ocre_platform_local_is_wanted(ends[1]));
	}
}

/* The server of the firmware never ends. If one does, the clients that wait for it have to know. */
static void test_end_of_server(void)
{
	char data;

	for (int i = 0; i < 2; i++) {
		const int listener = ocre_platform_local_listen(NULL);

		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listener);
		TEST_ASSERT_EQUAL_INT(-1, ocre_platform_local_listen(NULL));
		TEST_ASSERT_EQUAL_INT(EADDRINUSE, errno);

		const int client = ocre_platform_local_connect(NULL);

		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, client);
		TEST_ASSERT_EQUAL_INT(0, close(listener));
		TEST_ASSERT_EQUAL_INT(0, read(client, &data, 1));
		TEST_ASSERT_EQUAL_INT(0, close(client));
		TEST_ASSERT_EQUAL_INT(-1, ocre_platform_local_connect(NULL));
	}

	/* There are no users here, so there is nobody else who could connect */

	TEST_ASSERT_NULL(ocre_platform_explain_access(NULL));
}

/* The client sends this instead of a file that is closed. As /dev/null, it is at its end. */
static void test_null_file(void)
{
	char data;
	const int fd = ocre_platform_open_null();

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(4, write(fd, "text", 4));
	TEST_ASSERT_EQUAL_INT(0, read(fd, &data, 1));
	TEST_ASSERT_EQUAL_INT(0, close(fd));
}

/* As the firmware does it. Nothing stops the server. */
static void test_start_server(void)
{
	pthread_t thread;

	assert_contains("Failed to connect", run("ocre ps", 1));

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize((const struct ocre_runtime_vtable *const[]){&slow_vtable, NULL}));
	ocre = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(ocre);
	TEST_ASSERT_EQUAL_INT(0, ocre_shell_zephyr_listen());
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, serve, ocre));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_end_of_server);
	RUN_TEST(test_null_file);
	RUN_TEST(test_pipe);
	RUN_TEST(test_wanted);
	RUN_TEST(test_start_server);
	RUN_TEST(test_result);
	RUN_TEST(test_errors);
	RUN_TEST(test_long_message);
	RUN_TEST(test_container);
	RUN_TEST(test_foreground_without_user);
	RUN_TEST(test_no_keyboard);
	RUN_TEST(test_attach);
	RUN_TEST(test_attach_long_line);
	RUN_TEST(test_follow_logs);
	RUN_TEST(test_foreground);
	RUN_TEST(test_input);
	RUN_TEST(test_unread_input);
	RUN_TEST(test_slow_start);
	RUN_TEST(test_ctrl_c);
	RUN_TEST(test_stuck_terminal);
	RUN_TEST(test_lost_terminal);
	return UNITY_END();
}
