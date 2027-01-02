<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Devcontainers

A devcontainer has all the tools to build Ocre and the samples, also the ones to compile the programs of containers. So you do not have to install them on your computer. It works in the same way on Linux, macOS and Windows, and only needs Docker.

There are three of them: `linux`, `nuttx` and `zephyr`, one for each system that Ocre can be built for. Their files are in the `.devcontainer` directory. The [documentation of Devcontainers](https://containers.dev/) has more about them in general.

You do not have to use one: the pages for [Linux](Linux.md#tools-for-ubuntu), [NuttX](Nuttx.md#tools-for-ubuntu) and [Zephyr](Zephyr.md#tools-for-ubuntu) also explain how to install the tools.

## Usage

The easiest way is [VS Code](#vs-code). For another editor, or without one, there is the [devcontainer-cli](#devcontainer-cli).

### VS Code

Install the devcontainer extension for VS Code. Open the root of this repository.

Select "Reopen in Container" in the pop-up notification or select "Reopen in container" in the command palette.

Then select `linux`, `nuttx` or `zephyr` from the command palette. The container will be built and started.

More information can be found at [VS Code extension](https://code.visualstudio.com/docs/devcontainers/containers).

### devcontainer-cli

The [devcontainer-cli](https://github.com/devcontainers/cli) is a program for the terminal. Install it:

```sh
npm install -g @devcontainers/cli
```

Open a terminal in the root of this repository.

The next commands are for the devcontainer `linux`. For another one, replace `linux` in the path with `nuttx` or `zephyr`.

Build the devcontainer. You only need to do this once:

```sh
devcontainer build --workspace-folder . --config .devcontainer/linux/devcontainer.json
```

Start the devcontainer. This can be done whenever the container needs to be started.

```sh
devcontainer up --workspace-folder . --config .devcontainer/linux/devcontainer.json
```

Execute a shell inside the devcontainer.

```sh
devcontainer exec --workspace-folder . --config .devcontainer/linux/devcontainer.json bash -i
```

For Linux and NuttX, you get a shell like this one, with your own user name and the name of your directory:

```
ubuntu@a5011ec9afd5:/workspaces/ocre-runtime$
```

For Zephyr, you get a shell like:

```
(zephyr-venv) ubuntu@a5011ec9afd5:/workspaces/ocre-runtime$
```

Note the Python venv is already activated.

On macOS and Windows, a devcontainer cannot reach a board that is connected with USB. Build in the devcontainer, and write the file to the board from your computer. The page of each board has the command.

## Next step

Build Ocre in the devcontainer:

- [Building for Linux](Linux.md)
- [Building for NuttX](Nuttx.md)
- [Building for Zephyr](Zephyr.md)
