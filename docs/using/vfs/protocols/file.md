<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# file

A regular file, such as a configuration file. This page is for anyone who writes a container that needs a file from the host.

**Stable:** this does not change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.config="/etc/app.conf=file,ro,about=The configuration. The documentation has an example"
```

| Word | The program |
|---|---|
| None | Reads and writes the file |
| `ro` | Only reads it |

The user gives it with the driver [`bind`](../drivers/bind.md#a-file), or with `-v`:

<!-- not run: it only shows the options -->

```sh
ocre run -v /srv/app.conf:/etc/app.conf:ro my-image
```

- If the source is a directory or a device, the need does not fit.
- With `:ro` or the option `ro`, only a need with `ro` fits.
- If the [image has this file](../../../containers/ImageFormat.md#files-of-an-image), a need with `ro` is already there. The user can still replace it with another one.
- Ocre does not look at the content of the file.

What the program can do with it is in the section [A file](../drivers/bind.md#a-file) of the driver. The program can change the content, but it cannot remove or rename the file.
