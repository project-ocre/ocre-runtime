/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <semaphore.h>

#include <sys/stat.h>
#include <sys/types.h>

#include <ocre/container.h>
#include <ocre/runtime/vtable.h>

#include <ocre/platform/config.h>
#include <ocre/platform/file.h>
#include <ocre/platform/log.h>
#include <ocre/platform/memory.h>
#include <ocre/platform/stream.h>
#include <ocre/platform/threads.h>

#include <platform_api_extension.h>
#include <wasm_export.h>

/* The version of the format of the compiled programs */
#include "../../../wasm-micro-runtime/core/config.h"

#include "wasi_vfs.h"

#ifdef CONFIG_OCRE_VFS
#include "../../vfs/vfs_container.h"
#endif

LOG_MODULE_REGISTER(wamr_runtime, CONFIG_OCRE_LOG_LEVEL);

#ifdef CONFIG_OCRE_SHARED_HEAP
/* WAMR can only destroy a shared heap when it is deinitialized. So keep them, for when the memory is used again. */
struct shared_heap {
	void *buffer;
	size_t size;
	wasm_shared_heap_t heap;
	struct shared_heap *next;
};

static struct shared_heap *shared_heaps = NULL;
static sem_t shared_heaps_sem; /* Used as a mutex, because these are scarce on Zephyr */
#endif

struct wamr_context {
	char *buffer;
	size_t size;
	char error_buf[128];
	wasm_module_t module;
	wasm_module_inst_t module_inst; /* NULL if it cannot be killed. Protected by the semaphore. */
	sem_t sem_inst;			/* Used as a mutex, because these are scarce on Zephyr */
	char **argv;
	int argc;
	char **envp;
	int envn;
	int stdout_fd;
	int stderr_fd;
#ifdef CONFIG_OCRE_SHARED_HEAP
	wasm_shared_heap_t shared_heap; /* NULL if it does not have this capability */
#endif
	char **dir_map_list;
	size_t dir_map_list_len;
	struct wasi_vfs *vfs; /* NULL if WAMR serves all the files */
	bool killed;	      /* Protected by the semaphore */
	bool stopped;	      /* It ended because of the signal. Protected by the semaphore */
};

/* Check if WAMR wrote the value returned by the main function at the address of argv. It only does this if the module
 * does not have a _start function. The names are the ones that WAMR looks for, in the same order.
 */
static bool main_returns_value(wasm_module_inst_t module_inst)
{
	static const char *const names[] = {"main", "__main_argc_argv", "_main"};

	if (wasm_runtime_lookup_wasi_start_function(module_inst)) {
		return false;
	}

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		wasm_function_inst_t func = wasm_runtime_lookup_function(module_inst, names[i]);
		if (func) {
			return wasm_func_get_result_count(func, module_inst) > 0;
		}
	}

	return false;
}

static void instance_lock(struct wamr_context *context)
{
	/* WAMR uses signals to interrupt blocking operations */

	while (sem_wait(&context->sem_inst) && errno == EINTR) {
	}
}

static void instance_unlock(struct wamr_context *context)
{
	if (sem_post(&context->sem_inst)) {
		LOG_ERR("Failed to unlock instance: errno=%d", errno);
	}
}

/* The program of the image can already run before its main function: the start section of the module, and _initialize.
 * If this never returns, somebody has to be able to kill it. So the runtime engine does not do it here, but only when
 * Ocre knows the instance. Check execute_start_functions().
 */
static wasm_module_inst_t create_instance(struct wamr_context *context)
{
	struct InstantiationArgs2 *args;

	if (!wasm_runtime_instantiation_args_create(&args)) {
		snprintf(context->error_buf, sizeof(context->error_buf), "not enough memory");
		return NULL;
	}

	/* Its threads get a stack of the same size. The other size is the one of the internal heap. */

	wasm_runtime_instantiation_args_set_default_stack_size(args, CONFIG_OCRE_INTERPRETER_STACK_SIZE);
	wasm_runtime_instantiation_args_set_host_managed_heap_size(args, 8192);
	wasm_runtime_instantiation_args_set_defer_start_functions(args, true);

	wasm_module_inst_t module_inst =
		wasm_runtime_instantiate_ex2(context->module, args, context->error_buf, sizeof(context->error_buf));

	wasm_runtime_instantiation_args_destroy(args);

	return module_inst;
}

