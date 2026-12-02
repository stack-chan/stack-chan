"""Import the four frames of the original USB task indicator."""

import io
import subprocess
from pathlib import Path

from PIL import Image

directory = Path(__file__).resolve().parents[1]
source = "c8fc50f1:firmware/host/modules/ui/assets/images/indicator.png"
png = subprocess.check_output(["git", "show", source], cwd=directory)
alpha = Image.open(io.BytesIO(png)).convert("RGBA").getchannel("A")
if alpha.size != (64, 16):
    raise ValueError("Expected four 16 by 16 indicator frames")
(directory / "task_indicator.bin").write_bytes(alpha.tobytes())
