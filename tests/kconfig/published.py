#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Check that a firmware that we publish has the right features of Ocre.

Usage: published.py nuttx|zephyr CONFIG

CONFIG is the configuration of the build. Each feature in the Kconfig file of Ocre has to be on, or in the lists below, with
the reason. So nobody can switch one off without noticing it, and a new one that is off by default is not forgotten. What
is in the lists has to be off, so an option that makes a device unsafe is never in a firmware for the users.
"""

import pathlib
import sys

from test_kconfig import FILES, ROOT, parse

SYSTEMS = {system.lower(): system for system in FILES}

# The features that are off. The second part is an option: they are only off in the firmwares that have it, and on in the
# others. With a "!", they are only off in the ones that do not have it. There, several names mean any of them.
ONLY_FOR_TESTS = "Only for tests. It makes the device unsafe"
# They have no source of random numbers, and say when they start that https is not secure
SIMULATORS = "ARCH_SIM ARCH_POSIX QEMU_TARGET"
OFF = {
    "OCRE_ONLY_SIGNED_IMAGES": ("The users choose it, together with their keys", None),
    "OCRE_SHARED_HEAP": ("No sample needs it", None),
    "OCRE_REMOTE_WITHOUT_KEY": (ONLY_FOR_TESTS, None),
    "OCRE_VFS_RANDOM_TEST": (ONLY_FOR_TESTS, None),
    "OCRE_TLS_TEST_RANDOM": ("It makes the device unsafe. Only a simulator needs it", f"!{SIMULATORS}"),
}
OFF_ON = {
    "NuttX": {
        "OCRE_WAMR_AOT": ("It was not tested on NuttX", None),
    },
    "Zephyr": {
        "OCRE_WAMR_AOT": ("This chip cannot execute the code from the external RAM", "SOC_SERIES_ESP32S3"),
        "OCRE_GPIO_LED_STRIP": ("The board has no such LED", "!DT_HAS_OCRE_LED_STRIP_GPIO_ENABLED"),
        "OCRE_TLS_EXTERNAL_RAM": ("Only the ESP32 chips have the external RAM early enough", "!ESP_SPIRAM"),
    },
}
# They can be on or off
NOT_A_FEATURE = {
    "OCRE_MERGE_HEX": "It only makes another file in the build",
}


def compare(system, options, config):
    """options: what parse() returns. config: the text of the configuration. Returns the features that are off without a
    reason, and the ones that are on and should be off."""
    enabled = {line.removeprefix("CONFIG_").removesuffix("=y")
               for line in config.splitlines() if line.startswith("CONFIG_") and line.endswith("=y")}

    def has_to_be_off(name):
        if name not in reasons:
            return False
        condition = reasons[name][1]
        if not condition:
            return True
        return bool(enabled.intersection(condition.lstrip("!").split())) != condition.startswith("!")

    reasons = OFF | OFF_ON[system]
    # An option without a title is not for the user
    features = [name for name, option in sorted(options.items())
                if option["type"] == "bool" and option["title"] and name not in NOT_A_FEATURE]
    return ([name for name in features if name not in enabled and not has_to_be_off(name)],
            [name for name in features if name in enabled and has_to_be_off(name)])


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in SYSTEMS:
        sys.exit(__doc__)
    system = SYSTEMS[sys.argv[1]]
    options = parse((ROOT / FILES[system]).read_text(encoding="utf-8"))
    config = pathlib.Path(sys.argv[2]).read_text(encoding="utf-8")
    missing, wrong = compare(system, options, config)
    for names, text in ((missing, "does not have these. Enable them in src/samples/firmware, or add the reason to"),
                        (wrong, "must not have these. Disable them in src/samples/firmware, or remove them from")):
        if names:
            print(
                f"{sys.argv[2]} {text} tests/kconfig/published.py: {', '.join(names)}", file=sys.stderr)
    if missing or wrong:
        sys.exit(1)
    print(f"{sys.argv[2]} has the features that we publish")


if __name__ == "__main__":
    main()
