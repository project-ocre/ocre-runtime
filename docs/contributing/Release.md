<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Release procedure

This page is for the maintainers. It is how to make a new release of Ocre. A release is a tag in the repository, a page on GitHub with the changes and the [files](#the-files), and the [OCI image with Ocre](../using/OciImage.md).

CI has already built the packages and the firmware, and has run all the tests, for the same commit. The workflows make the release from this, but a person decides when to release, and publishes it by signing the tag. The tag is the last step, so a release that fails leaves nothing behind.

## 1. Choose the version

The versions follow [Semantic Versioning](https://semver.org/). Look at the section `Unreleased` of the [changelog](../../CHANGELOG.md):

| What changed | While the version is 0.x | Later |
|--------------|--------------------------|-------|
| Something that breaks applications, scripts or the state directory | 0.9.0 → 0.10.0 | 1.2.3 → 2.0.0 |
| New features | 0.9.0 → 0.10.0 | 1.2.3 → 1.3.0 |
| Only fixes | 0.9.0 → 0.9.1 | 1.2.3 → 1.2.4 |

## 2. Prepare it

First release the [Ocre SDK](#the-images-of-the-samples), and sign its images. The documentation and the text of the release of Ocre use them.

Check that no [trusted authority](../building/samples/firmware.md#the-firmware-of-a-release) of the firmware is going to be removed [from the list of Mozilla](https://wiki.mozilla.org/CA/Root_CA_Lifecycles) soon. If there is one, replace it in `src/samples/firmware/certificates.conf`. The firmware on a device keeps the old list until it is updated.

Open a pull request with these changes:

1. In `src/common/version.h`, the new version.
2. In `CHANGELOG.md`, rename the section `Unreleased` to the version and the date, and add a new empty one above it:

   ```md
   ## [Unreleased]

   ## [0.9.0] - 2027-01-15
   ```

3. In `nuttx/ocre/Kconfig`, the default of `SYSTEM_OCRE_VERSION`, which is `"main"`: the tag of the release, such as `"v0.9.0"`. So a NuttX that downloads the sources gets the same version as its application.

4. In [Flash and memory](../building/FlashAndMemory.md), the numbers of the samples and of each part, and their date. Measure all of them with this version.

Check it before you push. This also shows the text of the release:

```sh
scripts/check_release.sh /dev/stdout
```

The script looks for the tag of the version in the remote `origin`, so this must be the repository of Ocre, and not your fork. In the text, the links to files of the repository become complete ones, and at the end it adds where to get Ocre.

CI cannot use real boards. So run the end-to-end tests with [the firmware for the users](tests/EndToEndTests.md#the-firmware-for-the-users) on at least one, and write in the pull request which one. Take the firmware from the last run of CI on `main`, where it is the [artifact](GithubWorkflows.md#results) with the name of the board and `firmware`. Do it for NuttX and for Zephyr, because https needs a lot of memory, and only a real board shows if there is enough.

## 3. Start the workflow

After the pull request is merged, wait until the [run of CI](GithubWorkflows.md) for the new commit of `main` has passed. This takes about 20 minutes. If another pull request was merged after it, wait for the run of that commit, because the release always uses the newest commit of `main`.

Then open the workflow **Release** in the **Actions** tab, and select **Run workflow** on the branch `main`. Or use the command line:

```sh
gh workflow run release.yml --ref main
```

It takes the version from `src/common/version.h`, and then:

1. It checks that the version is new, and that the changelog is correct.
2. It looks for the run of `main.yml` that has tested exactly this commit, and downloads the packages and the firmware from it. The summary of the workflow run has a link to it.
3. It creates the archive with the source code, and builds Ocre from it, in the [same image](GithubWorkflows.md#images-of-the-devcontainers) as the tests of that run.
4. It creates the archives with the firmware, checks that no file is missing, and calculates the checksums.
5. It creates a **draft** of the release with all the [files](#the-files). Only the people who can write to the repository can see it.

If something fails, there is no draft and no tag. Fix it in `main`, and start the workflow again.

No test runs again, so this only takes a few minutes.

### Which run it uses

The packages and the firmware come from this run, so `scripts/ci_files.py` checks it first:

| Check | Why |
|-------|-----|
| It is a run of `main.yml` in this repository, for this commit and this branch | The other ones have tested something else |
| It was started by a push to `main`, or by hand | Only the maintainers can do this. A pull request can come from anybody, also from a fork where the branch has the name `main` and the same commit. So its files are never used |
| It has finished, and everything has passed | After "Re-run failed jobs", this counts for the last attempt |
| It has all the packages and all the firmware, and GitHub has not deleted them yet | Otherwise, a file would be missing in the release |
| The checksum of each download is the one that was stored when CI uploaded it | A download can be damaged |
| The [SBOM](Sbom.md) of each file has this commit, without changes | It is made during the build, so it shows what was really built. `ocre-keys` has none, but it comes from the same job as the other packages |
| At the end, nobody has started the run again | A file could be from a job that has not passed |

If a job was repeated, there can be two artifacts with the same name. The newest one is from the attempt that has passed, so it uses this one. If there are several runs, it uses the newest one that is complete.

### If there is no run for the commit

Then the job `Files of CI` fails, and nothing is created. The summary of the workflow run tells the reason for each run that it has found:

| Reason | What to do |
|--------|------------|
| The run has not finished | Wait for it |
| The run has not passed | If it is a temporary problem, such as a download that failed, or if it was cancelled, use "Re-run failed jobs" in that run. Otherwise, correct the error in `main` |
| There is none | Start a new run |
| The files are not there anymore. GitHub deletes them after 45 days | Start a new run |

This starts a new run, which tests and builds everything again:

```sh
gh workflow run main.yml --ref main
```

It uses the newest commit of `main`, and also builds the images of the Devcontainers again. When it has passed, start the workflow **Release** again.

### Try the workflow

Start it from another branch. It does the same, but does not check the version and does not create a draft. The branch needs the changes of [step 2](#2-prepare-it), because the changelog decides the names of the packages. It also needs its own run of CI, because the one of its pull request does not count:

```sh
gh workflow run main.yml --ref BRANCH
# After it has passed
gh workflow run release.yml --ref BRANCH
```

The files are in the artifact `release-files` of the workflow run.

## 4. Look at the draft

Open the draft in the **Releases** page of the repository. Read the text, and check that the files are there. You can still change the text.

Do not select **Publish release**. This would create a tag without a signature. If you do not want this draft anymore, delete it.

Also try one of the archives with the firmware on a board. It is the same firmware as in the run of CI, but maybe nobody has flashed it yet.

## 5. Sign the tag

The summary of the workflow run shows the commands for this. They have the commit that CI has tested, because `main` can have new commits in the meantime:

```sh
git fetch origin
git tag -s v0.9.0 -m "Ocre 0.9.0" COMMIT
git push origin v0.9.0
```

This needs a key for Git, and GitHub must [know it](https://docs.github.com/en/authentication/managing-commit-signature-verification).

The tag starts the workflow **Publish release**. It publishes the draft if GitHub can verify the signature, and if the tag is on the commit of the draft. Otherwise it fails, and nothing is published. Then delete the tag, and create it again:

```sh
git push --delete origin v0.9.0
git tag -d v0.9.0
```

Then the workflow builds the OCI image again from the tag, tests it, and writes it to the registry, with the version and `latest` as its tags. This takes about 10 minutes.

After the release is published, never change the tag or the files. If there is an error, make a new release.

Then open a pull request that sets the next version in `src/common/version.h`, such as 0.9.1, and the default of `SYSTEM_OCRE_VERSION` in `nuttx/ocre/Kconfig` to `"main"` again. If it is not in the changelog yet, the packages of `main` get a version that is older than this release will be, such as `0.9.1~git202701161200.1a2b3c4`. Without this step, they would have the version of the release that is already there, and `apt` could keep the old program.

### If the OCI image fails

The release is already public then, and everything else in it is complete. Only the image is missing. It comes last because it is built from the tag, and the same tests have already passed before the draft.

If the reason is temporary, such as a download that failed, repeat it. This checks the tag again, but does not change the release:

```sh
gh workflow run publish-release.yml --ref v0.9.0
```

The command works at any time, and as often as necessary. In the first 30 days, "Re-run failed jobs" in the page of the run does the same. `latest` only changes if this is still the newest release.

If the reason is in the source code, correct it in `main` and make a new release, because the tag must not change. In the meantime, remove the line about the image from the text of the release.

### Only after the first release

The image is a new package on GitHub, which can be private. Open it in the **Packages** of the organization, and check in its settings that it is public. Then this has to work on a computer that is not logged in to the registry:

```sh
docker pull ghcr.io/project-ocre/ocre-runtime/ocre
```

Do the same for the [images of the samples](#the-images-of-the-samples) and of the tests. Each one is its own package.

### The images of the samples

`ghcr.io/project-ocre/samples/hello-world` and the others are the first images that a user runs. They come from the repository [ocre-sdk](https://github.com/project-ocre/ocre-sdk). Its workflow builds and pushes them. It has no keys, so afterwards the owner of the [keys](../using/SignedImages.md#the-keys-of-the-ocre-project) signs them with `tools/publish_images.py` of that repository, and only this moves the tags for the users:

| Tag | When it moves |
|-----|---------------|
| `0.9.0` | Never, after the release |
| `0.9`, `latest` | With each release. The documentation uses `0.9` |
| `edge` | When the images of the main branch are signed |
| `main` | With each change of the main branch. Not signed at first |
| `0.9.0-candidate` | When the release is built. Not signed at first |

The programs for the tests are in `ghcr.io/project-ocre/testing`, with the same tags.

Release `ocre-sdk` before Ocre. Then this has to work with the new Ocre, on a computer that is not logged in. With `--pull always`, it does not use an image that is already there:

```sh
ocre run --rm --pull always ghcr.io/project-ocre/samples/hello-world:0.9
```

## The files

| File | Content |
|------|---------|
| `ocre-runtime-VERSION.tar.gz` | The source code, together with the submodules |
| `ocre-firmware-VERSION-SYSTEM-BOARD.zip` | The [firmware](../building/samples/firmware.md#the-firmware-of-a-release) sample without images, one for each system and board |
| `ocre-client_VERSION-1_ARCH.deb`, `ocre-server_VERSION-1_ARCH.deb`, `ocre-daemonless_VERSION-1_ARCH.deb` | The [packages](../using/Packages.md) for Debian, Ubuntu and Raspberry Pi OS, for `amd64` and `arm64` |
| `ocre-client-VERSION-1.DIST.ARCH.rpm`, `ocre-server-VERSION-1.DIST.ARCH.rpm`, `ocre-daemonless-VERSION-1.DIST.ARCH.rpm` | The packages for Fedora, for `x86_64` and `aarch64` |
| `ocre-keys_VERSION-1_all.deb`, `ocre-keys-VERSION-1.DIST.noarch.rpm` | The [public keys](../using/SignedImages.md#the-keys-of-the-ocre-project) of the project, for all the processors |
| `PACKAGE.spdx.json` | The [SBOM](Sbom.md) of each package with a program. `PACKAGE` is the complete name of its file, such as `ocre-server_VERSION-1_ARCH.deb` |
| `SHA256SUMS` | The checksums of the other files |

Each archive with a firmware has:

| File | Content |
|------|---------|
| `README.txt` | For which board it is, how to flash it, how to connect with SSH, and a link to the page of the board. For a [board without a network](../building/samples/firmware.md#the-firmware-of-a-release), that it cannot run containers |
| `zephyr.uf2`, `merged.hex`, `merged.bin`, `zephyr.bin`, `nuttx.uf2` or `nuttx.bin` | What to flash. It depends on the board |
| `LICENSES.txt` | [All the licenses](Sbom.md#the-licenses-for-the-users-of-a-firmware) of what is in the firmware |
| `sbom.spdx.json` | The [SBOM](Sbom.md) |

`scripts/firmware_archives.py` creates them. It has the list of the boards, and if they have a network. So add a new one there, and in `scripts/check_release_files.sh`.

GitHub also adds two archives with the name "Source code". They do not have the submodules, so it is not possible to build Ocre from them.

The same commit always gives the same archive. To create it on your computer, from a checkout that has the submodules and no changes. This needs GNU tar, so do it on Linux:

```sh
scripts/source_archive.sh /tmp/release
```

The packages and the firmware are from the [run of CI](#which-run-it-uses) for the commit of the release. Only the archive with the source code, the archives around the firmware, and `SHA256SUMS` are made for the release.

## Test the scripts

This tests the scripts of the release without GitHub, in less than a minute. It also tests the one for the [images of the Devcontainers](GithubWorkflows.md#images-of-the-devcontainers). CI does it too:

```sh
python3 tests/release/test_release.py
```
