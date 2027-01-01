# The Pi 4 has a separate menu. Do not claim unrelated U-Boot boards.
if test "${fdtfile}" = "rockchip/rk3588-orangepi-5-plus.dtb" || test "${fdtfile}" = "rk3588-orangepi-5-plus.dtb"; then
    if test -n "${fdtcontroladdr}" && load ${devtype} ${devnum}:${distro_bootpart} 0x02000000 /opi5plus/native.img; then
        booti 0x02000000 - ${fdtcontroladdr}
    fi
fi
