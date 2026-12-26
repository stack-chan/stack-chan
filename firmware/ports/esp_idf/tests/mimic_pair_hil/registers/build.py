"""Build the read-only M5Base register probe or run its real SCS protocol tests."""

import argparse
import shutil
import subprocess
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work", required=True, type=Path)
    parser.add_argument("--native", action="store_true")
    args = parser.parse_args()
    work = args.work.resolve()
    if ROOT == work or ROOT in work.parents:
        raise ValueError("Use a fresh build directory outside the firmware checkout")
    work.mkdir(parents=True, exist_ok=False)
    components = ROOT / "components"
    scs = components / "scs_servo"
    if args.native:
        stub = scs / "tests/idf_stub"
        binary = work / "registers-test"
        subprocess.run(
            [
                "c++",
                "-std=c++20",
                "-Wall",
                "-Wextra",
                "-I",
                stub,
                "-I",
                scs / "include",
                "-I",
                ROOT / ".expected/include",
                HERE / "native_test.cpp",
                stub / "fake_uart.cpp",
                scs / "scs_bus.cpp",
                "-o",
                binary,
            ],
            check=True,
        )
        subprocess.run([binary], check=True)
        return
    main_dir = work / "main"
    main_dir.mkdir()
    for name in ("app_main.cpp", "neck_registers.hpp"):
        shutil.copyfile(HERE / name, main_dir / name)
    for name in ("sdkconfig.defaults", "partitions.csv"):
        shutil.copyfile(ROOT / name, work / name)
    (work / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.22)\nset(IDF_TARGET esp32s3)\nset(COMPONENTS main)\n"
        f'set(port "{ROOT.as_posix()}")\n'
        'set(base "${port}/components")\n'
        'set(EXTRA_COMPONENT_DIRS "${port}/LovyanHAL" "${base}/tl_expected" "${base}/board" "${base}/scs_servo")\n'
        "include($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(stackchan-neck-read)\n"
    )
    (main_dir / "CMakeLists.txt").write_text(
        'idf_component_register(SRCS "app_main.cpp" INCLUDE_DIRS "." REQUIRES board scs_servo)\n'
    )
    subprocess.run(["idf.py", "reconfigure"], cwd=work, check=True)
    subprocess.run(["cmake", "--build", work / "build", "--target", "app"], check=True)
    print(work / "build/stackchan-neck-read.bin")


if __name__ == "__main__":
    main()
