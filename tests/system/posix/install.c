/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* An application that only has what "make install" gives: the headers and the libraries. CMakeLists.txt builds it
 * without the source tree, so this is also the list of what an application has to link.
 */

#include <stdio.h>

#include <ocre/ocre.h>
#include <ocre/vfs.h>

int main(void)
{
	int failures = 0;

	if (ocre_initialize(NULL)) {
		failures++;
	} else {
		ocre_deinitialize();
	}

	/* The same lines as Unity, for the summary of all the tests */

	printf("%s:%d:test_install:%s\n", __FILE__, __LINE__, failures ? "FAIL" : "PASS");
	printf("\n-----------------------\n1 Tests %d Failures 0 Ignored\n%s\n", failures, failures ? "FAIL" : "OK");

	return failures;
}
