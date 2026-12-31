"""Exercise dependency preparation against small local Git repositories only."""
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch


spec = importlib.util.spec_from_file_location("prepare", Path(__file__).resolve().parents[1] / "prepare.py")
prepare = importlib.util.module_from_spec(spec)
spec.loader.exec_module(prepare)


class LovyanHalPreparation(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.repo = self.root / "LovyanHAL"
        self.repo.mkdir()
        self.run_git("init", "-q")
        self.run_git("config", "user.email", "fixture@example.invalid")
        self.run_git("config", "user.name", "fixture")
        self.run_git("config", "core.hooksPath", str(self.root / "no-hooks"))
        self.old_path = self.repo / "board.hpp"
        self.old_path.write_bytes(b"old\n")
        self.run_git("add", "board.hpp")
        self.run_git("commit", "-qm", "legacy")
        self.legacy = self.run_git("rev-parse", "HEAD")
        self.old_path.write_bytes(b"upstream fix\n")
        self.run_git("commit", "-qam", "upstream")
        self.pin = self.run_git("rev-parse", "HEAD")
        self.old_path.write_bytes(b"generated patch\n")
        self.patched_blob = self.run_git("hash-object", "board.hpp")
        self.run_git("restore", "board.hpp")
        (self.root / ".webrtc" / ".git").mkdir(parents=True)
        (self.root / "shapo-gfx.rev").write_text("unused")

    def run_git(self, *args):
        command = ["git", "-C", str(self.repo), *args]
        return subprocess.run(command, capture_output=True, text=True, check=True).stdout.strip()

    def prepare_local(self, local_origin=None):
        checkout, git = prepare.checkout, prepare.git

        def only_local_checkout(directory, url, revision):
            if directory == self.repo:
                checkout(directory, url, revision)

        def local_git(directory, *args, **kwargs):
            if directory == self.root / ".webrtc":
                return subprocess.CompletedProcess(args, 0)
            self.assertEqual(directory, self.repo)
            if "fetch" in args:
                self.assertIsNotNone(local_origin)
                self.assertEqual(args[-1], self.pin)
                return git(directory, "fetch", "--depth=1", str(local_origin), self.pin, **kwargs)
            return git(directory, *args, **kwargs)

        with patch.multiple(prepare, ROOT=self.root, LOVYAN_HAL_REV=self.pin,
                            _LEGACY_LOVYAN_HAL_REV=self.legacy,
                            _LEGACY_PATCHED_BLOBS={"board.hpp": self.patched_blob}), \
             patch.object(prepare, "checkout", only_local_checkout), \
             patch.object(prepare, "git", local_git), \
             patch.object(prepare, "apply_patch"):
            prepare.prepare()

    def test_current_pin_tracked_dirty_aborts_without_changes(self):
        self.old_path.write_bytes(b"local edits\n")
        before = self.run_git("status", "--porcelain")
        with self.assertRaises(SystemExit):
            self.prepare_local()
        self.assertEqual(self.run_git("rev-parse", "HEAD"), self.pin)
        self.assertEqual(self.old_path.read_bytes(), b"local edits\n")
        self.assertEqual(self.run_git("status", "--porcelain"), before)


    def test_fresh_setup_and_repeat(self):
        origin = self.root / "local-origin"
        self.repo.rename(origin)
        self.prepare_local(local_origin=origin)
        self.assertEqual(self.run_git("rev-parse", "HEAD"), self.pin)
        self.assertEqual(self.run_git("status", "--porcelain"), "")
        self.assertEqual(self.old_path.read_bytes(), b"upstream fix\n")
        self.prepare_local()
        self.assertEqual(self.run_git("rev-parse", "HEAD"), self.pin)
        self.assertEqual(self.run_git("status", "--porcelain"), "")

    def test_legacy_generated_patch_is_replaced(self):
        self.run_git("checkout", "--detach", self.legacy)
        self.old_path.write_bytes(b"generated patch\n")
        self.prepare_local()
        self.assertEqual(self.run_git("rev-parse", "HEAD"), self.pin)
        self.assertEqual(self.old_path.read_bytes(), b"upstream fix\n")
        self.assertEqual(self.run_git("status", "--porcelain"), "")

    def test_legacy_custom_edit_is_not_discarded(self):
        self.run_git("checkout", "--detach", self.legacy)
        self.old_path.write_bytes(b"custom patch\n")
        with self.assertRaises(SystemExit):
            self.prepare_local()
        self.assertEqual(self.run_git("rev-parse", "HEAD"), self.legacy)
        self.assertEqual(self.old_path.read_bytes(), b"custom patch\n")

    def test_legacy_untracked_file_prevents_any_restoration(self):
        self.run_git("checkout", "--detach", self.legacy)
        self.old_path.write_bytes(b"generated patch\n")
        untracked = self.repo / "new.hpp"
        untracked.write_bytes(b"custom file\n")
        with self.assertRaises(SystemExit):
            self.prepare_local()
        self.assertEqual(self.run_git("rev-parse", "HEAD"), self.legacy)
        self.assertEqual(self.old_path.read_bytes(), b"generated patch\n")
        self.assertEqual(untracked.read_bytes(), b"custom file\n")

    def test_current_pin_untracked_file_aborts(self):
        untracked = self.repo / "new.hpp"
        untracked.write_bytes(b"custom file\n")
        with self.assertRaises(SystemExit):
            self.prepare_local()
        self.assertEqual(untracked.read_bytes(), b"custom file\n")
        self.assertEqual(self.run_git("rev-parse", "HEAD"), self.pin)

    def test_current_pin_staged_edit_aborts(self):
        self.old_path.write_bytes(b"staged edits\n")
        self.run_git("add", "board.hpp")
        before = self.run_git("status", "--porcelain")
        with self.assertRaises(SystemExit):
            self.prepare_local()
        self.assertEqual(self.old_path.read_bytes(), b"staged edits\n")
        self.assertEqual(self.run_git("status", "--porcelain"), before)

    def test_checkout_induced_dirty_state_aborts(self):
        hooks = self.root / "hooks"
        hooks.mkdir()
        hook = hooks / "post-checkout"
        hook.write_bytes(b"#!/bin/sh\nprintf 'hook edit\\n' > board.hpp\n")
        hook.chmod(0o755)
        self.run_git("config", "core.hooksPath", str(hooks))
        with self.assertRaises(SystemExit):
            self.prepare_local()
        self.assertEqual(self.old_path.read_bytes(), b"hook edit\n")

if __name__ == "__main__":
    unittest.main()