/* The runtime engine only knows for _start that this is not an error, and not for main and the start functions */
static bool has_exited(wasm_module_inst_t module_inst)
{
	const char *exception = wasm_runtime_get_exception(module_inst);

	return exception && strstr(exception, "wasi proc exit");
}

/* For how long the output can have no space for the reason below */
#define REPORT_TIMEOUT_MS 1000

/* Tell the user why the program does not run. Its exit code alone does not say it. Whoever has started the container
 * waits for this, so if nobody reads the output, the reason is only in the log of Ocre.
 */
static void report_failure(const struct wamr_context *context, const char *reason)
{
	char text[sizeof(context->error_buf) + 64];
	const int len = snprintf(text, sizeof(text), "The program of the image cannot be executed: %s\n", reason);

	LOG_ERR("Failed to execute the program: %s, for context %p", reason, context);

	/* If there is space, it is enough for this. Not every file can tell it. */

	if (!ocre_platform_wait_for_space(context->stderr_fd, REPORT_TIMEOUT_MS)) {
		LOG_WRN("Nobody reads the output of the container");
	} else if (write(context->stderr_fd, text, len) != len) {
		LOG_WRN("Failed to write this to the output of the container: errno=%d", errno);
	}
}

/* Release what is there. The starting waiter would block forever without this. */
static int not_executed(struct wamr_context *context, wasm_module_inst_t module_inst, char **main_argv, sem_t *sem,
			const char *reason)
{
	report_failure(context, reason);
	free(main_argv);

	if (module_inst) {
		wasm_runtime_deinstantiate(module_inst);
	}

	ocre_wasi_vfs_detach(context->vfs);

	if (sem_post(sem)) {
		LOG_WRN("Failed to signal start semaphore: errno=%d", errno);
	}

	return OCRE_W_EXITCODE(OCRE_EXIT_CODE_NOT_EXECUTED, 0);
}

