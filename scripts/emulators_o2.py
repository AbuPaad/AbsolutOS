"""Apply -O2 to Game Boy and PICO-8 emulator translation units on ESP32-S3."""

Import("env")

_EMULATOR_PATH_MARKERS = (
    "/src/emulation/",
    "/src/pico8/",
    "/lib/pico8vm/",
    "/lib/z8lua/",
)


def optimize_emulators(build_env, node):
    source_path = node.srcnode().get_abspath().replace("\\", "/")
    if not any(marker in source_path for marker in _EMULATOR_PATH_MARKERS):
        return node

    optimized_env = build_env.Clone()
    optimized_env.ProcessUnFlags("-Os")
    optimized_env.AppendUnique(CCFLAGS=["-O2"])
    return optimized_env.Object(node)


env.AddBuildMiddleware(optimize_emulators)
