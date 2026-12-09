import unittest

from app.feishu import generate_sign


class FeishuSignatureTests(unittest.TestCase):
    def test_official_custom_bot_signature_vector(self):
        self.assertEqual(
            generate_sign("1599360473", "demo"),
            "l1N0gAcBjdwBvGm1xMjOF0XSyaLRpR7tuO5dHfhAYc8=",
        )


if __name__ == "__main__":
    unittest.main()