static int instance_execute(struct wamr_context *context, int stdin_fd, sem_t *sem)
{
	/* The instance copies these, and each one has its own input */

	wasm_runtime_set_wasi_args_ex(context->module, NULL, 0, (const char **)context->dir_map_list,
				      context->dir_map_list_len, (const char **)context->envp, context->envn,
				      context->argv, context->argc, stdin_fd, context->stdout_fd, context->stderr_fd);

	wasm_module_inst_t module_inst = create_instance(context);
	if (!module_inst) {
		return not_executed(context, NULL, NULL, sem, context->error_buf);
	}

	/* If the module does not have a _start function, WAMR gives these to main, and then writes the value that it
	 * returns at this address, over the first pointer. So, it cannot be the argv of the context.
	 */

	char **main_argv = malloc((context->argc + 1) * sizeof(*main_argv));
	if (!main_argv) {
		return not_executed(context, module_inst, NULL, sem, "there is not enough memory");
	}

	memcpy(main_argv, context->argv, (context->argc + 1) * sizeof(*main_argv));

#ifdef CONFIG_OCRE_SHARED_HEAP
	if (context->shared_heap) {
		/* The program would use its own memory instead, and nobody would see it */

		if (!wasm_runtime_attach_shared_heap(module_inst, context->shared_heap)) {
			return not_executed(context, module_inst, main_argv, sem,
					    "its own memory is too large for the shared heap");
		}

		LOG_INF("Shared heap capability enabled");
	}
#endif

	/* Clear any previous exceptions */

	wasm_runtime_clear_exception(module_inst);

	/* WAMR uses the execution environment to interrupt the container when it is killed. If it does not exist yet,
	 * the container could run forever. So, create it now instead of when the main function is executed.
	 */

	if (!ocre_wasi_vfs_attach(context->vfs, module_inst) || !wasm_runtime_get_exec_env_singleton(module_inst)) {
		return not_executed(context, module_inst, main_argv, sem, "there is not enough memory");
	}

	/* From now on, the instance can be killed */

	instance_lock(context);
	context->module_inst = module_inst;
	context->killed = false;
	context->stopped = false;
	instance_unlock(context);

	/* Notify the starting waiter that we are ready
	 * We should notify only after we are ready to process the kill call.
	 * In WAMR, this is managed by the exception message, so we are good if we just cleared the
	 * exception.
	 */

	int rc = sem_post(sem);
	if (rc) {
		LOG_WRN("Failed to signal start semaphore: rc=%d", rc);
	}

	/* Execute the main function, if nothing before it has ended the program */

	const bool returned = wasm_runtime_execute_start_functions(module_inst) &&
			      wasm_application_execute_main(module_inst, context->argc, main_argv);
	const bool exited = !returned && has_exited(module_inst);
	const bool failed = !returned && !exited;

	/* The threads of the container that wait for a virtual file have to end too. WAMR only wakes up the ones that
	 * wait for its own files. If main returns in a module without _start, the other threads continue.
	 */

	if (!returned || wasm_runtime_lookup_wasi_start_function(module_inst)) {
		ocre_wasi_vfs_interrupt(context->vfs);
	}

	/* This also waits for the other threads of the container, which can still be using the resources below */

	int exit_code = wasm_runtime_get_wasi_exit_code(module_inst);

	LOG_INF("Context %p ended", context);

	if (returned && main_returns_value(module_inst)) {
		memcpy(&exit_code, main_argv, sizeof(exit_code));
	}

	free(main_argv);

	/* Do not allow it to be killed while it is being destroyed. If it is being killed right now, wait. */

	instance_lock(context);
	context->module_inst = NULL;
	bool killed = context->killed;
	bool stopped = context->stopped;
	instance_unlock(context);

	/* It is not an error if the user requested it */

	if (failed && !killed && !stopped) {
		const char *exception = wasm_runtime_get_exception(module_inst);
		LOG_ERR("Main function returned error in context %p exception: %s", context,
			exception ? exception : "None");
	}

	ocre_wasi_vfs_interrupt(context->vfs);
	wasm_runtime_deinstantiate(module_inst);
	ocre_wasi_vfs_detach(context->vfs);

	/* There is no exit code if it was aborted by an exception. Being killed is also an exception, and so is what
	 * the C library does if there is no handler for the signal.
	 */

	if (failed && killed) {
		return OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL);
	}

	if (failed) {
		return OCRE_W_EXITCODE(0, stopped ? OCRE_SIGNAL_TERM : OCRE_SIGNAL_ABORT);
	}

	return OCRE_W_EXITCODE(exit_code, 0);
}

static int instance_thread_execute(void *arg, int stdin_fd, sem_t *sem)
{
	struct wamr_context *context = arg;

	wasm_runtime_init_thread_env();

	int ret = instance_execute(context, stdin_fd, sem);

	wasm_runtime_destroy_thread_env();

	return ret;
}

#ifdef CONFIG_OCRE_CONTAINER_STACK_SIZE
static void *full_init_thread(void *arg)
{
	if (!wasm_runtime_full_init(arg)) {
		return NULL;
	}

	/* Only release what WAMR keeps for the current thread */

	wasm_runtime_destroy_thread_env();

	return arg;
}

/* WAMR prepares the current thread to run containers, which writes to its whole stack. The one of the main thread is
 * usually 8 MB, and it never runs a container. So, use a temporary thread instead.
 */
static bool full_init(RuntimeInitArgs *init_args)
{
	pthread_t thread;
	pthread_attr_t attr;
	void *result = NULL;

	int rc = pthread_attr_init(&attr);
	if (rc) {
		LOG_ERR("Failed to initialize pthread attribute: rc=%d", rc);
		return false;
	}

	rc = pthread_attr_setstacksize(&attr, CONFIG_OCRE_CONTAINER_STACK_SIZE);
	if (!rc) {
		rc = pthread_create(&thread, &attr, full_init_thread, init_args);
	}

	pthread_attr_destroy(&attr);

	if (rc) {
		LOG_ERR("Failed to create thread: rc=%d", rc);
		return false;
	}

	pthread_join(thread, &result);

	return result != NULL;
}
#else
static bool full_init(RuntimeInitArgs *init_args)
{
	return wasm_runtime_full_init(init_args);
}
#endif

