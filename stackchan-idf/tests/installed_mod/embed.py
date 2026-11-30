"""Expose IDF EMBED_FILES symbols to desktop C compilers."""
from pathlib import Path
import sys

with Path(sys.argv[1]).open("w") as output:
    for arg in sys.argv[2:]:
        source=Path(arg)
        name=source.name.replace(".", "_")
        output.write(f"const unsigned char _binary_{name}_start[] = {{\n")
        data=source.read_bytes()
        for i in range(0,len(data),32):
            output.write(",".join(str(b) for b in data[i:i+32])+",\n")
        output.write("};\n")
