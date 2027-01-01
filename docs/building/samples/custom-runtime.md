<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# custom-runtime

This sample runs containers that are not WebAssembly. It has a complete [runtime engine](../application/CustomRuntime.md) of its own, in a little more than 200 lines. Read it, in `src/samples/custom-runtime`, if you want to add another engine to your application. It is only for Linux.

Its programs are text files with one command per line, and each one is in an [image](../application/CustomRuntime.md#the-image):

```text
echo Hello from a script!
sleep 1
exit 3
```

- `script_runtime.c` is the runtime engine.
- `main.c` registers it, and runs two containers. The first one ends by itself, and the second one is killed.

## Building and running

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary tools for Linux described in the [Building for Linux](../Linux.md) guide.

The sample is a part of the default build. From the root of the repository:

```sh
mkdir build
cd build
cmake ..
make
```

Run it from the same directory:

```sh
./src/samples/custom-runtime/posix/ocre_custom_runtime
```

Between the messages of Ocre, it prints:

```text
Hello from a script!
hello: exit code 3
Sleeping...
forever: terminated by signal 9
```

## Change it

The images are in `src/samples/custom-runtime/images`, each one with its script. To run another script, for example `count`:

1. Write it into the file `count.script` in this directory.
2. Make its image, in the same directory. This needs Docker:

   ```sh
   docker buildx build --platform sample/script --provenance=false --build-arg NAME=count \
       -f Containerfile --output type=oci,dest=count.tar,compression=uncompressed .
   ```

3. In `run()` in `main.c`, change one of the names, such as `hello`, to `count`. It is there twice: to load the image, and to start the container.
4. Run `make` again in the build directory, and then the sample.

[The image](../application/CustomRuntime.md#the-image) explains what is in it.

[Custom runtime engine](../application/CustomRuntime.md) explains all the functions of an engine, and what each one has to do.
