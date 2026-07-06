Import("env")
import os

# The LilyGo-T-RGB library ships LV_Helper.cpp which only supports LVGL 8.x
# (it raises #error on 9.x). This project targets LVGL 9 and implements its own
# display/touch glue in src/main.cpp, so LV_Helper is unused. We neutralize the
# source file to prevent it from breaking the build.
STUB = "// Neutralized by patch_lilygo.py: incompatible with LVGL 9.x\n"

libdeps_dir = env.subst("$PROJECT_LIBDEPS_DIR")
env_name = env.subst("$PIOENV")
helper = os.path.join(libdeps_dir, env_name, "LilyGo-T-RGB", "src", "LV_Helper.cpp")

if os.path.isfile(helper):
    with open(helper, "r", encoding="utf-8") as f:
        current = f.read()
    if current != STUB:
        with open(helper, "w", encoding="utf-8") as f:
            f.write(STUB)
        print("patch_lilygo.py: neutralized LV_Helper.cpp for LVGL 9.x")
