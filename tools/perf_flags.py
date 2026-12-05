"""Compile LVGL's rendering hot paths with -O2 instead of the framework's -Os.

The whole firmware at -O2 would not fit the 1.9 MB OTA slot, but the software renderer
(draw/sw blend + fill, masks for radius/arcs, font glyph decode, area/colour helpers and the
refresh loop) is a small slice of the image and dominates the time spent per frame.
GCC honours the last -O flag, so appending -O2 overrides -Os for just these files.
"""
Import("env")  # noqa: F821

HOT = (
    "/lvgl/src/draw/",
    "/lvgl/src/font/",
    "/lvgl/src/core/lv_refr.c",
    "/lvgl/src/core/lv_obj_draw.c",
    "/lvgl/src/misc/lv_area.c",
    "/lvgl/src/misc/lv_color.c",
    "/lvgl/src/misc/lv_txt.c",
    "/lvgl/src/misc/lv_math.c",
    "/lvgl/src/misc/lv_mem.c",
)


def hot_o2(env, node):
    path = node.srcnode().get_abspath().replace("\\", "/")
    if any(h in path for h in HOT):
        return env.Object(node, CCFLAGS=env["CCFLAGS"] + ["-O2"])
    return node


env.AddBuildMiddleware(hot_o2)  # noqa: F821
