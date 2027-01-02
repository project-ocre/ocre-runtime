<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# GitHub workflows

This page is for everybody who opens a pull request, or changes a workflow. It explains what the CI of Ocre does, where the results are, and what to do if something fails.

The CI builds and tests every change with [GitHub Actions](https://docs.github.com/actions). To run the same checks on your computer, before you push, check the [test overview](tests/README.md).

## When it runs

`main.yml` starts all the others. It runs:

- For each pull request, when it is opened or opened again, when there is a new commit, and when a label is added.
- For each push to `main`.
- When somebody starts it from the "Actions" tab, or with `gh workflow run main.yml --ref <branch>`. This also builds the images of the Devcontainers again.

A new commit in a pull request cancels the run of the previous one. On `main`, the next run waits instead, because the current one could have to build the [images of the Devcontainers](#images-of-the-devcontainers), and the next one would have to begin again. If more pushes arrive in the meantime, only the last one waits, and GitHub cancels the others. So not every commit of `main` has a run. A complete run takes about 20 minutes, if no other one is running.

`main.yml` calls each of the other workflows itself, with `workflow_call`. The diagram shows the order: a workflow starts when the one on its left has finished. For example, `linux.yml` waits for `devcontainer-linux.yml`, because it runs in that image.

```mermaid
flowchart LR
    main[main.yml] --> devlinux[devcontainer-linux.yml]
    main --> devnuttx[devcontainer-nuttx.yml]
    main --> devzephyr[devcontainer-zephyr.yml]
    main --> docs[docs.yml]
    main --> packages[packages.yml]
    main --> image[oci-image.yml]
    devlinux --> quick[quick-checks.yml]
    devlinux --> linux[linux.yml]
    devnuttx --> nuttx[nuttx.yml]
    devnuttx --> nuttxsystests[nuttx-systests.yml]
    devzephyr --> workspace[zephyr-workspace.yml]
    workspace --> zephyr[zephyr.yml]
    workspace --> zephyrsystests[zephyr-systests.yml]
    linux --> coverage[coverage.yml]
    nuttxsystests --> coverage
    zephyrsystests --> coverage
```

Two more workflows are only for a [release](Release.md). `release.yml` calls none of the workflows above. It takes the files of a run of `main.yml` that has already finished. `publish-release.yml` calls one:

```mermaid
flowchart LR
    main[main.yml] -. files .-> release[release.yml]
    publish[publish-release.yml] --> image[oci-image.yml]
```

Nothing calls `hardware-bu585.yml` at the moment.

## The workflows

They are in `.github/workflows`:

| Workflow | What it does |
|----------|--------------|
| `devcontainer-linux.yml`, `devcontainer-nuttx.yml` and `devcontainer-zephyr.yml` | Build the [images of the Devcontainers](#images-of-the-devcontainers), if necessary |
| `quick-checks.yml` | [Format of the files, and licenses](tests/README.md#formatting-and-licenses). Also tests the scripts for the [SBOM](Sbom.md), for a [release](Release.md#test-the-scripts) and for the images of the Devcontainers, for the documentation ([text for some readers](RenderDocs.md#text-for-some-readers), and [pages of the Ocre SDK](RenderDocs.md#pages-of-the-ocre-sdk)), for the trusted certificates and keys, for running tests in parallel, for the terminals of the end-to-end tests, and for the [list of the required jobs](#the-required-check). Compares the [options for NuttX and Zephyr](../how-it-works/Platform.md), and tests the script that checks the features of the firmware |
| `docs.yml` | [Renders the documentation](RenderDocs.md), which also checks that [each sample has a page](RenderDocs.md#samples), and builds the [manual pages](RenderDocs.md#manual-pages). It also checks the comments in the [internal headers](RenderDocs.md#internal-functions) |
| `linux.yml` | Ten jobs. **Library:** unit tests, system tests of the library, both also with the sanitizer for [data races](tests/README.md#sanitizers), and the `mini`, `custom-runtime` and `demo` samples. It also checks that the [programs of the tests](tests/SystemTests.md#programs-for-the-containers) match their headers. **Daemon** and **Daemonless:** their system tests and the [end-to-end tests](tests/EndToEndTests.md), with and without the sanitizer. **Daemon over TCP:** the end-to-end tests [over the network](tests/EndToEndTests.md#on-linux), without and with a key. **Pins:** the ones for the devices, with the [pins of the kernel](tests/EndToEndTests.md#pins-on-linux). **Coverage:** the same tests again, to measure which lines they execute. **Static analysis:** [looks for bugs](tests/StaticAnalysis.md) with cppcheck and clang-tidy. **Leaks:** the [leak checks](tests/LeakChecks.md), and the [unit tests with 32 bits](tests/UnitTests.md#32-bits). **Library (arm64)** and **Daemonless (arm64):** the same unit, system and end-to-end tests on 64-bit Arm, but not the samples, and [without most of the sanitizers](#processors) |
| `packages.yml` | Builds the [packages for Linux](../using/Packages.md) for x86-64 and Arm, and [tests](tests/PackageTests.md) them in each distribution. Creates their [SBOM](Sbom.md), and checks the licenses |
| `oci-image.yml` | Builds the [OCI image with Ocre](../using/OciImage.md) for x86-64 and Arm, and [tests](tests/PackageTests.md#oci-image) it with Docker and Podman. Also runs the [end-to-end tests](tests/EndToEndTests.md#with-the-oci-image) with it. With the input `publish`, which is only for a release, it also writes it to the registry |
| `nuttx.yml` | Builds the `firmware`, `mini` and `demo` samples for NuttX, for the `pimoroni-pico-plus-2-w` and the `esp32s3-devkit`. Creates the [SBOM](Sbom.md) of `firmware`, checks the licenses, and collects their texts. Also checks that `firmware` has [all the features](tests/EndToEndTests.md#the-firmware-for-the-users). Builds `mini` and `demo` for the simulator, and runs them there. Builds `firmware` for the simulator and QEMU, and [tests it as the users get it](tests/EndToEndTests.md#the-firmware-for-the-users) |
| `nuttx-systests.yml` | [System tests on NuttX](tests/SystemTests.md#nuttx), in its simulator and in QEMU: the library and the [unit tests for the boards](tests/UnitTests.md#nuttx-and-zephyr) on `mps2-an521`, and the end-to-end tests on `qemu-armv7a`, also with the [remote control](tests/EndToEndTests.md#with-the-remote-control). The simulator runs both, in two jobs, which also measure the [coverage](tests/CoverageReports.md#nuttx-and-zephyr) |
| `zephyr-workspace.yml` | Downloads Zephyr, its modules, and the libraries for the Wi-Fi of the ESP32-S3 once, for the next two |
| `zephyr.yml` | Builds the `mini`, `demo` and `firmware` samples for `native_sim/native/64`, `b_u585i_iot02a`, `pico_plus2/rp2350b/m33_0/w` and `esp32s3_devkitc/esp32s3/procpu`. Runs `mini` and `demo` on `native_sim/native/64`, and [tests the `firmware` for it as the users get it](tests/EndToEndTests.md#the-firmware-for-the-users). Also checks that `firmware` has [all the features](tests/EndToEndTests.md#the-firmware-for-the-users). Creates its [SBOM](Sbom.md) for the real boards, checks the licenses, and collects their texts |
| `coverage.yml` | Puts together what `linux.yml`, `nuttx-systests.yml` and `zephyr-systests.yml` have measured, in one [coverage report](tests/CoverageReports.md). It fails if there is a [function without a test](tests/CoverageReports.md#all-functions-need-a-test) |
| `zephyr-systests.yml` | System tests, and the [unit tests for the boards](tests/UnitTests.md#nuttx-and-zephyr), on `native_sim/native/64`, and on `mps2/an521/cpu0` in QEMU. Also runs the [end-to-end tests](tests/EndToEndTests.md) with the `firmware` sample on both, in the jobs with the name "Command Line", also with the [remote control](tests/EndToEndTests.md#with-the-remote-control). The ones on `native_sim` also measure the [coverage](tests/CoverageReports.md#nuttx-and-zephyr) |
| `release.yml` | When somebody starts it from the "Actions" tab: checks the version, takes the packages and the firmware from the run of `main.yml` that has tested this commit, and creates the draft of a [release](Release.md) with them and the source code. If there is no such run, it fails |
| `publish-release.yml` | When a signed version tag is pushed: publishes the draft, and then the OCI image with `oci-image.yml`. Start it again from the tag if [the image fails](Release.md#if-the-oci-image-fails) |
| `hardware-bu585.yml` | [Tests on a real board](../../tests_hw/README.md). **It is disabled** in `main.yml`, because the computer with the board is offline |

No test runs on real hardware. If your change depends on it, tell in the pull request on which board you tested it.

### Processors

Most of the jobs run on x86-64. These tests run on 64-bit Arm, with the runners `ubuntu-24.04-arm` of GitHub. The images of the [Devcontainers](#images-of-the-devcontainers) are also built there:

| Job | What it tests there |
|-----|---------------------|
| `Linux / Library (arm64)` | The unit tests, and the system tests of the library |
| `Linux / Daemonless (arm64)` | The system tests and the end-to-end tests of daemonless |
| `OCI image / Build and test (arm64, docker)` | The end-to-end tests of the daemon, in the image |
| `Packages / Build and test`, with `arm64` | The packages |

The threads of a program can see changes of the memory in another order on Arm, so an error can be there that never happens on x86-64. The system tests with a sanitizer, the look for data races, the leak checks, the coverage, and the static analysis only run on x86-64, because they would mostly find the same again. So do the pins, and the system tests of the daemon: on Arm, only the end-to-end tests and the ones of the packages use it.

## If something fails

Open the run from the checks of the pull request. The log of each step has the output of the tests that failed.

The name of a check has two parts: the name that `main.yml` gives to the workflow, and the name of the job in it. So this is how to find the workflow of a check:

| Check | Workflow |
|-------|----------|
| `Linux devcontainer`, `NuttX devcontainer` or `Zephyr devcontainer`, with `Necessary?`, `Build and push`, or `Docker manifest` | `devcontainer-linux.yml`, `devcontainer-nuttx.yml` or `devcontainer-zephyr.yml` |
| `Quick checks / Quick checks` | `quick-checks.yml` |
| `Documentation / Render` | `docs.yml` |
| `Linux`, with `Library`, `Daemon`, `Daemon over TCP`, `Daemonless`, `Pins`, `Static analysis`, `Leaks`, `Coverage`, `Library (arm64)` or `Daemonless (arm64)` | `linux.yml` |
| `Packages / Build and test`, for each format and architecture | `packages.yml` |
| `OCI image / Build and test`, for each architecture and for Docker and Podman. `OCI image / Publish`, only for a release | `oci-image.yml` |
| `NuttX / Build`, for each board. `NuttX / Run`, for `mini` and `demo` in the simulator. `NuttX / Command Line (..., as published)`, for the `firmware` that users get | `nuttx.yml` |
| `NuttX System Tests / Build and Run System Tests`, for each board and its suites | `nuttx-systests.yml` |
| `Zephyr workspace / Download` | `zephyr-workspace.yml` |
| `Zephyr / Build`, for each board. `Zephyr / Run`, for each sample. `Zephyr / Command Line (..., as published)`, for the `firmware` that users get | `zephyr.yml` |
| `Zephyr System Tests`, with `Build and Run System Tests` or `Command Line`, for each board | `zephyr-systests.yml` |
| `Coverage / Report` | `coverage.yml` |
| `All checks`, which is [the required one](#the-required-check) | `main.yml` |
| `Tags of the devcontainers`, only on `main` | `main.yml` |

The runs of the two workflows for a release have these jobs:

| Job | Workflow |
|-----|----------|
| `Check the version`, `Files of CI`, `Source code`, `Collect the files` and `Create the draft` | `release.yml` |
| `Publish`, and `OCI image` with the jobs of `oci-image.yml` | `publish-release.yml` |

How the tests are divided into jobs:

| Workflow | Jobs |
|----------|------|
| `linux.yml` | One for each [group of tests](#the-workflows). The first failure in a job hides the results of its next steps |
| `nuttx.yml`, `zephyr.yml` | One for each board, which builds all the samples. In `zephyr.yml`, GitHub cancels the others when one fails, so look for the one that failed, and not for the cancelled ones |
| `nuttx-systests.yml` | One for the suites of the library, and one for the end-to-end tests, because each of the two is a separate build of NuttX |
| `zephyr-systests.yml` | Three for each board: two with several suites, and one for the end-to-end tests |

The logs of `nuttx-systests.yml` and `zephyr-systests.yml` show the results so far after each suite. So the last ones are complete, unless GitHub has stopped the job.

If the failure has nothing to do with your change, such as a download that failed, use "Re-run failed jobs".

### The required check

`All checks` is the last job of `main.yml`. It waits for all the others, and only passes if each of them has passed. Only `Tags of the devcontainers` runs after it, on `main`. So it is the only one that the repository has to require before a merge. Its log has the result of each workflow.

## Results

These artifacts are at the bottom of the page of the run:

| Artifact | Content |
|----------|---------|
| `ocre-coverage` | [Coverage report](tests/CoverageReports.md) for all the systems, in HTML |
| `ocre-packages-<format>-<architecture>` | The packages for Linux, and their SBOM |
| `ocre-docs` | The documentation as a website. Open `index.html` |
| `ocre-nuttx-<board>-<sample>` | The firmware of each sample. For `sim` and `qemu-armv7a`, there is only `firmware`. For `firmware` on a real board, also its SBOM and [all the licenses](Sbom.md#the-licenses-for-the-users-of-a-firmware) |
| `ocre-zephyr-<board>-<sample>` | The firmware of each sample. For `firmware` on a real board, also its SBOM and all the licenses |
| `release-files` | Only from `release.yml`: all the files of the release. `release-notes`, `release-ci` and `release-source` are its text, the files from the run of `main.yml`, and the archive of the source code, for the other jobs of the same run |
| `zephyr-workspace` | Zephyr and its modules, only for the other jobs of the same run. After 7 days, "Re-run failed jobs" does not find it anymore, so use "Re-run all jobs" |

GitHub deletes them after some time. The setting of the repository is 45 days, and a few that only other jobs need have less. A [release](Release.md#if-there-is-no-run-for-the-commit) needs the packages and the firmware.

`coverage.yml` also writes the summary of the coverage as a comment in the pull request, but not if the branch is in a fork. Click the comment to see the numbers of each file. It is also in the summary of the run.

## Images of the Devcontainers

The workflows of the tests, except `docs.yml`, `packages.yml` and `oci-image.yml`, run inside the [Devcontainers](../building/Devcontainers.md), so they have the same tools as you. The images are in the registry of GitHub:

- `ghcr.io/project-ocre/ocre-runtime/devcontainer-linux`, for x86-64 and Arm
- `ghcr.io/project-ocre/ocre-runtime/devcontainer-nuttx`, for x86-64 and Arm
- `ghcr.io/project-ocre/ocre-runtime/devcontainer-zephyr`, for x86-64 and Arm

Each one is built from these files:

| Image | Files |
|-------|-------|
| Linux | `.devcontainer/linux/Dockerfile` |
| NuttX | `.devcontainer/nuttx/Dockerfile` |
| Zephyr | `.devcontainer/zephyr/Dockerfile` and `west.yml` |

`scripts/devcontainer_tag.sh` decides which image a run uses. An image of `main` has the hash of its files as its tag, such as `files-0123...`:

| The files | What a run does |
|-----------|-----------------|
| There is an image for them | It uses this image. Nothing is built |
| There is none, on `main` | It builds the image, with the hash as its tag. So it does not matter if an earlier run was cancelled |
| There is none, on another branch or in a pull request | It builds an image with the commit as its tag, and only this run uses it |

If the registry does not answer, the run fails.

If somebody starts the workflow by hand, it always builds the images again, for example to get newer packages. Their tag is the number of the run, such as `run-0123...`.

At the end of a run on `main`, if everything has passed, the job `Tags of the devcontainers` gives the images that somebody has built by hand the hash of their files. So from then on, all the runs use them. If a test fails, nothing changes for the others. An image that was missing already has its hash, also if a test fails: without it, the next run would have to build the same image again. The job also moves the tag `latest`, which is only for the people who use the images without the workflows. If this job fails, the run is still a success. Then use "Re-run failed jobs".

A pull request from a fork is not allowed to write to the registry, so a change in these files has to come from a branch in the main repository.

## Change a workflow

- If you add a workflow for the tests, start it from `main.yml`, and use `workflow_call` as its only event. If it runs in a Devcontainer, take the tag from the job that builds it, as the others do.
- Do not write the commands of a test in the workflow. Make a target or a script that also works on a computer, and call it.
- Check the format with `scripts/yml_linter.sh`.
- If you add a job to `main.yml`, also add it to the `needs` of `all-checks`. Otherwise, a pull request can be merged when the new job fails. A test checks this. The new job must not have an `if` that skips it, because then `All checks` fails: put the condition inside of the called workflow.
- If you add, rename or remove a workflow or a job, also change the diagrams and the tables of this page.
- Your pull request already runs with your changes.
- GitHub runs [at most 20 jobs](https://docs.github.com/en/actions/reference/limits) at the same time, for all the pull requests together. In our runs, the jobs on Arm are a part of these 20. One run of `main.yml` already has more than twice as many, so each new job makes all the others wait. Add a step to a job that is short, or let the new job wait for a quick one, as `Leaks` does in `linux.yml`. Then it is behind the longer ones that were ready before it.
- A release gets its files from the artifacts of `main.yml`. If you change the name of one, or add a board, also change `scripts/ci_files.py`, or `scripts/firmware_archives.py` and `scripts/check_release_files.sh`. A test compares the names with the workflows.
