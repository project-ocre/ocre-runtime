<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# GitHub Workflows

The CI of Ocre builds and tests every change with [GitHub Actions](https://docs.github.com/actions). To run the same checks on your computer, before you push, check [Tests](tests/README.md).

## When it runs

`main.yml` starts all the others. It runs:

- For each pull request, when it is opened, when there is a new commit, and when a label is added.
- For each push to `main`.
- For each [release](Release.md), before its draft.
- When somebody starts it from the "Actions" tab, or with `gh workflow run main.yml --ref <branch>`. This also builds the images of the Devcontainers again.

A new commit in a pull request cancels the run of the previous one. On `main`, the next run waits instead, because the current one could have to build the [images of the Devcontainers](#images-of-the-devcontainers). A complete run takes about 15 minutes.

```mermaid
flowchart LR
    main[main.yml] --> dl[devcontainer-linux.yml]
    main --> dz[devcontainer-zephyr.yml]
    main --> dn[devcontainer-nuttx.yml]
    main --> docs[docs.yml]
    main --> packages[packages.yml]
    main --> image[oci-image.yml]
    dl --> format[formatting-checks.yml]
    dl --> linux[linux.yml]
    dz --> workspace[zephyr-workspace.yml]
    workspace --> zephyr[zephyr.yml]
    workspace --> systests[zephyr-systests.yml]
    dn --> nuttx[nuttx-systests.yml]
```

## The workflows

They are in `.github/workflows`:

| Workflow | What it does |
|----------|--------------|
| `devcontainer-linux.yml`, `devcontainer-zephyr.yml` and `devcontainer-nuttx.yml` | Build the [images of the Devcontainers](#images-of-the-devcontainers), if necessary |
| `formatting-checks.yml` | [Format of the files, and licenses](tests/README.md#formatting-and-licenses). Also tests the scripts for the [SBOM](Sbom.md) and for a [release](Release.md#test-the-scripts) |
| `docs.yml` | [Renders the documentation](RenderDocs.md) |
| `linux.yml` | Five jobs. **Library:** unit tests, system tests of the library, leaks, and the `mini`, `custom-runtime` and `demo` samples. **Daemon** and **Daemonless:** their system tests and the [end-to-end tests](tests/SystemTests.md#end-to-end-tests), with and without the sanitizer. **Coverage:** the report of the coverage. **Static analysis:** [looks for bugs](tests/StaticAnalysis.md) with cppcheck and clang-tidy |
| `packages.yml` | Builds the [packages for Linux](Packages.md) for x86-64 and Arm, and [tests](tests/PackageTests.md) them in each distribution. Creates their [SBOM](Sbom.md), and checks the licenses |
| `oci-image.yml` | Builds the [OCI image](OciImage.md) for x86-64 and Arm, and [tests](tests/PackageTests.md#oci-image) it with Docker and Podman. Also runs the [end-to-end tests](tests/SystemTests.md#with-the-oci-image) with it. With the input `publish`, which is only for a release, it also writes it to the registry |
| `zephyr-workspace.yml` | Downloads Zephyr, its modules, and the libraries for the Wi-Fi of the ESP32-S3 once, for the next two |
| `zephyr.yml` | Builds the `mini`, `demo` and `firmware` samples for `native_sim/native/64`, `b_u585i_iot02a`, `pico_plus2/rp2350b/m33_0/w` and `esp32s3_devkitc/esp32s3/procpu`. Runs `mini` and `demo` on `native_sim/native/64`. Creates the [SBOM](Sbom.md) of `firmware` for the real boards, checks the licenses, and collects their texts |
| `zephyr-systests.yml` | System tests on `native_sim/native/64`, and on `mps2/an521/cpu0` in QEMU. Also runs the [end-to-end tests](tests/SystemTests.md#end-to-end-tests) with the `firmware` sample on both, in the jobs with the name "Command Line" |
| `nuttx.yml` | Builds the `firmware` sample for NuttX, for the `pimoroni-pico-plus-2-w` and the `esp32s3-devkit`. Creates its [SBOM](Sbom.md), checks the licenses, and collects their texts |
| `nuttx-systests.yml` | [System tests on NuttX](tests/SystemTests.md#nuttx), in its simulator and in QEMU: the library on `mps2-an521`, and the end-to-end tests on `qemu-armv7a`. The simulator runs both |
| `release.yml` | When somebody starts it from the "Actions" tab: checks the version, runs all of `main.yml`, and creates the draft of a [release](Release.md) with the packages, the firmware and the source code |
| `publish-release.yml` | When a signed version tag is pushed: publishes the draft, and then the OCI image with `oci-image.yml`. Start it again from the tag if [the image fails](Release.md#if-the-oci-image-fails) |
| `hardware-bu585.yml` | [Tests on a real board](../tests_hw/README.md). **It is disabled** in `main.yml`, because the computer with the board is offline |

No test runs on real hardware. If your change depends on it, tell in the pull request on which board you tested it.

## If something fails

Open the run from the checks of the pull request. The log of each step has the output of the tests that failed.

In `linux.yml`, there is one job for each group of tests: the library, the daemon, daemonless, the coverage and the static analysis. The first failure in a job hides the results of its next steps. For Zephyr, there is one job for each board in `zephyr.yml`, which builds all the samples, and two for each board in `zephyr-systests.yml`, with several suites. For NuttX, there is one job for each board. The end of the log of `zephyr-systests.yml` and `nuttx-systests.yml` shows which suites failed. In `zephyr.yml`, GitHub cancels the others when one fails, so look for the one that failed, and not for the cancelled ones.

If the failure has nothing to do with your change, such as a download that failed, use "Re-run failed jobs".

## Results

These artifacts are at the bottom of the page of the run:

| Artifact | Content |
|----------|---------|
| `ocre-coverage` | [Coverage report](tests/CoverageReports.md), in HTML |
| `ocre-packages-<format>-<architecture>` | The packages for Linux, and their SBOM |
| `ocre-docs` | The documentation as a website. Open `index.html` |
| `ocre-nuttx-<board>-firmware` | The firmware for NuttX, with its SBOM and [all the licenses](Sbom.md#the-licenses-for-the-users-of-a-firmware) |
| `ocre-zephyr-<board>-<sample>` | The firmware of each sample. For `firmware` on a real board, also its SBOM and all the licenses |
| `release-files` | Only from `release.yml`: all the files of the release |
| `zephyr-workspace` | Zephyr and its modules, only for the other jobs of the same run. After 7 days, "Re-run failed jobs" does not find it anymore, so use "Re-run all jobs" |

`linux.yml` also writes the summary of the coverage as a comment in the pull request, but not if the branch is in a fork.

## Images of the Devcontainers

All the workflows except `docs.yml`, `packages.yml` and `oci-image.yml` run inside the [Devcontainers](Devcontainers.md), so they have the same tools as you. The images are in the registry of GitHub:

- `ghcr.io/project-ocre/ocre-runtime/devcontainer-linux`, for x86-64 and Arm
- `ghcr.io/project-ocre/ocre-runtime/devcontainer-zephyr`, only for x86-64
- `ghcr.io/project-ocre/ocre-runtime/devcontainer-nuttx`, for x86-64 and Arm

They are only built if a pull request changes one of these files. Otherwise, the workflows use the tag `latest`.

| Image | Files |
|-------|-------|
| Linux | `.devcontainer/linux/Dockerfile` |
| Zephyr | `.devcontainer/zephyr/Dockerfile` and `west.yml` |
| NuttX | `.devcontainer/nuttx/Dockerfile` |

The new image has the commit as its tag, and only this run uses it. When the change is in `main`, it is built again as `latest`. A pull request from a fork is not allowed to write to the registry, so a change in these files has to come from a branch in the main repository.

## Change a workflow

- If you add a workflow for the tests, start it from `main.yml`, and use `workflow_call` as its only event. If it runs in a Devcontainer, take the tag from the job that builds it, as the others do.
- Do not write the commands of a test in the workflow. Make a target or a script that also works on a computer, and call it.
- Check the format with `scripts/yml_linter.sh`.
- Your pull request already runs with your changes.
