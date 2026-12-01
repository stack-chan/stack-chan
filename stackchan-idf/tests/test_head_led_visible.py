import tempfile
import unittest
from pathlib import Path

from PIL import Image
from head_led_visible import check


class VisibleLightTest(unittest.TestCase):
    def test_sequence_and_faults(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            box = (3, 2, 7, 6)

            def save(name, rgb):
                frame = Image.new("RGB", (10, 8), "white")
                frame.paste(rgb, box)
                frame.save(directory / f"{name}.png")

            for name, rgb in dict(baseline=(12, 15, 10), red=(150, 25, 20),
                                  green=(20, 150, 20), blue=(20, 25, 150),
                                  off=(14, 13, 12)).items():
                save(name, rgb)
            self.assertTrue(check(directory, box))
            self.assertFalse(check(directory, (0, 0, 2, 2)))
            for wrong in [(150, 20, 20), (150, 150, 150), (12, 15, 10)]:
                save("blue", wrong)
                self.assertFalse(check(directory, box))
            save("blue", (20, 25, 150))
            save("off", (150, 20, 20))
            self.assertFalse(check(directory, box))


if __name__ == "__main__":
    unittest.main()