#ifdef CONFIG_OCRE_SHARED_HEAP
static wasm_shared_heap_t get_shared_heap(void *buffer, size_t size)
{
	struct shared_heap *shared_heap;

	while (sem_wait(&shared_heaps_sem)) {
		if (errno != EINTR) {
			LOG_ERR("Failed to wait for semaphore: errno=%d", errno);
			return NULL;
		}
	}

	for (shared_heap = shared_heaps; shared_heap; shared_heap = shared_heap->next) {
		if (shared_heap->buffer == buffer && shared_heap->size == size) {
			goto finish;
		}
	}

	shared_heap = malloc(sizeof(struct shared_heap));
	if (!shared_heap) {
		goto finish;
	}

	SharedHeapInitArgs init_args = {
		.pre_allocated_addr = buffer,
		.size = size,
	};

	shared_heap->buffer = buffer;
	shared_heap->size = size;
	shared_heap->heap = wasm_runtime_create_shared_heap(&init_args);
	if (!shared_heap->heap) {
		free(shared_heap);
		shared_heap = NULL;
		goto finish;
	}

	shared_heap->next = shared_heaps;
	shared_heaps = shared_heap;

finish:
	sem_post(&shared_heaps_sem);

	if (!shared_heap) {
		LOG_ERR("Failed to create shared heap");
		return NULL;
	}

	return shared_heap->heap;
}
#endif

static int runtime_init(void)
{
	RuntimeInitArgs init_args;
	memset(&init_args, 0, sizeof(RuntimeInitArgs));
	init_args.mem_alloc_type = Alloc_With_Allocator;
	init_args.mem_alloc_option.allocator.malloc_func = ocre_platform_malloc;
	init_args.mem_alloc_option.allocator.free_func = ocre_platform_free;
	init_args.mem_alloc_option.allocator.realloc_func = ocre_platform_realloc;

	if (!full_init(&init_args)) {
		LOG_ERR("Failed to initialize the WAMR runtime");
		return -1;
	}

	wasm_runtime_set_log_level(CONFIG_OCRE_WAMR_LOG_LEVEL);

#ifdef OS_ENABLE_WAKEUP_BLOCKING_OP
	/* On NuttX, the signal handler to interrupt a container is lost when a program ends, but the variables stay. If
	 * it ended without wasm_runtime_destroy(), the runtime engine believes that it still has everything. */

	if (os_blocking_op_init()) {
		LOG_ERR("Failed to install the signal handler to interrupt containers");
		goto error_runtime;
	}
#endif

	if (!ocre_wasi_vfs_init()) {
		goto error_runtime;
	}

#ifdef CONFIG_OCRE_SHARED_HEAP
	if (sem_init(&shared_heaps_sem, 0, 1)) {
		LOG_ERR("Failed to initialize semaphore: errno=%d", errno);
		goto error_runtime;
	}
#endif

	return 0;

error_runtime:
	wasm_runtime_destroy();

	return -1;
}

static int runtime_deinit(void)
{
	ocre_wasi_vfs_deinit();

	ocre_platform_wait_container_threads();

	wasm_runtime_destroy();

#ifdef CONFIG_OCRE_SHARED_HEAP
	while (shared_heaps) {
		struct shared_heap *next = shared_heaps->next;

		free(shared_heaps);
		shared_heaps = next;
	}

	sem_destroy(&shared_heaps_sem);
#endif

	return 0;
}

/* Check if an image was built for the functions of ocre:api, which do not exist anymore. The runtime engine loads it,
 * and only ends the container when it calls one of them. An application can register functions with the same names by
 * itself.
 */
static bool needs_ocre_api(wasm_module_t module, struct ocre_error *error)
{
	const int32_t count = wasm_runtime_get_import_count(module);

	for (int32_t i = 0; i < count; i++) {
		wasm_import_t import;

		wasm_runtime_get_import_type(module, i, &import);

		if (import.kind == WASM_IMPORT_EXPORT_KIND_FUNC && !import.linked &&
		    !strcmp(import.module_name, "env") && !strncmp(import.name, "ocre_", strlen("ocre_"))) {
			ocre_error_set(error, OCRE_ERROR_FAILED,
				       "The image needs '%s' of 'ocre:api', which does not exist anymore. Use virtual "
				       "files instead",
				       import.name);
			return true;
		}
	}

	return false;
}

