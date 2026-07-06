Import("env")
import os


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
