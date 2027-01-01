setenv src "${bus} ${unit}:2"
setenv bootmenu_0 'NativeOS Live=run live'
setenv bootmenu_1 'Debug=run debug'
setenv bootmenu_2 'Install=run install'
setenv live 'setenv bootargs native.workspace=ram; if fatload ${src} 0x80000 kernel8.img; then usb stop; booti 0x80000 - ${fdt_addr}; fi'
setenv debug 'setenv mode debug; run linuxhost'
setenv install 'setenv mode install; run linuxhost'
setenv linuxhost 'setenv bootargs console=tty1 console=ttyAMA0,115200 quiet native_fw=PI4 native_mode=${mode}; if fatload ${src} 0x00200000 host.img && fatload ${src} 0x09000000 host.cpio; then booti 0x00200000 0x09000000:${filesize} ${fdt_addr}; fi'
bootmenu 5
