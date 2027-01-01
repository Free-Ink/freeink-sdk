# PlatformIO extra script (BoardConfig/library.json "build.extraScript").
#
# Puts every board's include directory on the include path, so a board-only
# header is included by its bare name (#include <PaperMonoBoard.h>) from any
# library that depends on BoardConfig. PlatformIO passes include directories a
# library adds here on to its dependents. A new board directory needs no change.
# Host tests get the same list from test/host/include_flags.py, and ESP-IDF builds
# from the root CMakeLists.txt.
import glob
import os

Import("env", "pio_lib_builder")  # noqa: F821 (SCons)

env.Append(  # noqa: F821
    CPPPATH=sorted(glob.glob(os.path.join(pio_lib_builder.path, "boards", "*", "*", "include")))
)
