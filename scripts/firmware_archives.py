#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Create the archives with the firmware for a release, one for each board and
system.

It takes the artifacts of CI, each one in a directory with its name, and keeps
only what somebody needs who flashes the firmware. Check docs/contributing/Release.md.
"""

import argparse
import collections
import datetime
import hashlib
import json
import pathlib
import re
import sys
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
REPOSITORY = "https://github.com/project-ocre/ocre-runtime"

# board: as in the build. title and page: for people. files: what to flash. The first one is in the SBOM.
# network: if the firmware can get images with it
Firmware = collections.namedtuple(
    "Firmware", "system board title page files instructions network", defaults=(True,))

ESPTOOL = "Connect the USB connector with the name UART, and use esptool (pip install esptool, in a virtual environment):"
BOOT = """1. Hold the BOOT button while you connect the board to the computer. It appears as a USB disk.
2. Copy {file} to it.

This does not change the storage of the board, with the images and the containers."""

FIRMWARES = (
    Firmware("zephyr", "b_u585i_iot02a", "B-U585I-IOT02A", "zephyr/b_u585i_iot02a.md", ("zephyr/merged.hex",),
             """Use STM32CubeProgrammer (https://www.st.com/en/development-tools/stm32cubeprog.html). A part of the
file is for the external flash, so first select the external loader MX25LM51245G_STM32U585I-IOT02A.
Then write merged.hex.

This also replaces the storage of the board, so all the images, volumes and containers there are
removed.""",
             # It needs a shield for Ethernet, and each one needs its own build
             network=False),
    Firmware("zephyr", "pico_plus2_rp2350b_m33_0_w", "Pimoroni Pico Plus 2 W", "zephyr/pico_plus2_w.md",
             ("zephyr/zephyr.uf2",), BOOT.format(file="zephyr.uf2")),
    Firmware("zephyr", "esp32s3_devkitc_esp32s3_procpu",
             "ESP32-S3-DevKitC-1, with a module that has R8 in its name", "zephyr/esp32s3_devkitc.md",
             ("zephyr/merged.bin", "zephyr/zephyr.bin"), ESPTOOL + """

    esptool --baud 921600 write-flash 0x0 merged.bin

This also replaces the storage of the board, so all the images, volumes and containers there are
removed. To keep them when you update Ocre, write zephyr.bin instead, in the same way."""),
    Firmware("nuttx", "pimoroni-pico-plus-2-w", "Pimoroni Pico Plus 2 W", "nuttx/pico_plus2_w.md",
             ("nuttx.uf2",), BOOT.format(file="nuttx.uf2")),
    Firmware("nuttx", "esp32s3-devkit", "ESP32-S3-DevKitC-1, with the module N32R8V", "nuttx/esp32s3_devkitc.md",
             ("nuttx.bin",), ESPTOOL + """

    esptool --chip esp32s3 --baud 921600 write-flash 0x0 nuttx.bin

This does not change the storage of the board, with the images and the containers."""),
)

README = """Ocre {version} with {system}, for this board: {title}

How to flash it
---------------

{instructions}

Then open the serial console, with 115200 baud, and type "ocre". {images}
Other files
-----------

LICENSES.txt     The licenses of everything in the firmware. If you give it to others, add this file
sbom.spdx.json   The list of everything in the firmware (SBOM), in the format SPDX
"""

NETWORK = """There are no images in the firmware,
so load them with "ocre load". The page of the board explains the connection, Wi-Fi and everything else:

{url}/docs/building/boards/{page}

The firmware has an SSH server, for the shell over the network. {ssh}
This page explains it:

{url}/docs/using/RemoteShell.md#{system}

Another computer can also control the containers. Nobody can do this until you create a key for it:

{url}/docs/using/RemoteControl.md#nuttx-and-zephyr

For downloads with https, the firmware trusts the certificate authorities of GitHub and of other large
services. For another one, build your own firmware. This is the list:

{url}/src/samples/firmware/certificates.conf
"""

SSH = {
    "nuttx": """There is no user in it, so nobody can
log in until you create one with "useradd", in the serial console.""",
    "zephyr": """Nobody can log in until you
create its key and start it with a user and a password, in the serial console.""",
}

NO_NETWORK = """

This firmware cannot run containers. There are no images in it, and it cannot get any, because the board
only has a network with an Ethernet shield. So it only shows that Ocre starts on your board. To run
containers, build your own firmware, with images in it or for your shield. The page of the board explains
it, and everything else:

{url}/docs/building/boards/{page}#build
"""


class ArchiveError(Exception):
    pass


def check(firmware, directory, version):
    """The files must be from the same build, and from this version"""
    for name in (*firmware.files, "LICENSES.txt", "sbom.spdx.json"):
        path = directory / name
        if not path.is_file() or not path.stat().st_size:
            raise ArchiveError(f"{path} is missing or empty")
    document = json.loads(
        (directory / "sbom.spdx.json").read_text(encoding="utf-8"))
    package = document["packages"][0]
    if package["versionInfo"] != version:
        raise ArchiveError(
            f"{directory} has the version {package['versionInfo']}, and not {version}")
    main = directory / firmware.files[0]
    checksums = [checksum["checksumValue"]
                 for checksum in package.get("checksums", ())]
    if package.get("packageFileName") != main.name or checksums != [hashlib.sha256(main.read_bytes()).hexdigest()]:
        raise ArchiveError(f"The SBOM in {directory} is not for {main.name}")
    return document["creationInfo"]["created"]


def create(firmware, artifacts, output, version):
    directory = artifacts / \
        f"ocre-{firmware.system}-{firmware.board}-firmware"
    created = check(firmware, directory, version)
    time = datetime.datetime.strptime(
        created, "%Y-%m-%dT%H:%M:%SZ").timetuple()[:6]
    url = f"{REPOSITORY}/blob/v{version}"
    images = (NETWORK if firmware.network else NO_NETWORK).format(
        url=url, page=firmware.page, system=firmware.system, ssh=SSH[firmware.system])
    readme = README.format(
        version=version, system={"zephyr": "Zephyr", "nuttx": "NuttX"}[
            firmware.system], title=firmware.title,
        instructions=firmware.instructions, images=images)

    name = f"ocre-firmware-{version}-{firmware.system}-{firmware.board}"
    contents = {"README.txt": readme.encode()}
    for path in (*firmware.files, "LICENSES.txt", "sbom.spdx.json"):
        contents[pathlib.PurePosixPath(path).name] = (
            directory / path).read_bytes()
    with zipfile.ZipFile(output / f"{name}.zip", "w") as archive:
        for path, data in contents.items():
            entry = zipfile.ZipInfo(f"{name}/{path}", time)
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.external_attr = 0o100644 << 16
            archive.writestr(entry, data)
    print(output / f"{name}.zip")


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("artifacts", type=pathlib.Path,
                        help="directory with the artifacts of CI")
    parser.add_argument("output", type=pathlib.Path)
    args = parser.parse_args()

    text = (ROOT / "src/common/version.h").read_text()
    version = re.search(r'OCRE_VERSION_STRING "(.*)"', text)[1]
    try:
        args.output.mkdir(parents=True, exist_ok=True)
        for firmware in FIRMWARES:
            create(firmware, args.artifacts, args.output, version)
    except (ArchiveError, OSError, ValueError) as error:
        sys.exit(f"{parser.prog}: {error}")


if __name__ == "__main__":
    main()
