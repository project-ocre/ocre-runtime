/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/net/dns_resolve.h>
#include <zephyr/shell/shell.h>

/* There can be space for only one server, so this removes the one that is there. address can be NULL. */
static int change(const char *text, const struct net_sockaddr *address, int interface, enum dns_server_source source)
{
	struct dns_resolve_context *ctx = dns_resolve_get_default();
	const struct dns_server_info *server = &ctx->servers[0];
	const char *texts[] = {text, NULL};
	const struct net_sockaddr *addresses[] = {address, NULL};
	int interfaces[] = {interface, 0};

	/* The functions that remove one server only do it for the ones of an interface */

	const int closed = dns_resolve_close(ctx);

	if (closed && closed != -ENOENT) {
		return closed;
	}

	if (!text && !address) {
		return 0;
	}

	const int rc = dns_resolve_reconfigure_with_interfaces(ctx, text ? texts : NULL, address ? addresses : NULL,
							       interfaces, source);

	/* Zephyr does not tell if there was no space for it */

	return rc ? rc : server->source == source ? 0 : -ENOSPC;
}

/* Nothing in the shell of Zephyr can change which server is asked for names */
static int name_server(const struct shell *sh, size_t argc, char **argv)
{
	static struct net_sockaddr_storage saved;
	static enum dns_server_source source;
	static int interface;
	static bool changed;

	const struct dns_server_info *server = &dns_resolve_get_default()->servers[0];
	int rc = 0;

	if (argc > 1) {
		if (!changed) {
			saved = server->dns_server_addr;
			source = server->source;
			interface = server->if_index;
			changed = true;
		}

		rc = change(argv[1], NULL, 0, DNS_SOURCE_MANUAL);
	} else if (changed) {
		const struct net_sockaddr *address = (const struct net_sockaddr *)&saved;

		rc = change(NULL, address->sa_family ? address : NULL, interface, source);
		changed = rc != 0;
	}

	if (rc) {
		shell_error(sh, "Cannot change the name server: %d", rc);
	}

	return rc;
}

SHELL_CMD_ARG_REGISTER(name_server, NULL, "Ask ADDRESS:PORT for names, or the one from before", name_server, 1, 1);
