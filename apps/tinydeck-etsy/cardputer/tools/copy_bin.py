# PlatformIO post-build step: copy the app image to dist/ for installing from
# the SD card with M5Launcher (an app-only .bin, as Launcher expects).
import re
import shutil
from pathlib import Path

Import("env")  # noqa: F821  (provided by PlatformIO)


def copy_bin(source, target, env):
    project = Path(env["PROJECT_DIR"])
    m = re.search(r'#define FW_VERSION "([^"]+)"', (project / "src" / "app.h").read_text())
    version = m.group(1) if m else "dev"
    dist = project / "dist"
    dist.mkdir(exist_ok=True)
    for old in dist.glob("EtsyCardputer-*.bin"):
        old.unlink()
    out = dist / f"EtsyCardputer-{version}.bin"
    shutil.copyfile(str(target[0]), out)
    print(f"Launcher image: {out}")


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", copy_bin)  # noqa: F821
