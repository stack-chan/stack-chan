"""Check tool configuration, changed-line isolation, and real diagnostic failures."""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[2]


class QualityGateTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.repo = Path(temporary.name)
        self.firmware = self.repo / "firmware"
        self.root = self.firmware / "ports/esp_idf"
        (self.root / "tools").mkdir(parents=True)
        (self.firmware / "packages/probes/probe").mkdir(parents=True)
        for f in (".clang-tidy", ".clang-format", "ruff.toml", "tools/quality.py"):
            shutil.copy(SOURCE / f, self.root / f)
        self.py = self.root / "tools/example.py"
        self.cpp = self.firmware / "packages/probes/probe/mod.cpp"
        self.py.write_text("old_value   =    1\n\n\ndef result():\n    return 1\n", encoding="utf8")
        self.cpp.write_text(
            "int old( ){return 0;}\n\nunsigned result() {\n    return 1;\n}\n", encoding="utf8"
        )
        self.git("init", "-q")
        self.git("add", ".")
        self.base = self.git("write-tree").strip()

    def git(self, *arguments):
        return subprocess.check_output(["git", *arguments], cwd=self.repo, text=True)

    def gate(self, *arguments):
        return subprocess.run(
            [sys.executable, "tools/quality.py", "--base", self.base, *arguments],
            cwd=self.root,
            capture_output=True,
            text=True,
        )

    def test_unchanged_debt_and_new_diagnostics(self):
        self.py.write_text(self.py.read_text().replace("return 1", "return 2"))
        self.cpp.write_text(self.cpp.read_text().replace("return 1", "return 2"))
        clean = self.gate()
        self.assertEqual(clean.returncode, 0, clean.stderr)
        self.py.write_text(self.py.read_text().replace("return 2", "return missing"))
        self.cpp.write_text(self.cpp.read_text().replace("return 2", "return sizeof(sizeof(int))"))
        errors = self.gate()
        self.assertNotEqual(errors.returncode, 0)
        self.assertIn("F821", errors.stderr)
        self.assertIn("bugprone-sizeof-expression", errors.stderr)

    def test_new_integration_branch_compares_every_pushed_commit(self):
        self.git("config", "user.name", "test")
        self.git("config", "user.email", "test@localhost")
        self.git("commit", "-qm", "default branch")
        default = self.git("rev-parse", "HEAD").strip()
        self.git("update-ref", "refs/remotes/origin/develop", default)
        source = self.root / "components/mod_loader/installed.cpp"
        source.parent.mkdir(parents=True)
        source.write_text("int installed = 1;\n")
        self.git("add", ".")
        self.git("commit", "-qm", "integration layout")
        integration = self.git("rev-parse", "HEAD").strip()
        self.git("update-ref", "refs/remotes/origin/codex/stackchan-core-layout", integration)
        source.write_text("int installed = 2;\n")
        self.git("commit", "-qam", "change unconfigured source")
        previous = self.git("rev-parse", "HEAD").strip()
        self.git("commit", "-q", "--allow-empty", "-m", "second pushed commit")

        def select(push="", pr="", manual=""):
            env = dict(
                os.environ, PUSH_BASE=push, PR_BASE=pr, MANUAL_BASE=manual, DEFAULT_BRANCH="develop"
            )
            return subprocess.check_output(
                ["bash", SOURCE / "tools/quality-base.sh"], cwd=self.repo, env=env, text=True
            ).strip()

        zero = "0" * 40
        self.base = select(push=zero)
        self.assertEqual(self.base, integration)
        self.assertEqual(select(pr=integration), integration)
        self.assertEqual(select(push=previous), previous)
        self.assertEqual(select(manual=previous), previous)
        self.assertEqual(select(), default)
        database = self.root / "build/quality/compile_commands.json"
        database.parent.mkdir(parents=True)
        database.write_text("[]")
        result = self.gate("--only", "tidy")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("installed.cpp has no ESP-IDF compile command", result.stderr)

        self.git("checkout", "-q", "--detach", default)
        self.git("commit", "-q", "--allow-empty", "-m", "unrelated branch")
        self.assertEqual(select(push=zero), default)

    def test_first_pull_request_checks_changes_since_adoption(self):
        self.git("config", "user.name", "test")
        self.git("config", "user.email", "test@localhost")
        self.git("rm", "--cached", "-q", "-r", ".")
        self.git("commit", "--allow-empty", "-qm", "upstream before port")
        original = self.git("rev-parse", "HEAD").strip()
        self.git("add", str(self.py), str(self.cpp))
        self.git("commit", "-qm", "existing port")
        self.git("add", ".")
        self.git("commit", "-qm", "introduce gate")
        self.base = original
        clean = self.gate()
        self.assertEqual(clean.returncode, 0, clean.stderr)
        self.py.write_text(self.py.read_text().replace("return 1", "return missing"))
        self.assertIn("F821", self.gate().stderr)

    def test_native_target_definitions_and_wasm_guest_fixtures(self):
        tests = self.root / "tests/installed_mod"
        tests.mkdir(parents=True)
        (tests / "CMakeLists.txt").touch()
        native = tests / "widget_render.cpp"
        native.write_text("#ifndef NATIVE_TARGET_FLAG\n#error missing target settings\n#endif\n")
        (tests / "widget_session_mod.cpp").write_text(
            "#ifndef __wasm__\n#error guest requires wasm32\n#endif\n"
        )
        database = self.root / "build/quality/native/compile_commands.json"
        database.parent.mkdir(parents=True)
        database.write_text(
            json.dumps(
                [
                    {
                        "directory": str(self.root),
                        "file": str(native),
                        "arguments": ["c++", "-DNATIVE_TARGET_FLAG", "-c", str(native)],
                    }
                ]
            )
        )
        result = self.gate("--only", "tidy")
        self.assertEqual(result.returncode, 0, result.stderr)
        database.write_text("[]")
        result = self.gate("--only", "tidy")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("missing from the native test build", result.stderr)

    def test_podcast_fixture_header_uses_artwork_target(self):
        tests = self.firmware / "packages/examples/podcast/tests"
        fixture = tests / "artwork_fixture"
        fixture.mkdir(parents=True)
        (fixture / "probe.hpp").write_text(
            "#ifndef ARTWORK_HTTP_STUB\n#error missing artwork target\n#endif\n"
        )
        database = self.root / "build/quality/podcast/compile_commands.json"
        database.parent.mkdir(parents=True)
        consumer = tests / "artwork_service.cpp"
        database.write_text(
            json.dumps(
                [
                    {
                        "file": str(consumer),
                        "directory": str(self.root),
                        "arguments": ["c++", "-DARTWORK_HTTP_STUB", "-c", str(consumer)],
                    }
                ]
            )
        )
        result = self.gate("--only", "tidy")
        self.assertEqual(result.returncode, 0, result.stderr)
        database.write_text("[]")
        self.assertIn("missing artwork-service target", self.gate("--only", "tidy").stderr)

    def test_portable_core_keeps_changed_line_checks_after_a_move(self):
        core = self.firmware / "core/expression/avds/probe.c"
        core.parent.mkdir(parents=True)
        self.git("mv", str(self.cpp), str(core))
        self.assertEqual(self.gate("--only", "format").returncode, 0)
        core.write_text(core.read_text().replace("return 1", "return sizeof(sizeof(int))"))
        result = self.gate("--only", "tidy")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("bugprone-sizeof-expression", result.stdout + result.stderr)

    def test_cross_root_move_preserves_changed_line_isolation(self):
        legacy = self.repo / "stackchan-idf/packages/probes/probe/legacy.py"
        legacy.parent.mkdir(parents=True)
        legacy.write_text("old_value   =    1\n\n\ndef result():\n    return 1\n", encoding="utf8")
        self.git("add", str(legacy))
        self.base = self.git("write-tree").strip()
        moved = self.firmware / "packages/probes/probe/legacy.py"
        self.git("mv", str(legacy), str(moved))
        moved.write_text(moved.read_text().replace("return 1", "return 2"), encoding="utf8")
        result = self.gate("--only", "python")
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_format_new_file_and_changed_lines(self):
        self.py.write_text(self.py.read_text().replace("return 1", "return [1,2]"))
        new = self.firmware / "packages/probes/probe/new.hpp"
        new.write_text("inline int value( ){return 1;}\n")
        self.assertNotEqual(self.gate("--only", "format").returncode, 0)
        self.assertEqual(self.gate("--fix-format").returncode, 0)
        self.assertEqual(self.gate("--only", "format").returncode, 0)
        self.assertIn("old_value   =    1", self.py.read_text())
        self.assertIn("return [1, 2]", self.py.read_text())

    def test_abi_and_split_sdk_headers_are_checked_with_new_roots(self):
        abi = self.firmware / "abi/include/stackchan"
        abi.mkdir(parents=True)
        (abi / "base_abi.h").write_text(
            "#pragma once\n#include <stdint.h>\nstruct sc_base { uint32_t v; };\n"
        )
        derived = abi / "derived_abi.h"
        derived.write_text(
            '#pragma once\n#include "base_abi.h"\nstruct sc_derived { struct sc_base b; };\n'
        )
        core = self.firmware / "core/include/stackchan"
        core.mkdir(parents=True)
        (core / "val.hpp").write_text("#pragma once\ninline int val() { return 1; }\n")
        sdk_core = self.firmware / "sdk/core/include/stackchan"
        sdk_core.mkdir(parents=True)
        (sdk_core / "mod.hpp").write_text(
            '#pragma once\n#include "stackchan/derived_abi.h"\n#include "stackchan/val.hpp"\n'
        )
        provider = self.firmware / "sdk/providers/include/stackchan/provider.hpp"
        provider.parent.mkdir(parents=True)
        provider.write_text(
            '#pragma once\n#include "stackchan/mod.hpp"\ninline int use_mod() { return val(); }\n'
        )
        result = self.gate("--only", "tidy")
        self.assertEqual(result.returncode, 0, result.stderr)
        derived.write_text(
            '#pragma once\n#include "base_abi.h"\nint bad() { return sizeof(sizeof(int)); }\n'
        )
        bad = self.gate("--only", "tidy")
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn("bugprone-sizeof-expression", bad.stdout + bad.stderr)

    def test_host_header_prefers_main_peer_and_unified_components(self):
        host_esp = self.root / "target"
        host_esp.mkdir(parents=True)
        (self.root / "main").mkdir(parents=True)
        main_src = self.root / "main/app.cpp"
        main_src.write_text("int app_ok() { return 0; }\n")
        (self.root / "main/only_main.hpp").write_text("#pragma once\n")
        (host_esp / "mdns_socket.cpp").write_text("int mdns_socket() { return 0; }\n")
        (host_esp / "mod_platform.cpp").write_text('#include "only_main.hpp"\n')
        header = host_esp / "caption.hpp"
        header.write_text('#pragma once\n#include "only_main.hpp"\n')
        live_peer = self.root / "components/live_peer"
        live_peer.mkdir(parents=True)
        live_src = live_peer / "live.cpp"
        live_src.write_text("int live_peer_ok() { return 0; }\n")
        database = self.root / "build/quality/compile_commands.json"
        database.parent.mkdir(parents=True)
        database.write_text(
            json.dumps(
                [
                    {
                        "directory": str(self.root),
                        "file": str(main_src),
                        "arguments": [
                            "clang++",
                            "-I" + str(self.root / "main"),
                            "-c",
                            str(main_src),
                        ],
                    },
                    {
                        "directory": str(self.root),
                        "file": str(host_esp / "mdns_socket.cpp"),
                        "arguments": ["clang++", "-c", str(host_esp / "mdns_socket.cpp")],
                    },
                    {
                        "directory": str(self.root),
                        "file": str(host_esp / "mod_platform.cpp"),
                        "arguments": [
                            "clang++",
                            "-I" + str(self.root / "main"),
                            "-c",
                            str(host_esp / "mod_platform.cpp"),
                        ],
                    },
                    {
                        "directory": str(self.root),
                        "file": str(live_src),
                        "arguments": ["clang++", "-c", str(live_src)],
                    },
                ]
            )
        )
        result = self.gate("--only", "tidy")
        self.assertEqual(result.returncode, 0, result.stderr)
        live_src.write_text("int live_peer_bad() { return sizeof(sizeof(int)); }\n")
        bad = self.gate("--only", "tidy")
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn("bugprone-sizeof-expression", bad.stdout + bad.stderr)


if __name__ == "__main__":
    unittest.main()
