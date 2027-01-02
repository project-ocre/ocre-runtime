#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Check that the last job of main.yml waits for all the others.

GitHub only requires this one before a merge. So a job that is missing in its list could fail, and nobody would notice.
"""

import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
MAIN = ROOT / ".github/workflows/main.yml"
LAST = "all-checks"

# The jobs that do not have to pass, and why
OTHERS = {
    "devcontainer-tags": "It runs after the last one, and only on main",
}


class Main(unittest.TestCase):
    def setUp(self):
        text = MAIN.read_text()
        text = text[text.index("\njobs:\n"):]
        name = r"^  ['\"]?([\w-]+)['\"]?:[ \t]*(?:#.*)?\n"
        parts = re.split(name, text, flags=re.M)
        self.jobs = dict(zip(parts[1::2], parts[2::2]))

    def test_all_jobs_are_required(self):
        needs = self.jobs[LAST].split("\n    needs:\n")[1]
        needs = re.match(r"(?:      - [\w-]+\n)+", needs)[0]
        needs = re.findall(r"- ([\w-]+)", needs)
        self.assertGreater(len(needs), 10)
        self.assertEqual(sorted({*self.jobs} - {LAST, *OTHERS}), sorted(needs))

    def test_it_always_runs(self):
        """GitHub counts a required job that is skipped as passed."""
        self.assertIn("\n    if: always()\n", self.jobs[LAST])

    def test_only_success_is_enough(self):
        self.assertIn('all(.[]; .result == "success")', self.jobs[LAST])

    def test_no_failure_is_hidden(self):
        """With this option, GitHub reports a job that failed as passed."""
        for name in {*self.jobs} - {*OTHERS}:
            self.assertNotIn("continue-on-error", self.jobs[name], name)


if __name__ == "__main__":
    unittest.main()
