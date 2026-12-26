import tempfile
import unittest
from pathlib import Path

from head_led_visible import check
from PIL import Image


class VisibleLightTest(unittest.TestCase):
    box = (3, 2, 7, 6)
    ref = (8, 2, 12, 6)
    colors = dict(
        baseline=(12, 15, 10),
        red=(150, 25, 20),
        green=(20, 150, 20),
        blue=(20, 25, 150),
        off=(14, 13, 12),
    )

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.directory = Path(tmp.name)
        for name, color in self.colors.items():
            self.save(name, color)

    def save(self, name, color):
        frame = Image.new("RGB", (14, 8), (40, 40, 40))
        frame.paste((180, 180, 180), (9, 3, 11, 5))
        frame.paste(color, self.box)
        frame.save(self.directory / f"{name}.png")

    def passes(self):
        return check(self.directory, self.box, self.ref)

    def test_sequence_and_faults(self):
        self.assertTrue(self.passes())
        self.assertFalse(check(self.directory, (0, 0, 2, 2), self.ref))
        for wrong in [(150, 20, 20), (150, 150, 150), (12, 15, 10)]:
            self.save("blue", wrong)
            self.assertFalse(self.passes())
        self.save("blue", self.colors["blue"])
        self.save("off", (150, 20, 20))
        self.assertFalse(self.passes())

    def test_red_cast(self):
        for name, rgb in dict(
            baseline=(170, 15, 15),
            off=(170, 15, 15),
            red=(230, 15, 15),
            green=(170, 65, 15),
            blue=(170, 15, 65),
        ).items():
            self.save(name, rgb)
        self.assertFalse(self.passes())

    def test_absolute_color_even_with_dark_baseline(self):
        self.save("baseline", (45, 0, 0))
        self.save("off", (45, 0, 0))
        self.save("green", (46, 45, 0))
        self.assertFalse(self.passes())

    def test_uniform_frames_without_led(self):
        for name, rgb in self.colors.items():
            color = (20, 20, 20) if name in ("baseline", "off") else rgb
            Image.new("RGB", (14, 8), color).save(self.directory / f"{name}.png")
        self.assertFalse(self.passes())

    def test_lighting_change(self):
        path = self.directory / "green.png"
        with Image.open(path) as frame:
            brighter = frame.point(lambda v: min(255, v + 20))
        brighter.save(path)
        self.assertFalse(self.passes())

    def test_camera_shift(self):
        path = self.directory / "blue.png"
        with Image.open(path) as frame:
            shifted = Image.new("RGB", frame.size)
            shifted.paste(frame, (1, 0))
        shifted.save(path)
        self.assertFalse(self.passes())


if __name__ == "__main__":
    unittest.main()
