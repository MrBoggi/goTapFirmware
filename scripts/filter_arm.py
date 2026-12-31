Import("env")

# ESP32-S3 is Xtensa. The LVGL ARM Helium assembly includes C headers
# before its internal architecture guard, which breaks the Xtensa assembler.
env.AddBuildMiddleware(lambda env, node: None, "*lv_blend_helium.S")
env.AddBuildMiddleware(lambda env, node: None, "*lv_blend_neon.S")
