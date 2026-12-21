/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef UNITY_CONFIG_H
#define UNITY_CONFIG_H

#ifdef CONFIG_NATIVE_LIBRARY
/* On native_sim, setjmp.h comes from the libc of Zephyr, but setjmp() is linked from the libc of the host. The host
 * needs a larger jmp_buf, so it would write past the end of the Unity structure. Use the compiler builtins, which need
 * five pointers only.
 */
#define UNITY_TEST_PROTECT() (__builtin_setjmp((void **)Unity.AbortFrame) == 0)
#define UNITY_TEST_ABORT()   __builtin_longjmp((void **)Unity.AbortFrame, 1)
#endif

#endif /* UNITY_CONFIG_H */
