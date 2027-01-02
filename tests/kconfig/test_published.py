#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test published.py, which checks the firmware that we publish"""

import unittest

from published import NOT_A_FEATURE, OFF, OFF_ON, compare
from test_kconfig import FILES, ROOT, parse


def make_option(kind="bool", title='"Title"'):
    return {"type": kind, "title": title}


class PublishedTest(unittest.TestCase):
    def test_missing(self):
        options = {name: make_option()
                   for name in ("OCRE_A", "OCRE_B", "OCRE_C", "OCRE_ONLY_SIGNED_IMAGES")}
        options["OCRE_D"] = make_option("int")
        options["OCRE_E"] = make_option(title=None)
        # Also one that the configuration does not name, because another option is missing
        self.assertEqual((["OCRE_B", "OCRE_C"], []), compare(
            "NuttX", options, "CONFIG_OCRE_A=y\n# CONFIG_OCRE_B is not set\nCONFIG_OCRE_BB=y\n"))

    def test_has_to_be_off(self):
        unsafe = ("OCRE_ONLY_SIGNED_IMAGES",
                  "OCRE_REMOTE_WITHOUT_KEY", "OCRE_VFS_RANDOM_TEST")
        for system in FILES:
            for name in unsafe:
                with self.subTest(option=name, system=system):
                    self.assertEqual(
                        ([], [name]), compare(system, {name: make_option()}, f"CONFIG_{name}=y\n"))

    def test_test_random(self):
        """Without good random numbers, https is not secure. Only a simulator has no others."""
        random = {"OCRE_TLS_TEST_RANDOM": make_option()}
        line = "CONFIG_OCRE_TLS_TEST_RANDOM=y\n"
        for system in FILES:
            self.assertEqual(
                ([], ["OCRE_TLS_TEST_RANDOM"]), compare(system, random, line))
            self.assertEqual(([], []), compare(system, random, ""))
        for system, simulator in (("NuttX", "ARCH_SIM"), ("Zephyr", "ARCH_POSIX"), ("Zephyr", "QEMU_TARGET")):
            self.assertEqual(
                ([], []), compare(system, random, f"{line}CONFIG_{simulator}=y\n"))

    def test_not_a_feature(self):
        options = {"OCRE_MERGE_HEX": make_option()}
        for config in ("", "CONFIG_OCRE_MERGE_HEX=y\n"):
            self.assertEqual(([], []), compare("Zephyr", options, config))

    def test_condition(self):
        aot = {"OCRE_WAMR_AOT": make_option()}
        self.assertEqual((["OCRE_WAMR_AOT"], []), compare("Zephyr", aot, ""))
        self.assertEqual(([], []), compare(
            "Zephyr", aot, "CONFIG_SOC_SERIES_ESP32S3=y\n"))
        self.assertEqual(([], []), compare("NuttX", aot, ""))
        ram = {"OCRE_TLS_EXTERNAL_RAM": make_option()}
        self.assertEqual(([], []), compare("Zephyr", ram, ""))
        self.assertEqual((["OCRE_TLS_EXTERNAL_RAM"], []), compare(
            "Zephyr", ram, "CONFIG_ESP_SPIRAM=y\n"))

    def test_list(self):
        """Without the option, the reason is for nothing"""
        for system, path in FILES.items():
            options = parse((ROOT / path).read_text(encoding="utf-8"))
            for name, (reason, _) in (OFF | OFF_ON[system]).items():
                with self.subTest(option=name, system=system):
                    self.assertEqual("bool", options[name]["type"])
                    self.assertTrue(reason)
        for name, reason in NOT_A_FEATURE.items():
            self.assertTrue(any(name in parse((ROOT / path).read_text(encoding="utf-8"))
                                for path in FILES.values()))
            self.assertTrue(reason)


if __name__ == "__main__":
    unittest.main()
