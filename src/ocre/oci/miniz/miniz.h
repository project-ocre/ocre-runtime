/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* This replaces the miniz.h of miniz. Only its file to decompress is in Ocre, without changes. */

#ifndef OCRE_MINIZ_H
#define OCRE_MINIZ_H

#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME

/* An application can have its own copy of miniz, and the ROM of the ESP32 has one too */

#define tinfl_decompress		 ocre_oci_tinfl_decompress
#define tinfl_decompress_mem_to_callback ocre_oci_tinfl_decompress_mem_to_callback
#define tinfl_decompress_mem_to_heap	 ocre_oci_tinfl_decompress_mem_to_heap
#define tinfl_decompress_mem_to_mem	 ocre_oci_tinfl_decompress_mem_to_mem
#define tinfl_decompressor_alloc	 ocre_oci_tinfl_decompressor_alloc
#define tinfl_decompressor_free		 ocre_oci_tinfl_decompressor_free

#include "miniz_common.h"
#include "miniz_tinfl.h"

#endif /* OCRE_MINIZ_H */