/* Copy until the delimiter or the end, without the '\\' that take away the meaning of a character. Returns where it
 * stopped in the text, and moves out to the end of the copy.
 */
static const char *copy_part(const char *text, char delimiter, char **out)
{
	while (*text && *text != delimiter) {
		text += text[0] == '\\' && text[1] ? 1 : 0;
		*(*out)++ = *text++;
	}

	**out = '\0';

	return text;
}

/* If the device is a directory that can be written, get it in the form for WAMR, which is PATH::SOURCE. Returns NULL
 * for everything else, which needs the virtual files, and without memory. Then errno is ENOMEM.
 */
static char *get_mapping(const char *device)
{
	static const char driver[] = "=bind,src=";
	struct stat st;
	char *mapping = malloc(strlen(device) + 1);

	if (!mapping) {
		errno = ENOMEM;
		return NULL;
	}

	char *out = mapping;
	const char *rest = copy_part(device, '=', &out);

	/* WAMR would not find the end of the path */

	if (strncmp(rest, driver, strlen(driver)) || strchr(mapping, ':')) {
		goto error;
	}

	*out++ = ':';
	*out++ = ':';

	const char *source = out;

	/* After a ',' there is another option */

	if (*copy_part(rest + strlen(driver), ',', &out) || *source != '/') {
		goto error;
	}

	/* If it does not exist, it could still be there when the container starts. Otherwise it does not start. */

	if (stat(source, &st) || S_ISDIR(st.st_mode)) {
		return mapping;
	}

error:
	free(mapping);
	errno = 0;

	return NULL;
}

/* The image could need something else than a directory. The virtual files are only there for the comparison. */
static int check_directories(const char **devices, const struct ocre_runtime_create_args *args)
{
	int rc = 0;

#ifdef CONFIG_OCRE_VFS
	if (args->check_files) {
		struct ocre_vfs *vfs =
			ocre_vfs_create((const char *const *)devices, args->context_workdir, NULL, args->error);

		rc = vfs ? args->check_files(args->check_files_arg, vfs) : -1;

		if (vfs) {
			ocre_vfs_destroy(vfs);
		}
	}
#else
	(void)devices;
	(void)args;
#endif

	return rc;
}

/* Prepare the files of the container. If there are only directories that can be written, WAMR serves them alone, which
 * is faster and does not need the virtual files.
 */
static int add_devices(struct wamr_context *context, const char **devices, const struct ocre_runtime_create_args *args)
{
	size_t count = 0;
	struct ocre_error *error = args->error;

	while (devices && devices[count]) {
		count++;
	}

	if (!count) {
		return 0;
	}

	context->dir_map_list = calloc(count + 1, sizeof(char *));
	if (!context->dir_map_list) {
		LOG_ERR("Failed to allocate memory for dir_map_list");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	for (size_t i = 0; i < count; i++) {
		context->dir_map_list[i] = get_mapping(devices[i]);
		if (!context->dir_map_list[i] && errno == ENOMEM) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			return -1;
		}

		if (!context->dir_map_list[i]) {
			break;
		}

		context->dir_map_list_len++;
	}

	if (context->dir_map_list_len == count) {
		return check_directories(devices, args);
	}

#ifdef CONFIG_OCRE_VFS
	while (context->dir_map_list_len) {
		free(context->dir_map_list[--context->dir_map_list_len]);
		context->dir_map_list[context->dir_map_list_len] = NULL;
	}

	context->vfs = ocre_wasi_vfs_create(context->module, devices, args, &context->dir_map_list,
					    &context->dir_map_list_len);

	return context->vfs ? 0 : -1;
#else
	ocre_error_set(error, OCRE_ERROR_FAILED,
		       "'%s' needs the virtual files, which are not enabled. Without them, a container can only have "
		       "directories that it can write",
		       devices[context->dir_map_list_len]);

	return -1;
#endif
}

