import hashlib
from pathlib import Path
import tempfile
import subprocess
import unittest

from model_pack import catalog, inspect_pack, render_header, stage_pack, stage_notices, verify_sources, prepare_sources


class ModelPackTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.data = catalog()
        for model in self.data["models"]:
            payload = model["id"].encode()
            model["bytes"] = len(payload)
            model["sha256"] = hashlib.sha256(payload).hexdigest()
            (self.root / model["file"]).write_bytes(payload)

    def test_complete(self):
        self.assertEqual(inspect_pack(self.root, self.data)["profiles"], {"kome-min": True, "kome": True, "mame": True})

    def test_optional_profile_missing_does_not_disable_default(self):
        (self.root / "kome.bin").unlink()
        (self.root / "english.bin").write_bytes(b"broken")
        self.assertEqual(inspect_pack(self.root, self.data)["profiles"], {"kome-min": True, "kome": False, "mame": False})

    def test_shared_reading_corrupt_disables_all(self):
        file = self.root / "mame-yomi.bin"
        file.write_bytes(b"xxxx")  # same size, wrong hash
        result = inspect_pack(self.root, self.data)
        self.assertEqual(result["models"]["yomi"], "sha256-mismatch")
        self.assertFalse(any(result["profiles"].values()))

    def test_symlink_rejected(self):
        file = self.root / "words.bin"
        file.unlink()
        file.symlink_to("kome.bin")
        self.assertEqual(inspect_pack(self.root, self.data)["models"]["kome-words"], "not-regular-file")

    def test_untrusted_extra_manifest_does_not_override_catalog(self):
        (self.root / "catalog.json").write_text('{}')
        self.assertTrue(all(inspect_pack(self.root, self.data)["profiles"].values()))

    def make_source_fixture(self):
        roots = {name: self.root / name for name in ("kome", "mame")}
        for name, root in roots.items():
            (root / "models").mkdir(parents=True)
            (root / "LICENSES").mkdir()
            (root / "src").mkdir()
            (root / "CMakeLists.txt").write_text("# fixture")
            (root / ".gitignore").write_text("src/*.c\n")
            for model in self.data["models"]:
                if model["source"] == name or model["id"] == "yomi":
                    (root / "models" / model["file"]).write_bytes((self.root / model["file"]).read_bytes())
            for notice in ("LICENSE", "NOTICE", "LICENSES/upstream.txt"):
                (root / notice).write_text(f"fixture-{name}-{notice}")
            def git(*args):
                return subprocess.check_output(["git", "-C", str(root), *args], text=True).strip()
            git("init", "--quiet")
            git("add", ".")
            git("-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "-c", "core.hooksPath=/dev/null", "commit", "--quiet", "-m", "fixture")
            self.data["upstream"][name] = git("rev-parse", "HEAD")
        return roots

    def test_stage_copies_verified_models_and_license_records_without_overwrite(self):
        roots = self.make_source_fixture()
        output = self.root / "staged"
        stage_pack(roots, output, self.data)
        self.assertTrue(all(inspect_pack(output, self.data)["profiles"].values()))
        for name in roots:
            for notice in ("LICENSE", "NOTICE", "LICENSES/upstream.txt"):
                self.assertEqual((output / "licenses" / name / notice).read_text(), f"fixture-{name}-{notice}")
        with self.assertRaises(FileExistsError):
            stage_pack(roots, output, self.data)

    def test_build_verification_rejects_ignored_sources_in_upstream_glob(self):
        roots = self.make_source_fixture()
        verify_sources(roots, self.data)
        (roots["kome"] / "src" / "extra.c").write_text("ignored source")
        with self.assertRaises(ValueError):
            verify_sources(roots, self.data)

    def test_explicit_prepare_reuses_pinned_checkouts_without_fetch(self):
        roots = self.make_source_fixture()
        self.data["repositories"] = {name: str(root) for name, root in roots.items()}
        cache = self.root / "cache"
        result = prepare_sources(cache, self.data)
        verify_sources(result, self.data)
        self.data["repositories"] = {name: "/nonexistent" for name in roots}
        self.assertEqual(prepare_sources(cache, self.data), result)
        (result["kome"] / "NOTICE").write_text("changed")
        with self.assertRaises(ValueError):
            prepare_sources(cache, self.data)

    def test_stage_notices_is_idempotent_and_fails_on_modified_output(self):
        roots = self.make_source_fixture()
        notices = self.root / "build-notices"
        stage_notices(roots, notices, self.data)
        stage_notices(roots, notices, self.data)
        self.assertEqual((notices / "kome" / "NOTICE").read_text(), "fixture-kome-NOTICE")
        (notices / "kome" / "NOTICE").write_text("wrong")
        with self.assertRaises(ValueError):
            stage_notices(roots, notices, self.data)

    def test_production_catalog_budget_and_generated_header(self):
        data = catalog()
        sizes = {model["id"]: model["bytes"] for model in data["models"]}
        self.assertEqual(sum(sizes.values()), 696658)
        self.assertEqual({name: sum(sizes[i] for i in ids) for name, ids in data["profiles"].items()},
                         {"kome-min": 323808, "kome": 369900, "mame": 561956})
        generated = render_header(data)
        self.assertEqual(Path(__file__).with_name("local_tts_model_catalog.hpp").read_text(), generated)
        data["profiles"] = dict(reversed(list(data["profiles"].items())))
        self.assertEqual(render_header(data), generated)


if __name__ == "__main__":
    unittest.main()
