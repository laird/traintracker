# PlatformIO post-build step: merge bootloader, partition table, boot_app0 and
# the app into one image, flashed at address 0:
#
#   .pio/build/<env>/traintracker-<env>.bin
#
# That single file is what a release ships per board; install it with
#   esptool.py write_flash 0x0 traintracker-<env>.bin
# or any browser-based ESP flasher.
Import("env")  # noqa: F821  (provided by PlatformIO/SCons)


def merge(source, target, env):
    build = env.subst("$BUILD_DIR")
    out = f"{build}/traintracker-{env.subst('$PIOENV')}.bin"
    images = [(off, env.subst(path)) for off, path in env.get("FLASH_EXTRA_IMAGES", [])]
    images.append((env.subst("$ESP32_APP_OFFSET"), f"{build}/{env.subst('$PROGNAME')}.bin"))
    args = " ".join(f"{off} {path}" for off, path in images)
    cmd = (f'"$PYTHONEXE" "$OBJCOPY" --chip {env.subst("$BOARD_MCU")} merge_bin -o "{out}" '
           f'--flash_mode {env.subst("${__get_board_flash_mode(__env__)}")} '
           f'--flash_size {env.BoardConfig().get("upload.flash_size", "4MB")} {args}')
    env.Execute(env.VerboseAction(cmd, f"Merging into {out}"))


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", merge)  # noqa: F821
