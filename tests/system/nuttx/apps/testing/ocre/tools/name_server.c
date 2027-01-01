/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* "name_server ADDRESS PORT" asks this server for names, until "name_server" without arguments. Nothing in the shell of
 * NuttX can do this.
 */

#include <arpa/inet.h>
#include <errno.h>
#include <nuttx/net/dns.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* In NuttX, all the calls of this program have the same memory */
static bool changed;

#ifdef CONFIG_NETDB_RESOLVCONF

/* They are in a file, which can have more than the functions of NuttX keep */
#define SAVED CONFIG_NETDB_RESOLVCONF_PATH ".saved"

static int move(const char *from, const char *to)
{
	return rename(from, to) && errno != ENOENT ? -errno : 0;
}

static int save_all(void)
{
	return move(CONFIG_NETDB_RESOLVCONF_PATH, SAVED);
}

static int restore_all(void)
{
	if (unlink(CONFIG_NETDB_RESOLVCONF_PATH) && errno != ENOENT) {
		return -errno;
	}

	return move(SAVED, CONFIG_NETDB_RESOLVCONF_PATH);
}

static void remove_all(void)
{
	unlink(CONFIG_NETDB_RESOLVCONF_PATH);
}

#else

static struct sockaddr_storage saved[CONFIG_NETDB_DNSSERVER_NAMESERVERS];
static socklen_t lengths[CONFIG_NETDB_DNSSERVER_NAMESERVERS];
static int count;

static int save(void *arg, struct sockaddr *address, socklen_t length)
{
	(void)arg;

	if (count < CONFIG_NETDB_DNSSERVER_NAMESERVERS) {
		memcpy(&saved[count], address, length);
		lengths[count++] = length;
	}

	return 0;
}

static void remove_all(void)
{
	for (int i = 0; i < CONFIG_NETDB_DNSSERVER_NAMESERVERS && !dns_del_nameserver_by_index(0); i++) {
	}
}

static int save_all(void)
{
	count = 0;
	dns_foreach_nameserver(save, NULL);

	return 0;
}

static int restore_all(void)
{
	int rc = 0;

	remove_all();

	for (int i = 0; i < count && !rc; i++) {
		rc = dns_add_nameserver((struct sockaddr *)&saved[i], lengths[i]);
	}

	return rc;
}
#endif

int main(int argc, char *argv[])
{
	struct sockaddr_in address = {.sin_family = AF_INET};
	int rc = 0;

	if (argc == 3) {
		address.sin_port = htons(atoi(argv[2]));

		if (inet_pton(AF_INET, argv[1], &address.sin_addr) != 1) {
			return 1;
		}

		if (!changed) {
			rc = save_all();
			changed = !rc;
		}

		if (!rc) {
			remove_all();
			rc = dns_add_nameserver((struct sockaddr *)&address, sizeof(address));
		}
	} else if (changed) {
		rc = restore_all();
		changed = rc != 0;
	}

	if (rc) {
		fprintf(stderr, "Cannot change the name server: %d\n", rc);
	}

	return rc ? 1 : 0;
}
