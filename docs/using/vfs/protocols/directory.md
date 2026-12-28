<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# directory

A directory where the program finds or writes files. This page is for anyone who writes a container that needs one.

**Stable:** this does not change in a later version of Ocre.

```dockerfile
VOLUME /data
LABEL org.project-ocre.need.data="/data=directory,about=The measured values"
```

| Word | The program |
|---|---|
| None | Reads and writes files |
| `ro` | Only reads them |

The user gives it with a [volume](../../cli/ocre.md#volumes) or a directory of the host:

<!-- not run: it only shows the options -->

```sh
ocre run -v my-data:/data my-image
ocre run -v /srv/data:/data my-image
```

- If the source is a file or a device, the need does not fit.
- With `:ro` or the option `ro`, only a need with `ro` fits.
- `-k filesystem` fits too, if the image has a [`VOLUME`](../../../containers/ImageFormat.md#volumes) with the same path. Without `VOLUME`, the directory would not exist in the root directory of the container.

The [files of the image](../../../containers/ImageFormat.md#files-of-an-image) fit only a need with `ro`. So such a need is never missing if the image has the directory itself, and says nothing new.

`VOLUME /data` alone is the optional form: without a volume, there is only a warning. With the need, the container is not created.

What the program can do is in the section [A directory](../drivers/bind.md#a-directory) of the driver, and in [Files](../../../containers/WritingContainers.md#files).
