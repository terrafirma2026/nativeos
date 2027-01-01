# Sourced by build.sh after building the shared x86-64 objects.
mb=boot/x86/multiboot
common=(-DNATIVE_MULTIBOOT -ffreestanding -fno-pie -fno-stack-protector -ffunction-sections -fdata-sections)
gcc -m64 -c "$mb/entry.S" -o "$D/start64.o"
gcc "${native_flags[@]}" "${platform[@]}" "${common[@]}" \
    -c native.c -o "$D/native64.o"
ld -m elf_x86_64 -T "$mb/link.ld" -o "$D/native-x86-64.elf" --gc-sections --wrap=memcpy \
    "$D/start64.o" "$D/native64.o" "${libs[@]}" "$(gcc -print-libgcc-file-name)"

# Compile the same freestanding sources for i686. No x64 objects, SSE or EFI ABI.
ia32=("${common[@]}" -m32 -march=i686 -mno-sse -mno-sse2 -DNATIVE_PORTABLE
      -U_FORTIFY_SOURCE -Os -I. -I"$D" -fshort-wchar -Werror=implicit-function-declaration)
build_drivers i686 "$D/drivers32" "${ia32[@]}"
objects=()
for unit in "$mb"/{entry.S,irq32.S,live32.c} core/runtime.c; do
    obj="$D/i686-${unit##*/}.o"
    gcc "${ia32[@]}" -c "$unit" -o "$obj"
    objects+=("$obj")
done
ld -m elf_i386 -T "$mb/link.ld" -o "$D/native-ia-32.elf" --gc-sections \
    "${objects[@]}" "${driver_objects[@]}" "$D/radio32.o" \
    "${LIBGCC32:-$(gcc -m32 -print-libgcc-file-name)}"
