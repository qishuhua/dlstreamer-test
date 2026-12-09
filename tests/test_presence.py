import unittest

from app.presence import PresenceTracker


FACE = [{"confidence": 0.91}]


class PresenceTrackerTests(unittest.TestCase):
    def test_requires_confirm_frames_and_emits_once_per_episode(self):
        tracker = PresenceTracker("camera-1", confirm_frames=2, rearm_absence_seconds=2, cooldown_seconds=0)
        self.assertIsNone(tracker.update(FACE, now=0))
        event = tracker.update(FACE, now=0.1)
        self.assertIsNotNone(event)
        self.assertEqual(event.face_count, 1)
        self.assertIsNone(tracker.update(FACE, now=0.2))

    def test_rearms_after_absence(self):
        tracker = PresenceTracker("camera-1", confirm_frames=1, rearm_absence_seconds=2, cooldown_seconds=0)
        self.assertIsNotNone(tracker.update(FACE, now=0))
        tracker.update([], now=1)
        tracker.update([], now=3.0)
        self.assertFalse(tracker.active)
        self.assertIsNotNone(tracker.update(FACE, now=3.1))

    def test_new_episode_waits_for_cooldown_then_alerts_if_face_remains(self):
        tracker = PresenceTracker("camera-1", confirm_frames=1, rearm_absence_seconds=1, cooldown_seconds=10)
        self.assertIsNotNone(tracker.update(FACE, now=0))
        tracker.update([], now=1)
        tracker.update([], now=2.1)
        self.assertIsNone(tracker.update(FACE, now=3))
        self.assertIsNotNone(tracker.update(FACE, now=10.1))


if __name__ == "__main__":
    unittest.main()
