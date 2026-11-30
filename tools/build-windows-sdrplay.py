#!/usr/bin/env python3
"""Build the optional Windows SoapySDRPlay3 module using the SDRplay API 3.15 SDK."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
REVISION = "48bd8b41072534018de1d74deb3dea5874d9e0e0"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("source", type=Path, help="SoapySDRPlay3 checkout at " + REVISION)
parser.add_argument("--api-include", type=Path, default=Path("/usr/local/include"))
parser.add_argument("--sdk", type=Path, default=ROOT / "build/windows-sdk/ucrt64")
args = parser.parse_args()
source, sdk = args.source.resolve(), args.sdk.resolve()
if subprocess.check_output(["git", "-C", source, "rev-parse", "HEAD"], text=True).strip() != REVISION:
    parser.error("Use SoapySDRPlay3 revision " + REVISION)
header = (args.api_include / "sdrplay_api.h").read_text()
if not re.search(r"#define\s+SDRPLAY_API_VERSION\s+\(float\)\(3\.15\)", header):
    parser.error("Expected the SDRplay 3.15 API headers")
# The x64 C API uses undecorated exports. Only the import library is needed
# for cross-linking. The Windows installer supplies the actual DLL at runtime.
exports = re.findall(r"^\s*_SDRPLAY_DLL_QUALIFIER\s+[\w *]+?\s+(sdrplay_api_\w+)\(", header, re.M)
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    definition = work / "api.def"
    definition.write_text("LIBRARY sdrplay_api.dll\nEXPORTS\n" + "\n".join(exports) + "\n")
    library = work / "libapi.a"
    subprocess.run(["x86_64-w64-mingw32-dlltool", "-d", definition, "-l", library], check=True)
    module = work / "sdrPlaySupport.dll"
    subprocess.run(["x86_64-w64-mingw32-g++", "-shared", "-mcrtdll=ucrt", "-O2",
                    "-std=c++11", "-DRF_GAIN_IN_MENU=1", "-DNOMINMAX",
                    "-I" + str(args.api_include.resolve()), "-I" + str(sdk / "include"),
                    *[source / f for f in ("Registration.cpp", "Settings.cpp", "Streaming.cpp", "sdrplay_api.cpp")],
                    library, str(sdk / "lib/libSoapySDR.dll.a"), "-o", module], check=True)
    dest = sdk / "lib/SoapySDR/sdrplay"
    dest.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source / "LICENSE.txt", dest / "LICENSE.txt")
    shutil.copy2(module, dest / module.name)
