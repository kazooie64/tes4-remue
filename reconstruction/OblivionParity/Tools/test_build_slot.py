"""Exercise the Windows build policy with a stub batch file. No Unreal invocation."""
import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

import build_slot as slot


class BuildSlotTests(unittest.TestCase):
    def setUp(self):
        stack = self.enterContext(contextlib.ExitStack())
        base = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        self.project = base / "project"
        self.output = base / "output"
        engine = base / "installed engine"
        build = engine / "Build"
        (build / "BatchFiles").mkdir(parents=True)
        (build / "InstalledBuild.txt").touch()
        (build / "Build.version").write_text('{"MajorVersion":5,"MinorVersion":9}')
        stub = base / "record_args.py"
        stub.write_text("import json,sys\nprint(json.dumps(sys.argv[1:]))\n")
        (build / "BatchFiles/RunUAT.bat").write_text(f'@echo off\n"{sys.executable}" "{stub}" %*\n')
        (self.project / "Tools").mkdir(parents=True)
        for key, value in {"SLOT": self.project, "OUTPUT": self.output, "ENGINE": engine,
                           "__file__": str(self.project / "Tools/build_slot.py")}.items():
            stack.enter_context(patch.object(slot, key, value))
        self.disk = stack.enter_context(patch.object(slot.shutil, "disk_usage"))
        self.disk.return_value.free = slot.RESERVE + slot.BUILD_ALLOWANCE
        self.active = stack.enter_context(patch.object(slot, "other_build_active", return_value=False))
        stack.enter_context(contextlib.redirect_stdout(io.StringIO()))

    def test_threshold_and_retention(self):
        self.disk.return_value.free -= 1
        self.assertEqual(slot.run("Shipping"), 2)
        self.assertFalse(self.output.exists())
        self.disk.return_value.free += 1
        self.assertFalse(slot.report()["blocked"])
        with patch.object(slot, "OUTPUT_BUDGET", slot.BUILD_ALLOWANCE - 1):
            self.assertEqual(slot.run("Development"), 2)
        self.assertFalse(self.output.exists())

    def test_read_only_report_and_busy_slot(self):
        self.assertEqual(slot.run("Development", report_only=True), 0)
        self.active.return_value = True
        self.assertEqual(slot.run("Development"), 2)
        self.assertFalse(self.output.exists())
        with slot.build_lock(), self.assertRaisesRegex(ValueError, "owns the slot"):
            slot.run("Development")

    def test_paths_are_bounded(self):
        with self.assertRaisesRegex(ValueError, "archive"):
            slot.run("Shipping", archive_dir=str(self.project.parent / "new-output"))
        with self.assertRaisesRegex(ValueError, "per-configuration log"):
            slot.run("Shipping", log_name="../other.log")
        with patch.object(slot, "SLOT", self.project.parent), self.assertRaisesRegex(ValueError, "fixed slot"):
            slot.run("Shipping")
        self.assertFalse(self.output.exists())

    def test_stub_build_reuses_output(self):
        for i in range(2):
            self.assertEqual(slot.run("Shipping"), 0)
        args = json.loads((self.output / "Shipping/package.log").read_text())
        self.assertIn(f"-project={self.project / 'OblivionParity.uproject'}", args)
        self.assertIn("-clientconfig=Shipping", args)
        self.assertIn("-ubtargs=-NoUBA -MaxParallelActions=2", args)
        self.assertIn(f"-archivedirectory={self.output / 'Shipping'}", args)
        self.assertEqual(list(self.output.iterdir()), [self.output / "Shipping"])
        self.assertEqual(slot.report()["managed_bytes"], (self.output / "Shipping/package.log").stat().st_size)


if __name__ == "__main__":
    unittest.main()
