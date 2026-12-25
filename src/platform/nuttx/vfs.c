/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* In a flat build, <stdio.h> of NuttX also has the types of its own file systems. Two of the names are the same as in
 * vfs.c, so use others there.
 */

#include <stdio.h>

#define file	    ocre_open_file
#define find_driver find_ocre_driver

#include "../../vfs/vfs.c"
