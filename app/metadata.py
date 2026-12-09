from __future__ import annotations

from typing import Any


def _to_float(value: Any) -> float | None:
    try:
        return float(value)
    except (TypeError, ValueError):
        return None


def _candidate_objects(payload: dict[str, Any]) -> list[dict[str, Any]]:
    """Find object arrays even when the frame is wrapped in another object."""
    candidates: list[dict[str, Any]] = []

    def visit(value: Any) -> None:
        if isinstance(value, dict):
            for key in ("objects", "detections", "results"):
                records = value.get(key)
                if isinstance(records, list):
                    candidates.extend(item for item in records if isinstance(item, dict))
            for child in value.values():
                if isinstance(child, (dict, list)):
                    visit(child)
        elif isinstance(value, list):
            for child in value:
                if isinstance(child, (dict, list)):
                    visit(child)

    visit(payload)
    return candidates or [payload]


def extract_face_detections(payload: dict[str, Any], threshold: float) -> list[dict[str, Any]]:
    """Extract face detections from gvametaconvert JSON.

    The configured model is a single-class face detector. A missing label is
    therefore accepted when the record has a confidence and a bounding box;
    an explicit non-face label is always rejected.
    """
    found: list[dict[str, Any]] = []
    candidates = _candidate_objects(payload)

    for item in candidates:
        detection = item.get("detection") if isinstance(item.get("detection"), dict) else item
        label = detection.get("label", item.get("label", item.get("class_name")))
        if label is not None and str(label).strip().lower() not in {"face", "faces"}:
            continue

        confidence = _to_float(
            detection.get("confidence", item.get("confidence", item.get("score")))
        )
        if confidence is None or confidence < threshold:
            continue

        bbox = detection.get(
            "bounding_box",
            detection.get("bbox", item.get("bounding_box", item.get("bbox"))),
        )
        has_box = isinstance(bbox, dict) or any(
            key in detection or key in item
            for key in ("x_min", "x", "left")
        )
        if not has_box:
            has_box = isinstance(detection.get("region", detection.get("box")), dict)
        if not has_box:
            continue

        found.append({"label": "face", "confidence": confidence, "bounding_box": bbox})

    return found
