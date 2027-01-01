"""Remap local user/project paths out of __FILE__ and debug info in release binaries."""
from pathlib import Path

Import("env")  # noqa: F821  (provided by PlatformIO/SCons)

project_dir = str(Path(env.subst("$PROJECT_DIR")).resolve())
home_dir = str(Path.home().resolve())

flags = [
    f"-ffile-prefix-map={project_dir}=/xtype",
    f"-ffile-prefix-map={home_dir}=/home",
]
env.Append(CCFLAGS=flags)