#ifdef CONFIG_OCRE_VFS_NET
/* The capability "networking" is a short form of this device. Returns a new array with the same strings. */
static const char **add_network(const char **devices, struct ocre_error *error)
{
	size_t count = 0;

	while (devices && devices[count]) {
		count++;
	}

	const char **all = malloc((count + 2) * sizeof(*all));
	if (!all) {
		LOG_ERR("Failed to allocate memory for the devices");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	all[0] = "/net=net";
	if (count) {
		memcpy(all + 1, devices, count * sizeof(*all));
	}
	all[count + 1] = NULL;

	return all;
}
#endif

/* Load the file of the image. The user knows its name, and not its path. */
static bool load_image(struct wamr_context *context, const struct ocre_runtime_create_args *args)
{
	struct ocre_error *error = args->error;
	const char *name = args->image ? args->image : args->img_path;

	context->size = args->img_size;
	context->buffer = ocre_platform_load_file(args->img_path, args->img_offset, &context->size);
	if (!context->buffer) {
		const int saved_errno = errno;

		if (saved_errno == ENOENT) {
			ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Image '%s' does not exist", name);
		} else if (saved_errno == ENOMEM) {
			ocre_error_set(error, OCRE_ERROR_FAILED,
				       "The program has %zu KB, and no free block of memory is large enough",
				       (args->img_size + 1023) / 1024);
		} else {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to load the image '%s': %s", name,
				       strerror(saved_errno));
		}

		return false;
	}

	LOG_INF("Buffer loaded successfully: %p", context->buffer);

	context->module = wasm_runtime_load((uint8_t *)context->buffer, context->size, context->error_buf,
					    sizeof(context->error_buf));
	if (!context->module) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The image '%s' cannot be used: %s", name, context->error_buf);
		return false;
	}

	return !needs_ocre_api(context->module, error);
}

