"""Run with /usr/bin/python -B tests/integration/test_wake.py on Plasma."""

from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "dist/kde"))
from wake import Cycle


class WakeTests(unittest.TestCase):
    before = ("seat-session", 7, False, True)
    after = ("seat-session", 8, True, False)

    def setUp(self):
        self.cycle = Cycle()
        self.cycle.prepare(True, self.before, 1)

    def test_once_per_cycle(self):
        self.assertFalse(self.cycle.claim(self.before, 2))
        self.cycle.prepare(False, self.after, 20)
        self.cycle.prepare(False, self.after, 20.5)
        self.assertTrue(self.cycle.claim(self.after, 21))
        self.assertFalse(self.cycle.claim(self.after, 22))
        self.cycle.prepare(False, self.after, 23)
        self.assertFalse(self.cycle.claim(self.after, 24))

    def test_no_wake_on_manual_lock_or_monitor_restart(self):
        fresh = Cycle()
        fresh.prepare(False, self.after, 20)
        self.assertFalse(fresh.claim(self.after, 21))

    def test_cancelled_uncertain_or_changed_session(self):
        for state in (None, ("other", 8, True, False), ("seat-session", 7, True, False),
                      ("seat-session", 8, False, False), ("seat-session", 8, True, True),
                      ("seat-session", 9, True, False)):
            with self.subTest(state=state):
                cycle = Cycle()
                cycle.prepare(True, self.before, 1)
                cycle.prepare(False, state, 20)
                self.assertFalse(cycle.claim(self.after, 21))

    def test_expired(self):
        self.cycle.prepare(False, self.after, 20)
        self.assertFalse(self.cycle.claim(self.after, 26))

    def test_new_suspend_invalidates_unclaimed_wake(self):
        self.cycle.prepare(False, self.after, 20)
        self.cycle.prepare(True, ("seat-session", 8, True, True), 21)
        self.assertFalse(self.cycle.claim(self.after, 22))

    def test_recheck_before_offering(self):
        self.cycle.prepare(False, self.after, 20)
        self.assertFalse(self.cycle.claim(("seat-session", 8, False, False), 21))
        self.assertFalse(self.cycle.claim(self.after, 22))


if __name__ == "__main__":
    unittest.main()
