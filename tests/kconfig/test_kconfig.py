#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Compare the options of Ocre for NuttX and for Zephyr.

Each system has its own Kconfig file, because the two are different in what they depend on and what they enable. But an
option that is in both has to be the same for the user: the type, the title, the default, the range and the help text.
A new option has to be in both files, or in one of the lists below, with the reason.

In a help text, a paragraph that is only for one system begins with "On NuttX, " or "On Zephyr, ".
"""

import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FILES = {"NuttX": "nuttx/ocre/Kconfig", "Zephyr": "zephyr/Kconfig"}

# The options that only one system has, and why
ONLY = {
    "NuttX": {
        "OCRE_COMMAND_STACK_SIZE": "On Zephyr, this is DYNAMIC_THREAD_STACK_SIZE",
        "OCRE_CONTAINER_INPUT": "On Zephyr, this is always there if the containers have logs",
        "OCRE_CONTAINER_STACK_SIZE": "On Zephyr, this is DYNAMIC_THREAD_STACK_SIZE",
        "OCRE_HTTPS_CA_FILES": "On Zephyr, this is a variable of CMake, because the files can be relative to the application",
        "OCRE_LOG_LEVEL": "Zephyr makes this one from its template for logs",
        "OCRE_LOG_LEVEL_DEFAULT": "Zephyr can change the level of its logs in the shell",
        "OCRE_SOCKET_PATH": "Only ocred has a local socket",
        "OCRE_TRUST_FILES": "On Zephyr, this is a variable of CMake, because the files can be relative to the application",
        "SYSTEM_OCRE": "On Zephyr, this is OCRE",
        "SYSTEM_OCRE_CLI": "On Zephyr, this is OCRE_SHELL",
        "SYSTEM_OCRE_DAEMON": "On Zephyr, this is a part of OCRE_SHELL",
        "SYSTEM_OCRE_DAEMON_PRIORITY": "On Zephyr, the containers always have the lowest priority of an application",
        "SYSTEM_OCRE_DAEMON_STACKSIZE": "On Zephyr, this is DYNAMIC_THREAD_STACK_SIZE",
        "SYSTEM_OCRE_HEAPSIZE": "On Zephyr, a command is not a program with its own memory",
        "SYSTEM_OCRE_STACKSIZE": "On Zephyr, this is SHELL_STACK_SIZE",
        "SYSTEM_OCRE_VERSION": "The build of NuttX can download Ocre. Zephyr has west for this",
        "SYSTEM_OCRE_WAMR_VERSION": "The build of NuttX can download the runtime engine. Zephyr has west for this",
    },
    "Zephyr": {
        "OCRE_CONTAINER_THREADS": "On NuttX, a thread of a container is made when the container asks for it",
        "OCRE_CONTAINER_THREAD_STACK_SIZE": "On NuttX, this is OCRE_CONTAINER_STACK_SIZE",
        "OCRE_DOWNLOAD": "On NuttX, this is NETUTILS_WEBCLIENT",
        "OCRE_DOWNLOAD_HTTPS_SEC_TAG": "Only Zephyr has a list of certificates with numbers",
        "OCRE_GPIO_LED_STRIP": "Only Zephyr has this driver",
        "OCRE_GPIO_LED_STRIP_INIT_PRIORITY": "Only Zephyr has this driver",
        "OCRE_MERGE_HEX": "Only Zephyr puts the storage partition into the firmware",
        "OCRE_REMOTE_TLS": "Not for the user. On NuttX, each option has the complete condition",
        "OCRE_SHELL": "On NuttX, this is SYSTEM_OCRE_CLI",
        "OCRE_SIGNATURES": "Not for the user. It enables what both types of signatures need in Zephyr",
        "OCRE_STORAGE_PARTITION": "Only Zephyr puts the storage partition into the firmware",
        "OCRE_STORAGE_PARTITION_ADDR": "Only Zephyr puts the storage partition into the firmware",
        "OCRE_STORAGE_PARTITION_BLOCK_SIZE": "Only Zephyr puts the storage partition into the firmware",
        "OCRE_STORAGE_PARTITION_SIZE": "Only Zephyr puts the storage partition into the firmware",
        "OCRE_TLS_EXTERNAL_RAM": "On NuttX, the external RAM is a part of the heap",
        "OCRE_VFS_NET_NO_HALF_CLOSE": "Not for the user. NuttX can end only one direction of a connection",
        "OCRE_VFS_NO_WATCH_THREAD": "Not for the user. Only for the sockets of native_sim",
    },
}

# What is different in an option that both have, and why
DIFFERENT = {
    "OCRE_CONTAINER_LOG_IN_RAM": {"default": "Not for the user. The same condition, written in another way"},
    "OCRE_CONTAINER_LOG_SIZE": {"default": "On Zephyr, an application without the shell does not need logs"},
    "OCRE_DEFAULT_WORKING_DIRECTORY": {"default": "The usual directory of the file system"},
    "OCRE_KEEP_CONTAINERS": {"default": "On NuttX, ocred is made for this"},
    "OCRE_MAX_COMMANDS": {"default": "On Zephyr, files and entries of poll() are reserved for each command in the build",
                          "range": "On Zephyr, files and entries of poll() are reserved for each command in the build"},
    "OCRE_REMOTE_KEY_FILE": {"default": "The usual directory of the file system"},
    "OCRE_SIGNATURE_P384": {"default": "The same condition, but Zephyr has OCRE_REMOTE_TLS for a part of it"},
    "OCRE_SIGNATURE_P521": {"default": "The same condition, but Zephyr has OCRE_REMOTE_TLS for a part of it"},
}


# What does not matter for the user of an option
IGNORED = ("depends", "select", "imply", "option")
# The options in another file would be missing here. This one is from Zephyr, and has none of Ocre.
SOURCES = ('source "subsys/logging/Kconfig.template.log_config"',)


def make_option():
    return {"type": None, "title": None, "default": [], "range": [], "help": []}


def indentation(line):
    line = line.expandtabs(8)
    return len(line) - len(line.lstrip())


def split_help(lines):
    """The paragraphs of a help text, without the line breaks"""
    text = "\n".join(line.strip() for line in lines)
    return [" ".join(paragraph.split()) for paragraph in re.split(r"\n{2,}", text) if paragraph.strip()]


def parse(text):
    """The options of Ocre in a Kconfig file, with what the user sees of them. It only knows the forms that our files use. With
    another one, it fails, because without it, nobody would notice that an option is missing."""
    options = {}
    lines = iter([*text.splitlines(), "endmenu"])
    option = None
    line = next(lines)
    while line is not None:
        words = line.split(None, 1)
        following = None
        if not words or words[0].startswith("#"):
            pass
        elif line.endswith("\\"):
            raise ValueError(f"This continues in the next line: {line}")
        elif re.fullmatch(r"\s*(menu)?config \w+\s*", line):
            option = make_option()
            name = words[1].strip()
            if name in options:
                raise ValueError(f"{name} is there twice")
            options[name] = option
        elif words[0] in ("if", "endif", "endmenu", "endchoice") or line.strip() in SOURCES or re.match(r"[\w-]+ :?= ", line):
            # The last one is a variable, which is only for the conditions
            option = None
        elif words[0] in ("menu", "comment", "choice"):
            # They can have the same lines as an option, but are none
            option = make_option()
        elif option and words[0] in ("bool", "int", "hex", "string", "def_bool"):
            option["type"] = words[0].removeprefix("def_")
            if words[0] == "def_bool":
                option["default"].append(words[1])
            elif len(words) > 1:
                if not words[1].startswith('"'):
                    raise ValueError(f"This is not a title: {line}")
                option["title"] = words[1]
        elif option and words[0] in ("default", "range"):
            option[words[0]].append(words[1])
        elif option and line.strip() in ("help", "---help---"):
            block = []
            width = None
            for following in lines:
                if following.strip():
                    width = indentation(
                        following) if width is None else width
                    # It ends with the first line that is less indented
                    if indentation(following) < width or not width:
                        break
                block.append(following)
            option["help"] = split_help(block)
        elif not option or words[0] not in IGNORED:
            raise ValueError(f"This script does not know this line: {line}")
        line = following if following is not None else next(lines, None)
    for option in options.values():
        # Without any, this is the default
        if option["type"] == "bool" and option["default"][-1:] == ["n"]:
            option["default"].pop()
    return {name: option for name, option in options.items() if name.startswith(("OCRE_", "SYSTEM_OCRE"))}


def common_help(option, system):
    """Without the paragraphs that are only for this system"""
    return [paragraph for paragraph in option["help"] if not paragraph.startswith(f"On {system}, ")]


def used_names(text, is_c):
    """The options in a source file. A comment does not use them, and a definition also does not."""
    comment = r"/\*.*?\*/|//[^\n]*" if is_c else r"(?m)^\s*#.*$"
    text = re.sub(comment, "", text, flags=re.DOTALL if is_c else 0)
    if is_c:
        text = re.sub(r"#\s*define\s+CONFIG_\w+", "", text)
    return set(re.findall(r"CONFIG_(\w*OCRE\w*)", text))


class KconfigTest(unittest.TestCase):
    maxDiff = None

    @classmethod
    def setUpClass(cls):
        cls.options = {system: parse((ROOT / path).read_text(encoding="utf-8"))
                       for system, path in FILES.items()}
        cls.common = sorted(
            cls.options["NuttX"].keys() & cls.options["Zephyr"].keys())

    def test_found(self):
        """Otherwise, the other tests would compare nothing"""
        self.assertGreater(len(self.common), 40)
        option = self.options["NuttX"]["OCRE_IMAGE_MAX_FILES"]
        self.assertEqual(("int", '"Maximum number of files in an image"', ["256"], ["1 65536"]),
                         (option["type"], option["title"], option["default"], option["range"]))
        self.assertIn("An image with more files is refused.",
                      option["help"][0])

    def test_only_one_system(self):
        for system, other in (("NuttX", "Zephyr"), ("Zephyr", "NuttX")):
            only = self.options[system].keys() - self.options[other].keys()
            self.assertEqual(
                sorted(ONLY[system]), sorted(only),
                f"Options that are only in {FILES[system]}. Add them for {other} too, or to ONLY, with the reason")

    def test_same(self):
        for name in self.common:
            for part in ("type", "title", "default", "range"):
                nuttx, zephyr = (self.options[system][name][part]
                                 for system in FILES)
                with self.subTest(option=name, part=part):
                    if part in DIFFERENT.get(name, {}):
                        self.assertNotEqual(
                            nuttx, zephyr, "They are the same now. Remove this from DIFFERENT")
                    else:
                        self.assertEqual(nuttx, zephyr)

    def test_help(self):
        for name in self.common:
            with self.subTest(option=name):
                self.assertEqual(*(common_help(self.options[system][name], system) for system in FILES),
                                 'A paragraph for only one system begins with "On NuttX, " or "On Zephyr, "')

    def test_help_for_the_other_system(self):
        for system, other in (("NuttX", "Zephyr"), ("Zephyr", "NuttX")):
            for name, option in self.options[system].items():
                with self.subTest(option=name, system=system):
                    self.assertFalse(
                        [text for text in option["help"] if text.startswith(f"On {other}, ")])

    def test_help_is_there(self):
        """Who sees an option also wants to know what it does"""
        for system, options in self.options.items():
            for name, option in options.items():
                if option["title"]:
                    with self.subTest(option=name, system=system):
                        self.assertTrue(common_help(option, system))

    def test_used(self):
        """With another name than in the code, an option does nothing, and nobody notices it. With
        OCRE_ONLY_SIGNED_IMAGES, the firmware would accept all the images."""
        names = set()
        for directory in ("src", "nuttx", "zephyr"):
            for path in (ROOT / directory).rglob("*"):
                # The samples and the tests only set the options
                if "samples" not in path.relative_to(ROOT).parts and path.is_file() and (
                        path.suffix in (".c", ".h", ".cmake", ".txt", ".defs", "")) and path.name != "Kconfig":
                    names |= used_names(path.read_text(
                        encoding="utf-8", errors="replace"), path.suffix in (".c", ".h"))
        for system, options in self.options.items():
            for name, option in options.items():
                # One without a title is not for the user. It can be there only for the conditions of others.
                if option["title"]:
                    with self.subTest(option=name, system=system):
                        self.assertIn(name, names)

    def test_lists(self):
        for name in DIFFERENT:
            self.assertIn(name, self.common)
        for reason in (*ONLY["NuttX"].values(), *ONLY["Zephyr"].values(),
                       *(reason for parts in DIFFERENT.values() for reason in parts.values())):
            self.assertTrue(reason)


class ParseTest(unittest.TestCase):
    """What this file would not notice by itself if the script read the files in a wrong way"""

    def test_parse(self):
        self.assertEqual({
            "OCRE_A": {"type": "int", "title": '"A"', "default": ["1 if X", "2"], "range": ["0 3"],
                       "help": ["One two", "if this is a text config OCRE_X"]},
            "OCRE_B": {"type": "bool", "title": None, "default": ["y"], "range": [], "help": []},
            "OCRE_C": {"type": "bool", "title": '"C"', "default": [], "range": [], "help": ["End"]},
        }, parse('config OCRE_A\n\tint "A"\n\tdefault 1 if X\n\tdefault 2\n\trange 0 3\n\t---help---\n\t\tOne\n\t\ttwo\n\n'
                 "\t\tif this is a text\n\t\tconfig OCRE_X\n\nif OCRE_A\n\n    config OCRE_B\n    def_bool y\n"
                 'config OTHER\n\tbool\nendif\n# A comment\nconfig OCRE_C\n  bool "C"\n  default n\n  help\n    End'))

    def test_used_names(self):
        self.assertEqual({"OCRE_A", "SYSTEM_OCRE"}, used_names(
            "#if CONFIG_OCRE_A /* CONFIG_OCRE_B\n * CONFIG_OCRE_C */\n// CONFIG_OCRE_D\n#ifdef CONFIG_SYSTEM_OCRE", True))
        self.assertEqual({"OCRE_A"}, used_names(
            "if(CONFIG_OCRE_A)\n  # CONFIG_OCRE_B\n", False))

    def test_unknown(self):
        """Each of these would hide an option, or what it is"""
        option = 'config OCRE_A\n\tbool "A"\n'
        for text in (
                'config OCRE_A\n\tbool\n\tprompt "A"\n',
                "config OCRE_A # A comment\n\tbool\n",
                "config OCRE_A\n\tbool # A comment\n",
                'config OCRE_A\n\ttristate "A"\n',
                option + "menuconfig OCRE_B # A comment\n\tbool\n",
                option + 'rsource "Kconfig.more"\n',
                option + 'source "Kconfig.more"\n',
                option + "configs\n",
                option + "\tdepends on X && \\\n\t\tY\n",
                'if X\n\tbool "A"\nendif\n',
                "config\n",
                "default y\n"):
            with self.subTest(text), self.assertRaises(ValueError):
                parse(text)

    def test_known(self):
        self.assertEqual(["OCRE_A", "OCRE_B"], sorted(parse(
            'menu "M"\n\tdepends on X\nmenuconfig OCRE_A\n\tbool "A"\n\tdepends on X\n\tselect Y\n\timply Z\n'
            'endmenu\nX := y\ncomment "C"\n\tdepends on X\nchoice OCRE_C\n\tdefault OCRE_B\n'
            'config OCRE_B\n\tbool\nendchoice\nsource "subsys/logging/Kconfig.template.log_config"\n')))

    def test_twice(self):
        with self.assertRaises(ValueError):
            parse("config OCRE_A\n\tbool\nconfig OCRE_A\n\tbool\n")


if __name__ == "__main__":
    unittest.main()