static void *instance_create(const struct ocre_runtime_create_args *args)
{
	struct ocre_error *error = args->error;
	struct wamr_context *context = NULL;
	const char **devices = args->devices;
	const char **with_network = NULL; /* The devices, if there is one more */

	if (!args->img_path) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no path of an image");
		return NULL;
	}

	context = malloc(sizeof(struct wamr_context));
	if (!context) {
		LOG_ERR("Failed to allocate memory for context size=%zu errno=%d", sizeof(struct wamr_context), errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		goto error;
	}

	memset(context, 0, sizeof(struct wamr_context));

	if (sem_init(&context->sem_inst, 0, 1)) {
		LOG_ERR("Failed to initialize instance semaphore: errno=%d", errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to initialize the runtime engine");
		free(context);
		return NULL;
	}

	/* For envp we can just keep a reference
	 * as the container is guaranteed to only free it after our destruction
	 */

	context->envp = (char **)args->envp;

	while (context->envp && context->envp[context->envn]) {
		context->envn++;
	}

	/* We need to insert argv[0]. We can keep a shallow copy, because
	 * the container is guaranteed to only free it after us
	 */

	int argc = 0;
	while (args->argv && args->argv[argc]) {
		argc++;
	}

	/* 2 more: app name and NULL */

	context->argv = malloc(sizeof(char *) * (argc + 2));
	if (!context->argv) {
		LOG_ERR("Failed to allocate memory for argv");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		goto error;
	}

	memset(context->argv, 0, sizeof(char *) * (argc + 2));

	context->argv[0] = strdup(args->program ? args->program : args->img_path);
	if (!context->argv[0]) {
		LOG_ERR("Failed to allocate memory for argv");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		goto error;
	}

	for (int i = 0; i < argc; i++) {
		context->argv[i + 1] = (char *)args->argv[i];
	}

	context->argc = argc + 1;
	context->stdout_fd = args->stdout_fd ? args->stdout_fd : STDOUT_FILENO;
	context->stderr_fd = args->stderr_fd ? args->stderr_fd : STDERR_FILENO;

	if (!load_image(context, args)) {
		goto error;
	}

	/* Process capabilities */

	for (const char **cap = args->capabilities; cap && *cap; cap++) {
		if (!strcmp(*cap, "ocre:shared_heap")) {
#ifdef CONFIG_OCRE_SHARED_HEAP
			context->shared_heap = get_shared_heap(args->shared_heap, args->shared_heap_size);
			if (!context->shared_heap) {
				/* The details are in the log */

				ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to create the shared heap");
				goto error;
			}
#else
			/* Otherwise, the container would run without the memory that it asked for */

			ocre_error_set(
				error, OCRE_ERROR_FAILED,
				"The capability 'ocre:shared_heap' is not in this build: CONFIG_OCRE_SHARED_HEAP");
			goto error;
#endif
		} else if (!strcmp(*cap, "ocre:api")) {
			/* Otherwise, the container would only fail when it needs it */

			ocre_error_set(
				error, OCRE_ERROR_FAILED,
				"The capability 'ocre:api' does not exist anymore. Use virtual files instead, with the "
				"option '-D'");
			goto error;
		}
#if defined(CONFIG_OCRE_NETWORKING) || defined(CONFIG_OCRE_VFS_NET)
		else if (!strcmp(*cap, "networking")) {
#ifdef CONFIG_OCRE_VFS_NET
			if (!with_network) {
				with_network = add_network(devices, error);
				if (!with_network) {
					goto error;
				}

				devices = with_network;
			}
#endif
#ifdef CONFIG_OCRE_NETWORKING
			/* For the images that use the functions for sockets of the runtime engine */

			static const char *addr_pool[] = {
				"0.0.0.0/0",
			};

			wasm_runtime_set_wasi_addr_pool(context->module, addr_pool,
							sizeof(addr_pool) / sizeof(addr_pool[0]));

			static const char *ns_lookup_pool[] = {"*"};

			wasm_runtime_set_wasi_ns_lookup_pool(context->module, ns_lookup_pool,
							     sizeof(ns_lookup_pool) / sizeof(ns_lookup_pool[0]));
#endif

			LOG_INF("Network capability enabled");
		}
#endif
	}

	if (add_devices(context, devices, args)) {
		goto error;
	}

	free(with_network);

	return context;

error:
	free(with_network);

	if (context) {
		if (context->module) {
			wasm_runtime_unload(context->module);
		}

		if (context->buffer) {
			ocre_platform_unload_file(context->buffer, context->size);
			context->buffer = NULL;
		}

		for (char **dir_map = context->dir_map_list; dir_map && *dir_map; dir_map++) {
			free(*dir_map);
		}

		free(context->dir_map_list);

		context->dir_map_list = NULL;

		/* Only free what we allocated */

		if (context->argv) {
			free(context->argv[0]);
		}

		free(context->argv);

		sem_destroy(&context->sem_inst);
	}

	free(context);

	return NULL;
}

/* The function raise() of the C library in the container, which calls the handler of the application. NULL if the
 * application does not export it.
 */
static wasm_function_inst_t find_raise(wasm_module_inst_t module_inst)
{
	wasm_valkind_t type;
	wasm_function_inst_t function = wasm_runtime_lookup_function(module_inst, "raise");

	if (!function || wasm_func_get_param_count(function, module_inst) != 1 ||
	    wasm_func_get_result_count(function, module_inst) != 1) {
		return NULL;
	}

	wasm_func_get_param_types(function, module_inst, &type);
	if (type != WASM_I32) {
		return NULL;
	}

	wasm_func_get_result_types(function, module_inst, &type);

	return type == WASM_I32 ? function : NULL;
}

/* This runs in the thread of the container */
static void raise_signal(wasm_exec_env_t exec_env, void *user_data)
{
	struct wamr_context *context = user_data;
	uint32_t argv[] = {OCRE_SIGNAL_TERM};

	wasm_module_inst_t module_inst = wasm_runtime_get_module_inst(exec_env);

	/* If it fails, there is an exception, which ends the container. After a handler, the program continues, and
	 * what it does then is not because of the signal.
	 */

	if (wasm_runtime_call_wasm(exec_env, find_raise(module_inst), 1, argv)) {
		return;
	}

	/* Without a handler, the C library calls abort(), which is this instruction. Any other exception is an error in
	 * the handler.
	 */

	const char *exception = wasm_runtime_get_exception(module_inst);

	if (exception && strstr(exception, "unreachable")) {
		instance_lock(context);
		context->stopped = true;
		instance_unlock(context);
	}
}

static int instance_stop(void *runtime_context)
{
	int ret = -1;
	struct wamr_context *context = runtime_context;

	if (!context) {
		return -1;
	}

	instance_lock(context);

	if (!context->module_inst) {
		LOG_WRN("Context %p has no running instance", context);
	} else {
		ret = 0;

		if (find_raise(context->module_inst)) {
			/* This fails if it was already requested, which is fine */

			wasm_runtime_interrupt(wasm_runtime_get_exec_env_singleton(context->module_inst), raise_signal,
					       context);
			ocre_wasi_vfs_wake(context->vfs);
		} else {
			/* There cannot be a handler, and without it the signal ends a program */

			context->stopped = true;
			wasm_runtime_terminate(context->module_inst);
			ocre_wasi_vfs_interrupt(context->vfs);
		}
	}

	instance_unlock(context);

	return ret;
}

static int instance_kill(void *runtime_context)
{
	struct wamr_context *context = runtime_context;

	if (!context) {
		return -1;
	}

	/* The instance only exists while the main function of the container is running */

	int ret = -1;

	instance_lock(context);

	if (context->module_inst) {
		wasm_runtime_terminate(context->module_inst);
		ocre_wasi_vfs_interrupt(context->vfs);
		context->killed = true;
		ret = 0;
	} else {
		LOG_WRN("Context %p has no running instance", context);
	}

	instance_unlock(context);

	return ret;
}

static int instance_pause(void *runtime_context)
{
	int ret = -1;
	struct wamr_context *context = runtime_context;

	if (!context) {
		return -1;
	}

	instance_lock(context);

	if (context->module_inst && wasm_runtime_suspend(context->module_inst)) {
		ret = 0;
	} else {
		LOG_WRN("Context %p has no running instance", context);
	}

	instance_unlock(context);

	return ret;
}

static int instance_unpause(void *runtime_context)
{
	struct wamr_context *context = runtime_context;

	if (!context) {
		return -1;
	}

	instance_lock(context);

	/* If there is no instance, it has just ended, and there is nothing to do */

	if (context->module_inst) {
		wasm_runtime_resume(context->module_inst);
	}

	instance_unlock(context);

	return 0;
}

static int instance_destroy(void *runtime_context)
{
	struct wamr_context *context = runtime_context;

	if (!context) {
		return -1;
	}

	ocre_wasi_vfs_destroy(context->vfs);
	wasm_runtime_unload(context->module);

	if (ocre_platform_unload_file(context->buffer, context->size)) {
		LOG_ERR("Failed to unload file");
	}
	context->buffer = NULL;

	for (char **dir_map = context->dir_map_list; dir_map && *dir_map; dir_map++) {
		free(*dir_map);
	}

	free(context->dir_map_list);

	free(context->argv[0]);
	free(context->argv);

	sem_destroy(&context->sem_inst);

	free(context);

	return 0;
}

/* What wamrc calls the processor is in docs/containers/ImageFormat.md */
#if !WASM_ENABLE_AOT
#elif defined(__x86_64__)
#define AOT_PLATFORM "wasip1/amd64"
#elif defined(__aarch64__)
#define AOT_PLATFORM "wasip1/arm64"
#elif defined(__ARM_ARCH_7A__)
#define AOT_PLATFORM "wasip1/arm/v7"
#elif defined(__ARM_ARCH_8M_MAIN__)
#define AOT_PLATFORM "wasip1/arm/v8m"
#elif defined(CONFIG_SOC_SERIES_ESP32S3) || defined(CONFIG_ARCH_CHIP_ESP32S3)
#define AOT_PLATFORM "wasip1/xtensa/esp32s3"
#endif

/* The compiled programs are faster, so they are the best ones */
static const char *const platforms[] = {
#ifdef AOT_PLATFORM
	AOT_PLATFORM,
#endif
	"wasip1/wasm/lime1",
	"wasip1/wasm",
	NULL,
};

#define TO_TEXT(value)	     #value
#define VALUE_TO_TEXT(value) TO_TEXT(value)

const struct ocre_runtime_vtable ocre_wamr_vtable = {
	.runtime_name = "wamr/wasip1",
	.platforms = platforms,
#ifdef AOT_PLATFORM
	.aot = "wamr-" VALUE_TO_TEXT(AOT_CURRENT_VERSION),
#endif
	.init = runtime_init,
	.deinit = runtime_deinit,
	.create = instance_create,
	.destroy = instance_destroy,
	.thread_execute = instance_thread_execute,
	.stop = instance_stop,
	.kill = instance_kill,
	.pause = instance_pause,
	.unpause = instance_unpause,
};
