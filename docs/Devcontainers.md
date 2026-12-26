<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Devcontainers

This page is for those who want to build Ocre without installing the tools on their computer. It needs Docker.

A devcontainer is an isolated development environment in a container. It is the same on different machines and operating systems.

It is the fastest and easiest way to develop Ocre in Linux, macOS, and Windows, because it already comes with all the necessary tools for building Ocre and the samples, including wasi-sdk. There are three of them: `linux`, `zephyr` and `nuttx`. Their files are in the `.devcontainer` directory.

More information can be found at [the official Devcontainers documentation](https://containers.dev/).

## Usage

It is recommended to use VS Code devcontainers extension, however if your IDE does not support devcontainers, you can use the [devcontainer-cli](https://github.com/devcontainers/cli) tool.

### VS Code

Install the devcontainer extension for VS Code. Open the root of this repository.

Select "Reopen in Container" in the pop-up notification or select "Reopen in container" in the command palette.

Then select `linux`, `zephyr` or `nuttx` from the command palette. The container will be built and started.

More information can be found at [VS code extension](https://code.visualstudio.com/docs/devcontainers/containers).

### devcontainer-cli

If your IDE does not support devcontainers, you can use the devcontainer-cli tool.

Install the devcontainer-cli:

```sh
npm install -g @devcontainers/cli
```

Open a terminal in the root of this repository.

Build the devcontainer. This needs to be done only once.

In the next steps, you can replace `.devcontainer/linux/devcontainer.json` with `.devcontainer/zephyr/devcontainer.json` if you want to use the Zephyr devcontainer, or with `.devcontainer/nuttx/devcontainer.json` for the NuttX one.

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

To continue development, follow the instructions for Ocre build and development:

- [Get started with Linux](GetStartedLinux.md)
- [Get started with Zephyr](GetStartedZephyr.md)
- [Get started with NuttX](GetStartedNuttx.md)
