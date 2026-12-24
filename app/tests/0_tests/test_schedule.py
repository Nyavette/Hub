import contextlib
import io
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import main as schedule


class Schedule(unittest.TestCase):
    def test_incomplete(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        folder = root / "0_tests"
        folder.mkdir()
        xml = root / "result.xml"
        xml.write_text('<testsuite><testcase name="a" status="run"><system-out>PASS a</system-out>'
                       '</testcase><testcase name="b" status="notrun"><skipped/></testcase></testsuite>')
        with patch.dict(schedule.os.environ, TEST_RUN_DIR=str(folder)), \
             patch.object(schedule, "run_python", return_value=[]), \
             contextlib.redirect_stdout(io.StringIO()):
            partial = schedule.completed_cases(xml, 0)
            self.assertIn("a", partial)
            self.assertNotIn("b", partial)
            for completed in ([], ["a"], ["a", "a"], partial):
                with patch.object(schedule, "run_native", return_value=completed):
                    self.assertFalse(schedule.run_suite(folder, ["a", "b"]))
            with patch.object(schedule, "run_native", return_value=["a", "b"]):
                self.assertTrue(schedule.run_suite(folder, ["a", "b"]))
            with patch.object(schedule, "run_native", return_value=[]):
                self.assertFalse(schedule.run_suite(folder, []))
