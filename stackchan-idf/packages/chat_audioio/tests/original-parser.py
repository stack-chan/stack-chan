"""Compare the C++ worker's published byte counts to the original SDK parser."""

import argparse
import subprocess
import tempfile
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("original", type=Path, help="Moddable SDK JSONBase64Parser.c")
parser.add_argument("fixture", type=Path, help="built chat_audioio_stream executable")
args = parser.parse_args()
text = args.original.read_text()
start = text.index("static void JSONBase64ParserEndBase64(")
end = text.index("\n}\n", start) + 2
source = r"""
#include <stdint.h>
#include <stdio.h>
typedef void xsMachine;
typedef unsigned char txU1;
typedef struct { unsigned dataStart,dataStop,dataLength,dataStep,dataMinimum; } State;
typedef State* JSONBase64Parser;
static unsigned report;
#define xsCall2(target, name, start, count) (report+=(count))
#define xsInteger(value) (value)
"""
main = r"""
static void step(State* state,unsigned bytes,unsigned last) {
    state->dataStop+=bytes;report=0;JSONBase64ParserEndBase64(0,state,last);
}
int main() {
    State s={0,0,32768,2,12000};
    step(&s,11997,0);if(report)return 1;
    step(&s,3,0);printf("%u\n",report);
    step(&s,4,1);printf("%u\n",report);
    step(&s,6,1);printf("%u\n",report);
    State d={0,0,32768,2,8000};
    step(&d,7998,0);if(report)return 1;
    step(&d,2,0);printf("%u\n",report);
    step(&d,4,1);printf("%u\n",report);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    src = root / "oracle.c"
    exe = root / "oracle"
    src.write_text(source + text[start:end] + main)
    subprocess.run(["cc", "-std=c11", str(src), "-o", str(exe)], check=True)
    expected = subprocess.check_output([str(exe)])
    actual = subprocess.check_output([str(args.fixture.resolve()), "--report"])
    assert expected.splitlines() == actual.splitlines(), (expected, actual)
    print("Matched original parser publication sizes", *expected.decode().splitlines())
