# Sourced once per target. Header-only controllers share the desktop's flags.
# Each separate translation unit gets the same ABI and a private object path.
build_drivers(){
    local target=$1 out=$2 unit
    shift 2
    mkdir -p "$out"
    driver_objects=()
    for unit in drivers/usb/device/registry drivers/network/wifi/quz/transport filesystem/fatfs/ff filesystem/workspace; do
        local obj="$out/${unit##*/}.o"
        local extra=()
        if [[ $unit == */transport ]]; then extra=(-Wall -Wextra -Werror); fi
        gcc "$@" -std=gnu11 -fno-stack-protector -ffunction-sections -fvisibility=hidden \
            "${extra[@]}" -c "$unit.c" -o "$obj"
        driver_objects+=("$obj")
    done
    bash filesystem/ntfs/build.sh "$out/nt.o" "$target"
    driver_objects+=("$out/nt.o")
}
