import unittest

from app.metadata import extract_face_detections


class MetadataParserTests(unittest.TestCase):
    def test_parses_current_objects_schema(self):
        payload = {
            "objects": [
                {
                    "label": "face",
                    "confidence": 0.93,
                    "bounding_box": {"x_min": 10, "y_min": 20, "x_max": 80, "y_max": 100},
                },
                {
                    "label": "face",
                    "confidence": 0.42,
                    "bounding_box": {"x_min": 1, "y_min": 2, "x_max": 3, "y_max": 4},
                },
            ]
        }
        result = extract_face_detections(payload, 0.60)
        self.assertEqual(len(result), 1)
        self.assertAlmostEqual(result[0]["confidence"], 0.93)

    def test_parses_nested_legacy_detection(self):
        payload = {
            "frame": {
                "objects": [
                    {
                        "detection": {
                            "label": "face",
                            "confidence": 0.88,
                            "bounding_box": {"x": 0.1, "y": 0.2, "width": 0.3, "height": 0.4},
                        }
                    }
                ]
            }
        }
        result = extract_face_detections(payload, 0.5)
        self.assertEqual(len(result), 1)
        self.assertAlmostEqual(result[0]["confidence"], 0.88)

    def test_parses_gst_analytics_streams_schema(self):
        payload = {
            "streams": [
                {
                    "stream_id": 0,
                    "objects": [
                        {
                            "id": 1,
                            "detection": {
                                "label_id": 1,
                                "confidence": 0.97,
                                "bounding_box": {"x": 0.1, "y": 0.2, "w": 0.3, "h": 0.4},
                            },
                        }
                    ],
                }
            ]
        }
        result = extract_face_detections(payload, 0.6)
        self.assertEqual(len(result), 1)
        self.assertAlmostEqual(result[0]["confidence"], 0.97)

    def test_rejects_non_face_label(self):
        payload = {
            "objects": [
                {"label": "person", "confidence": 0.99, "bbox": {"x": 1, "y": 2}}
            ]
        }
        self.assertEqual(extract_face_detections(payload, 0.5), [])

    def test_accepts_single_class_detection_without_label(self):
        payload = {
            "objects": [
                {"confidence": 0.91, "bbox": {"x": 1, "y": 2, "w": 3, "h": 4}}
            ]
        }
        self.assertEqual(len(extract_face_detections(payload, 0.5)), 1)


if __name__ == "__main__":
    unittest.main()
