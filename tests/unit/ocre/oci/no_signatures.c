/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* CMakeLists.txt compiles this as a firmware without signatures, to see which options are refused */

#include <ocre/platform/config.h>

#undef CONFIG_OCRE_SIGNATURE_P384
#undef CONFIG_OCRE_SIGNATURE_P521

#include "oci/keys.h"

int main(void)
{
	return ocre_oci_keys_are_required() ? 1 : 0;
}
