# Pre-build step (platformio.ini extra_scripts): stage data/ into data_build/ before every
# firmware build, so the pages the OtaUpdates library embeds are always current.
Import("env")

import os
import sys

sys.path.insert(0, os.path.join(env.subst("$PROJECT_DIR"), "tools"))
import build_spiffs  # noqa: E402

if build_spiffs.main() != 0:
    env.Exit(1)
