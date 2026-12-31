# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""What the pages of docs/using/cli and docs/using/vfs document, to find out what the test never used.

Everything has a name, as in "ocre ps", "ocre -v", "ocre container run -k CAPABILITY", or "-D timer,every=TIME".
"""

import re
import shlex


class Page:
    def __init__(self, text):
        # The options of each command. Each option has its arguments, or an empty text if it has none. The ones for all
        # the commands are in "".
        self.commands = {"": {}}
        # The command that each shortcut means
        self.shortcuts = {}
        # The commands that have the options of another one
        same = {}

        command = None
        is_code = False
        mentioned = []
        for line in text.splitlines():
            if line.startswith("```"):
                is_code = not is_code
            elif is_code:
                # In a list of options, there are at least two spaces before the description, or it is in the next line
                if match := re.match(r"  (--?[\w-]+)(?: (\S+))?(?:  |$)", line):
                    self.add_option(command, *match.groups())
            elif line.startswith("#"):
                match = re.fullmatch(r"#+ `(.+)`", line)
                command = match[1] if match else ""
                self.commands.setdefault(command, {})
            elif match := re.fullmatch(r"Usage: `ocre ?([a-z ]*)(.*)`", line):
                command = match[1].strip()
                self.commands.setdefault(command, {})
                for option in re.findall(r"\[(--?[\w-]+)(?: ([^]]+))?\]", match[2]):
                    self.add_option(command, *option)
            elif match := re.match(r"- `(?:ocre )?(--?[\w-]+)(?: (\S+))?`(?:, `(--[\w-]+)`)?", line):
                self.add_option(command, match[1], match[2])
                if match[3]:
                    self.add_option(command, match[3], match[2])
            elif match := re.match(r"- `(.+)` → `(.+)`", line):
                self.shortcuts[match[1]] = match[2]
            elif match := re.match(r"The options are the same as for \[`(.+?)`\]", line):
                same[command] = match[1]
            else:
                mentioned += re.findall(r"`ocre ([a-z ]+)`", line)

        for command, other in same.items():
            self.commands[command] = self.commands[other]

        # Some commands have no section of their own
        for words in mentioned:
            if not self.find_command(words.split()):
                self.commands[words] = {}

    def add_option(self, command, option, argument):
        self.commands[command].setdefault(option, set()).add(argument or "")

    def find_command(self, words):
        """Returns the command or shortcut at the beginning of these words, or nothing"""
        for count in (2, 1):
            name = " ".join(words[:count])
            if name in self.commands or name in self.shortcuts:
                return name
        return ""

    def names(self):
        """Everything that is documented"""
        names = {f"ocre {name}" for name in [
            *self.commands, *self.shortcuts] if name}
        for command, options in self.commands.items():
            for option, arguments in options.items():
                names |= {option_name(command, option, argument)
                          for argument in arguments}
        return names

    def parse_options(self, command, words):
        """Remove the options from the beginning of the words. Returns their names."""
        names = set()
        # As for getopt(), a single "-" is not an option
        while words and words[0].startswith("-") and words[0] != "-":
            option = words.pop(0)
            arguments = self.commands[command].get(option, {""})
            value = words.pop(0) if arguments != {""} and words else ""
            # The same option can have different kinds of arguments. A path starts with a slash.
            names |= {option_name(command, option, argument) for argument in arguments
                      if len(arguments) == 1 or argument.startswith("/") == value.startswith("/")}
        return names

    def parse(self, line):
        """Returns the names of everything that this line uses. It can have more than one command, as in a pipe."""
        names = set()
        lexer = shlex.shlex(line, posix=True, punctuation_chars=True)
        lexer.whitespace_split = True
        lexer.commenters = ""
        words = list(lexer)
        while "ocre" in words:
            words = words[words.index("ocre") + 1:]
            end = next((i for i, word in enumerate(words)
                       if word[0:1] and word[0] in "();<>|&"), len(words))
            args = words[:end]
            names |= self.parse_options("", args)
            if not args:
                continue
            name = self.find_command(args)
            if not name:
                is_group = any(command.startswith(f"{args[0]} ")
                               for command in self.commands)
                if is_group and len(args) == 1:
                    # This only shows the help of the group, as in "ocre container"
                    continue
                name = " ".join(args[:2 if is_group else 1])
            names.add(f"ocre {name}")
            command = self.shortcuts.get(name, name)
            if command in self.commands:
                names |= self.parse_options(
                    command, args[len(name.split()):])
        return names


class Drivers:
    """The drivers in the table of docs/using/vfs/README.md, and the options in the table of each page"""

    def __init__(self, directory):
        self.names = set()
        text = (directory / "README.md").read_text(encoding="utf-8")
        for driver, page in re.findall(r"^\| \[`(\w+)`\]\((drivers/\w+\.md)\)", text, re.MULTILINE):
            self.names.add(f"-D {driver}")
            text = (directory / page).read_text(encoding="utf-8")
            section = text.split("\n## Options\n")[1].split("\n## ")[0]
            for cell in re.findall(r"^\| (`[^|]*)", section, re.MULTILINE):
                self.names |= {f"-D {driver},{option}"
                               for option in re.findall("`(.+?)`", cell)}

    def parse(self, line):
        """Returns the names of the drivers and options that this line uses"""
        names = set()
        for quoted, plain in re.findall(r" -D (?:'(.+?)'|(\S+))", line):
            driver, *options = re.split(r"(?<!\\),",
                                        (quoted or plain).split("=", 1)[1])
            names.add(f"-D {driver}")
            for option in options:
                name = f"-D {driver},{option}"
                if name not in self.names:
                    # The value can be anything. The documentation has a word in capital letters instead.
                    key = name.split("=")[0]
                    name = next((other for other in self.names
                                 if re.fullmatch(rf"{key}=[A-Z_]+", other)), name)
                names.add(name)
        return names


def option_name(command, option, argument):
    return " ".join(filter(None, ("ocre", command, option, argument)))
