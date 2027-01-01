# The Pi 4 has a separate menu. Do not claim unrelated U-Boot boards.
if test "${fdtfile}" = "rockchip/rk3588-orangepi-5-plus.dtb" || test "${fdtfile}" = "rk3588-orangepi-5-plus.dtb"; then
    setenv native_src "${devtype} ${devnum}:${distro_bootpart}"
    if test -z "${kernel_addr_r}"; then setenv kernel_addr_r 0x02000000; fi
    setenv native_start 'if load ${native_src} ${kernel_addr_r} /opi5plus/native.img; then booti ${kernel_addr_r} - ${fdtcontroladdr}; fi'
    setenv native_live 'setenv bootargs native.workspace=ram; run native_start'
    setenv native_install 'setenv bootargs console=tty1 console=ttyS2,1500000n8 quiet native_fw=OPI5PLUS native_mode=install; if load ${native_src} 0x02000000 /opi5plus/install.img && load ${native_src} 0x12000000 /opi5plus/board.dtb && load ${native_src} 0x13000000 /host.cpio; then booti 0x02000000 0x13000000:${filesize} 0x12000000; fi'
    if test -e ${native_src} /opi5plus/workspace.env; then
        if load ${native_src} ${kernel_addr_r} /opi5plus/workspace.env && env import -t ${kernel_addr_r} ${filesize} bootargs; then
            run native_start
        fi
    elif test ! -e ${native_src} /opi5plus/install.img; then
        echo 'NativeOS workspace selection missing.'
    elif test "${native_mode}" = "install"; then
        run native_install
    elif test "${native_mode}" = "live"; then
        run native_live
    else
        setenv native_choice
        setenv bootmenu_0 'NativeOS Live=setenv native_choice live'
        setenv bootmenu_1 'Install to drive=setenv native_choice install'
        setenv bootmenu_2
        if bootmenu 5; then
            if test "${native_choice}" = "install"; then run native_install; fi
            if test "${native_choice}" = "live"; then run native_live; fi
        else
            echo 'For Install, setenv native_mode install before booting the ISO.'
            run native_live
        fi
    fi
fi
