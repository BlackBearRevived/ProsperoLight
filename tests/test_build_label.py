# ps5-native-app-boilerplate - A pull request's build names itself.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class BuildLabelTests(unittest.TestCase):
    def test_pull_request_artifact_and_label(self):
        workflow = (ROOT / ".github/workflows/tooling.yml").read_text(encoding="utf-8")
        self.assertIn('echo "artifact=ProsperoLight-PR$PR_NUMBER-$short" >> "$GITHUB_OUTPUT"', workflow)
        self.assertIn('echo "BUILD_LABEL=PR $PR_NUMBER, $short" >> "$GITHUB_ENV"', workflow)
        self.assertIn("name: ${{ steps.label.outputs.artifact }}", workflow)
        # A pull request uploads its ZIP and PKG as two unarchived artifacts; its source bundle
        # is written but not uploaded (over 200 MB a build).
        for suffix in (".zip", ".pkg"):
            self.assertIn(f"path: dist/pr/${{{{ steps.label.outputs.artifact }}}}{suffix}\n          archive: false", workflow)
        self.assertEqual(workflow.count("archive: false"), 2)
        self.assertNotIn("dist/pr/$ARTIFACT-source.tar.gz", workflow)
        self.assertNotIn("outputs.artifact }}-source.tar.gz", workflow)
        self.assertIn('python3 tools/deps.py bundle "dist/ProsperoLight-$CONTENT_VERSION-source.tar.gz"', workflow)

    def test_only_main_saves_caches_and_the_nightly_build_is_short_lived(self):
        workflow = (ROOT / ".github/workflows/tooling.yml").read_text(encoding="utf-8")
        # Every cache step is a restore or a main-only save, never the restore-and-save action.
        self.assertNotIn("uses: actions/cache@", workflow)
        self.assertEqual(workflow.count("uses: actions/cache/restore@"), 3)
        saves = workflow.split("uses: actions/cache/save@")
        self.assertEqual(len(saves), 4)
        for before in saves[:-1]:
            condition = before.rsplit("- name: ", 1)[1]
            self.assertIn("if: github.ref == 'refs/heads/main'", condition)
        self.assertIn("retention-days: ${{ github.event_name == 'schedule' && 1 || 14 }}", workflow)
        self.assertIn("- name: Upload build\n        if: github.event_name != 'pull_request'", workflow)
        # The release job still finds a tag's build under its commit.
        self.assertIn('echo "artifact=prosperolight-release-$GITHUB_SHA" >> "$GITHUB_OUTPUT"', workflow)
        self.assertIn('--name "prosperolight-release-$GITHUB_SHA"', workflow)
        # Event data reaches the shell through the environment, never by substitution.
        self.assertNotIn("${{ github.event.pull_request.number }}\" ", workflow)

    def test_build_writes_and_clears_the_label(self):
        build = (ROOT / "tools/build.sh").read_text(encoding="utf-8")
        self.assertIn('rm -f -- "$app/build-label.txt"', build)
        self.assertIn("printf '%s\\n' \"$BUILD_LABEL\" > \"$app/build-label.txt\"", build)
        self.assertIn("{1,40}$", build)
        launcher = (ROOT / "src/launcher/launcher_ps5.cpp").read_text(encoding="utf-8")
        self.assertIn('"/build-label.txt"', launcher)
        # The version itself comes from param.json alone.
        self.assertNotIn("build_label", (ROOT / "third_party/ps5-native-app-boilerplate/examples/update-check/update_check.c").read_text())


if __name__ == "__main__":
    unittest.main()
