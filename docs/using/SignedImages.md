<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Signed images

A signature shows that an image comes from the owner of a key, and that nobody has changed it. This page explains everything about it, for whoever makes images and for whoever runs them:

1. The author [creates a key pair](#create-a-key-pair), and [signs](#sign-an-image) each image with the private key.
2. The user [gives the public key to Ocre](#trust-a-key).
3. The user [turns on the option](#only-run-signed-images) that refuses everything else.

This is most important for [AOT images](../containers/WritingContainers.md#aot-images), whose programs have no limits. By default, Ocre runs all images, with and without a signature. The samples of the Ocre project are signed with [its own keys](#the-keys-of-the-ocre-project).

## Create a key pair

You need this only once, and no account. The key is of the type ECDSA P-384. This asks for a new password:

```sh
openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-384 -pkeyopt ec_param_enc:named_curve -aes256 -out release.key
openssl pkey -in release.key -pubout -out release.pem
```

- `release.key` is the private key. Keep it secret, and keep a copy: without it, you cannot sign new versions for the devices that trust it.
- `release.pem` is the public key. Give it to everybody who should trust your images, in a way that they already trust, such as your website or your package.

The `openssl` of macOS needs `ec_param_enc:named_curve`. Without it, it writes the key in another form, and Ocre says that it is not a public key of the right type.

Ocre accepts two types of keys. In the first command, `P-384` or `P-521` chooses one:

| Type | |
|---|---|
| ECDSA P-384 | The usual one, for almost everybody |
| ECDSA P-521 | A larger key. A small device needs up to twice the time to check a signature |

On a computer, a check needs about a millisecond. On our boards, we measured this for one signature and one key:

| Board | System | P-384 | P-521 |
|---|---|---|---|
| ESP32-S3-DevKitC-1 | NuttX | 0.4 s | 0.7 s |
| ESP32-S3-DevKitC-1 | Zephyr | 0.35 s | 0.7 s |
| Pico Plus 2 W | NuttX | 0.9 s | 1.4 s |
| Pico Plus 2 W | Zephyr | 0.5 s | 0.9 s |

This happens when you pull or load an image, and with `ocre image inspect`. If Ocre [only runs signed images](#only-run-signed-images), it also happens for each new container, but not when a container starts again.

**A key pair of `cosign generate-key-pair` does not work,** because its type is P-256, which Ocre does not accept. `cosign` can also sign with [a key from `openssl`](#when-it-is-already-in-a-registry).

## Sign an image

### When you build it

[`ocre-image`](cli/ocre-image.md) signs the image when it makes it, and sends the signature together with it:

```sh
ocre-image build -t ghcr.io/user/hello:1.0 -o hello.tar --sign-key release.key hello.wasm
ocre-image push hello.tar
```

- `ocre-image` never reads the private key. It gives the name of the file to `openssl`, which asks for the password.
- With `--sign-with cosign`, it uses the program `cosign` instead. Then `--sign-key` can also be the address of a key in a cloud or on a USB device, as `cosign` accepts it.
- In [CMake](../containers/BuildingImages.md#with-cmake), these are `OPTIONS` of `ocre_image()`.
- The signature is for the digest. After each change of the image, sign it again.
- An image can have several signatures, also with keys of both types. To sign with two keys, for example to [replace one](#replace-a-key), use `--sign-key` twice.

### When it is in a file

`ocre-image sign` adds signatures to the images in a file, for example to the ones of Docker or Podman, or on another computer than the one that has built them:

```sh
docker save -o hello.tar ghcr.io/user/hello:1.0
ocre-image sign --sign-key release.key hello.tar
ocre-image push hello.tar
```

The images do not change, and the signatures that they already have stay.

### When it is already in a registry

There, an image can be signed with [cosign](https://github.com/sigstore/cosign) 3. Use the digest, and not the tag:

```sh
openssl pkey -in release.key -out plain.key
cosign import-key-pair --key plain.key --output-key-prefix release-cosign
rm plain.key
cosign sign --key release-cosign.key --use-signing-config=false --tlog-upload=false ghcr.io/user/hello@sha256:DIGEST
```

The first three commands are only needed once: they give your own key to `cosign`, which has its own format for a key with a password. So it needs the key without one for a moment, and then asks for a new password. The two options of the last one mean that there is no entry in a public log, which a key of your own does not need.

### In GitHub Actions

Nobody can type a password there, so the secret has the key without one. Everybody who can change a workflow that gets the secret can use the key. So put it in an [environment](https://docs.github.com/en/actions/how-tos/deploy/configure-and-manage-deployments/manage-environments) that only your protected branches and tags can use. Create this environment first, in the settings of the repository, for example with the name `release`. Then add the secret, once:

```sh
openssl pkey -in release.key -out plain.key
gh secret set IMAGE_KEY --env release < plain.key
rm plain.key
```

In the workflow, the job has to name the environment. Write the key to a file that only this job can read. This job also [pushes the image](../containers/BuildingImages.md#in-github-actions):

```yaml
jobs:
  image:
    runs-on: ubuntu-latest
    environment: release
    permissions:
      contents: read
      packages: write
    steps:
      - uses: actions/checkout@v6
      - run: |
          curl -LO https://raw.githubusercontent.com/project-ocre/ocre-sdk/main/tools/ocre-image
          chmod +x ocre-image
      # Compile hello.wasm here
      - run: |
          umask 077
          printf '%s\n' "$KEY" > "$RUNNER_TEMP/release.key"
          ./ocre-image build -t ghcr.io/user/hello:1.0 -o hello.tar --sign-key "$RUNNER_TEMP/release.key" hello.wasm
        env:
          KEY: ${{ secrets.IMAGE_KEY }}
      - run: echo "$TOKEN" | ./ocre-image push -u ${{ github.actor }} --password-stdin hello.tar
        env:
          TOKEN: ${{ secrets.GITHUB_TOKEN }}
```

### Check a signature

`ocre image inspect` shows the file of the trusted key that has signed the image. Without Ocre, `cosign` does the same:

```sh
cosign verify --key release.pem --insecure-ignore-tlog=true ghcr.io/user/hello:1.0
```

## Trust a key

| System | Where the public keys are |
|---|---|
| Linux, with the packages | The files in `/etc/ocre/trust`, for the daemon and for daemonless |
| Linux, if you have built Ocre yourself, without [`OCRE_SYSTEM_PATHS`](../building/Linux.md#build-options) | The files in `src/ocre/etc/ocre/trust`. For the daemon, this is in the directory where you have started `ocred`, and for daemonless in the one where you start `ocre` |
| NuttX and Zephyr, in the firmware | The option `CONFIG_OCRE_TRUST_FILES` for [NuttX](../building/application/NuttxConfiguration.md#images), and `OCRE_TRUST_FILES` for [Zephyr](../building/application/ZephyrConfiguration.md#images) |
| NuttX and Zephyr, in the flash | The files in `trust` of the working directory, such as `/data/ocre/trust`. They are added to the ones in the firmware |

For example, to trust your company and a supplier:

```sh
sudo install -d /etc/ocre/trust
sudo cp my-company.pem supplier.pem /etc/ocre/trust/
```

- It does not matter which key has signed an image. All of them can sign every image, and one valid signature is enough.
- The keys are of the type ECDSA P-384 or P-521. An image that only has a signature of another type, such as P-256, counts as signed with a key that is not trusted.
- A file can have several keys, and any name, such as `release.pub`. Every file in this directory has to be a valid key, except if its name begins with `.`.
- For the daemon, the user `ocre` must be able to read all of them.
- Ocre reads them each time, so it does not have to start again.

The keys alone do not refuse anything. They only tell who has signed an image.

A firmware can be built with only one of the two types, or without signatures, to save flash. The options are `CONFIG_OCRE_SIGNATURE_P384` and `CONFIG_OCRE_SIGNATURE_P521`, for [NuttX](../building/application/NuttxConfiguration.md#images) and [Zephyr](../building/application/ZephyrConfiguration.md#images). They need Mbed TLS, so both are on by default if the firmware already has it for https or the remote control, or if it only accepts signed images. Without both of them:

- Every image is accepted, and the keys in `trust` are ignored.
- `ocre image inspect` shows no signature.
- The signatures are not stored, so they are missing in the file of `ocre save`.

### The keys of the Ocre project

The Ocre project signs the [samples](../containers/samples/README.md), which are in `ghcr.io/project-ocre/samples`, and the programs for its tests, in `ghcr.io/project-ocre/testing`. They have signatures of two keys: one of the type ECDSA P-384, and one P-521. So a firmware with only one of the types can check them too. The [image with Ocre itself](OciImage.md) is for Docker and Podman, and these keys have not signed it.

The tags `edge`, `latest` and the ones with a version, such as `0.9`, only get an image after somebody of the project has signed it. The tag `main`, and the ones that end with `-candidate`, come directly from CI, so these images can be without a signature.

On Linux, the keys are in the package `ocre-keys`, for the daemon and for daemonless. Nothing installs it automatically, because you decide whom you trust. In Debian, Ubuntu and Raspberry Pi OS:

```sh
sudo apt install ./ocre-keys_*.deb
```

In Fedora:

```sh
sudo dnf install ./ocre-keys-*.rpm
```

It is next to the [other packages](Packages.md#install), and is the same file for all the processors. It only adds `ocre-images-p384.pem` and `ocre-images-p521.pem` to `/etc/ocre/trust`.

- To stop trusting the Ocre project, remove the package. If you only remove its files, the next update puts them back. Your own keys in this directory stay.
- If the project replaces a key, a new version of the package has the new one, and removes the old one.

For a firmware, the same files are [`ocre-images-p384.pem`](../../packages/keys/ocre-images-p384.pem) and [`ocre-images-p521.pem`](../../packages/keys/ocre-images-p521.pem), in the directory `packages/keys` of the repository. One of them is enough. Add it [to the build](#trust-a-key), or copy it to the flash. **If the firmware only has one of the [two types](#trust-a-key), only use the key of this type.** With the other one, the build stops, and in the flash, Ocre cannot use any of the keys there.

## Only run signed images

This option is off by default:

| Mode | Option |
|---|---|
| Daemon | [`ocred --only-signed-images`](cli/ocred.md#options). For the service, [change its command](Packages.md#only-run-signed-images) |
| Daemonless | [`ocre --only-signed-images`](cli/ocre.md#options), in each command |
| Monolithic | `CONFIG_OCRE_ONLY_SIGNED_IMAGES=y` in the build of the firmware, for [NuttX](../building/application/NuttxConfiguration.md#images) and [Zephyr](../building/application/ZephyrConfiguration.md#images) |

Then:

- **An image without a valid signature is refused,** by `ocre pull`, `ocre load`, `ocre create` and `ocre run`. This is also so for images that were already here: pull or load them again to get their signature.
- **If there is no key, or if one is not valid or cannot be read, every image is refused.** The daemon and the firmware write a warning into their log when they start, such as `All images are refused. Only signed images are accepted, but there is no key in '/etc/ocre/trust'`.
- **A container that already exists still starts.** Its image is only checked when it is created. If this was before you turned on the option, nobody has checked it, so look at `ocre ps` and remove the ones that you do not trust.

The messages:

| Message | What to do |
|---|---|
| `The image is not signed, and this Ocre only accepts signed images` | Ask the author for a signed image, or [sign it](#sign-an-image) with your own key |
| `The image is signed with a key that this Ocre does not trust` | Check where the image comes from. If you trust the author, [add the key](#trust-a-key) |
| `Only signed images are accepted, but there is no key in '/etc/ocre/trust'` | [Add a key](#trust-a-key), or start Ocre without the option |
| `The signature cannot be checked. Probably there is not enough memory`, or the same with the name of a key | Ocre refuses the image, because it does not know if the signature is right. On a device, stop another container or command, and try again. On Linux, the reason can also be the configuration of OpenSSL, for example in the variable `OPENSSL_CONF` |
| `'/etc/ocre/trust/a.pem' is not a public key of the type ECDSA P-384 or P-521` | Correct this file or remove it. It can be another type of key, a private key, or something else such as a `README` |
| `'/etc/ocre/trust/a.pem' is a key of the type ECDSA P-256, which this Ocre does not accept` | The message also has the command to [create another one](#create-a-key-pair). Sign the images with it, and replace this file. A firmware that was built with only one of the two types says the same about the other one |

## Replace a key

1. Sign the new versions of the images with both keys.
2. Add the new public key to the devices.
3. When all the devices have the new key and these images, remove the old one from them.
4. If you have signed an image again without a new version, run `ocre pull NAME` on each device that already has it. Do this after step 3: while a signature that is here is still valid, the new one is not downloaded. A device without a registry needs a new file, with `ocre load`.

Ocre keeps up to 8 signatures of an image, so it is still accepted without the old key. To find a valid one, it only looks at the first 32, because each check takes a while on a small device. A signature that is added later is only downloaded if none of the ones that are here is valid. If a [mirror](Images.md#certificates-mirrors-and-http) has none that is valid, Ocre also asks the registry itself.

If somebody has stolen a private key, remove its public key at once. Then no new container is created from the images that only this key has signed. The containers that exist still start, so remove the ones that you do not trust. A key in a firmware needs a new firmware.

## Copies of an image

The signature is a part of the image: `ocre save` and `ocre load` keep it. `docker save` and `podman save` lose it. To copy an image to another registry together with its signature, use `oras copy -r`.

NuttX and Zephyr only ask a registry for the signature if they have a key. So without one, it is also missing in the file of `ocre save`.

[Format of the images](../containers/ImageFormat.md#signatures) describes how a signature is stored.

## What it does not protect against

- The signature says nothing about the name and the version. Somebody who controls the registry can give you an older image with a valid signature. If this matters, use a [digest](Images.md#names).
- Whoever can write in the directory of the keys can add one. On Linux, this is root. On a board, it is everybody who can use the shell. So for a product, put the keys in the firmware: these ones cannot be removed, but others can still be added.
- The signature is for the download. Whoever can write in the directory where Ocre stores the images can replace the program of a signed one, and Ocre does not notice it. This is root or the user `ocre` for the daemon, the user for daemonless, and everybody who can use the shell on a board.
- With daemonless, a user can run WebAssembly programs without Ocre too, or leave out the option. So the keys protect this user from wrong images, and not the computer from this user.
- An application with the [Ocre Library](../building/application/OcreLibrary.md) on Linux has no option to refuse the images without a signature. On NuttX and Zephyr, it is the option of the build.
