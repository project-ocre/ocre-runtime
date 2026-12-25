<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

![Ocre logo](ocre_logo.jpg "Ocre")

# Ocre

[![Main](https://github.com/project-ocre/ocre-runtime/actions/workflows/main.yml/badge.svg)](https://github.com/project-ocre/ocre-runtime/actions/workflows/main.yml)
[![OpenSSF Best Practices](https://www.bestpractices.dev/projects/9691/badge)](https://www.bestpractices.dev/projects/9691)
[![slack](https://img.shields.io/badge/slack-ocre-brightgreen.svg?logo=slack)](https://lfedge.slack.com/archives/C07F190CC3X)

Powered by WebAssembly, the Ocre runtime is available in both Zephyr and Linux variants and supports OCI-like application containers. It is much lighter than traditional container runtimes like Docker.

With Ocre, developers can run the exact same application container binaries written in choice of programming language on both the Linux and Zephyr-based runtime versions spanning CPU and MCU-based devices.

Our mission is to make it as easy to develop and securely deploy apps for the billions of embedded devices in the physical world as it is in the cloud.

## What it can do

|  | Linux | Zephyr |
| --- | :---: | :---: |
| Run containers, several at the same time | ✅ | ✅ |
| [Command line](docs/OcreCli.md): `run`, `ps`, `logs`, `attach`, `stop` and more | ✅ | ✅ |
| Download images | `http`, `https` | `http`, `https` |
| Files, mounts and named volumes | ✅ | ✅ |
| Network | ✅ | ✅ |
| Start a container again after it fails | ✅ | Not yet |
| One process for each container | ✅ | Not applicable |

The containers are WebAssembly programs with WASI. They can be written in any language that compiles to it, such as C, C++ or Rust. Ocre cannot run the images made for Docker.

## Try it on Linux

You need [Docker](https://docs.docker.com/engine/install/), or the [tools on your computer](docs/NativeBuild.md). This uses our image with all the tools:

```sh
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
cd ocre-runtime
docker run --rm -it --init -v "$PWD:/ocre" -w /ocre ghcr.io/project-ocre/ocre-runtime/devcontainer-linux bash
```

Build Ocre, together with an image for a first container:

```sh
cmake -B build -DOCRE_SDK_PRELOADED_IMAGES=hello-world.wasm
make -C build -j4
cd build
alias ocre=./src/programs/daemonless/ocre
```

And run it:

```sh
ocre run hello-world.wasm
ocre ps
ocre images
```

Next: [write your own container](docs/CreateAndRunCustomContainer.md), or read about [all the commands](docs/OcreCli.md).

To use Ocre on a computer or a Raspberry Pi, with a service that starts the containers together with the system, there are [packages](docs/Packages.md) for Debian, Ubuntu, Raspberry Pi OS and Fedora. There is also an [OCI image](docs/OciImage.md) with Ocre inside, for Docker and Podman.

## Try it on Zephyr

This runs the firmware in the simulator of Zephyr, so you do not need a board. [Set up the tools](docs/GetStartedZephyr.md) first, and then, in the workspace:

```sh
west build -p always -b native_sim/native/64 ocre-runtime/src/samples/firmware/zephyr -- -DOCRE_SDK_PRELOADED_IMAGES=hello-world.wasm
west build -t run
```

In the shell that appears:

```
ocre:~$ ocre run hello-world.wasm
```

These boards are supported. Others can work too: check [how to add one](docs/AddZephyrBoard.md).

| Board | Name in Zephyr |
| --- | --- |
| [Simulator](docs/boards/zephyr/native_sim.md) | `native_sim/native/64`, `native_sim` |
| [Pimoroni Pico Plus 2 W](docs/boards/zephyr/pico_plus2.md) | `pico_plus2/rp2350b/m33_0/w` |
| [ST B-U585I-IOT02A](docs/boards/zephyr/b_u585i_iot02a.md) | `b_u585i_iot02a` |
| [Espressif ESP32-S3-DevKitC](docs/boards/zephyr/esp32s3_devkitc.md) | `esp32s3_devkitc/esp32s3/procpu` |

## Documentation

The [documentation](docs/README.md) has everything else. Some good places to start:

- [Architecture](docs/Architecture.md): how it works
- [Writing containers](docs/WritingContainers.md): what a container can do, and its limits
- Ocre in your [Linux application](docs/EmbeddingOcre.md) or your [firmware](docs/CustomZephyrApplication.md)
- [How to contribute](.github/CONTRIBUTING.md)

## License

Distributed under the Apache License 2.0. See [LICENSE](https://github.com/project-ocre/ocre-runtime/blob/main/LICENSE) for more information.

---

## More Info

- **[Website](https://lfedge.org/projects/ocre/)**: For a high-level overview of the Ocre project, and its goals, visit our website.
- **[Docs](https://docs.project-ocre.org/)**: For more detailed information about the Ocre runtime, visit Ocre docs.
- **[Wiki](https://lf-edge.atlassian.net/wiki/spaces/OCRE/overview?homepageId=14909442)**: For a full project overview, FAQs, project roadmap, and governance information, visit the Ocre Wiki.
- **[Slack](https://lfedge.slack.com/archives/C07F190CC3X)**: If you need support or simply want to discuss all things Ocre, head on over to our Slack channel (`#ocre`) on LFEdge's Slack org.
- **[Mailing list](https://lists.lfedge.org/g/Ocre-TSC)**: Join the Ocre Technical Steering Committee (TSC) mailing list to stay up to date with important project announcements, discussions, and meetings.
