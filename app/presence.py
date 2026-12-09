from __future__ import annotations

import time
from dataclasses import dataclass
from datetime import datetime, timezone
from typing import Any


@dataclass(frozen=True)
class PresenceEvent:
    source_name: str
    face_count: int
    max_confidence: float
    detected_at: str


class PresenceTracker:
    """Convert per-frame detections into one event per appearance episode."""

    def __init__(
        self,
        source_name: str,
        confirm_frames: int = 2,
        rearm_absence_seconds: float = 3.0,
        cooldown_seconds: float = 30.0,
    ) -> None:
        self.source_name = source_name
        self.confirm_frames = max(1, confirm_frames)
        self.rearm_absence_seconds = max(0.0, rearm_absence_seconds)
        self.cooldown_seconds = max(0.0, cooldown_seconds)
        self._present_streak = 0
        self._active = False
        self._episode_alerted = False
        self._absent_since: float | None = None
        self._last_alert_at: float | None = None

    @property
    def active(self) -> bool:
        return self._active

    def update(
        self,
        detections: list[dict[str, Any]],
        now: float | None = None,
    ) -> PresenceEvent | None:
        now = time.monotonic() if now is None else now

        if detections:
            self._present_streak += 1
            self._absent_since = None
            if not self._active and self._present_streak >= self.confirm_frames:
                self._active = True
                self._episode_alerted = False

            if not self._active or self._episode_alerted:
                return None
            if (
                self._last_alert_at is not None
                and now - self._last_alert_at < self.cooldown_seconds
            ):
                # Keep this episode pending. If the face remains present after
                # the cooldown expires, the next frame will trigger the alert.
                return None

            self._episode_alerted = True
            self._last_alert_at = now
            max_confidence = max(float(item["confidence"]) for item in detections)
            return PresenceEvent(
                source_name=self.source_name,
                face_count=len(detections),
                max_confidence=max_confidence,
                detected_at=datetime.now(timezone.utc).isoformat(timespec="seconds"),
            )

        self._present_streak = 0
        if self._active:
            if self._absent_since is None:
                self._absent_since = now
            elif now - self._absent_since >= self.rearm_absence_seconds:
                self._active = False
                self._episode_alerted = False
                self._absent_since = None
        return None
