# Called from the media builders inside the Alpine tree.
for mod in "${mods[@]}"; do
    modprobe -d "$base" -S "$k" --show-depends "$mod"
done | awk '$1=="insmod"{print $2}' | sort -u >"$tmp/modules"
while read -r f; do cp --parents "${f#"$base"/}" "$fs/"; done <"$tmp/modules"
cp --parents lib/modules/"$k"/modules.{builtin,builtin.modinfo,order} "$fs/"
# Compress modules together with the rest of the initramfs.
find "$fs/lib/modules" -name '*.ko.gz' -exec gzip -d {} +
# Generate dependency paths after decompression.
if [[ -e lib/ld-musl-aarch64.so.1 ]]; then
    depmod -b "$fs" "$k"
else
    lib/ld-musl-*.so.1 --library-path lib:usr/lib sbin/depmod -b "$fs" "$k"
fi
test -s "$fs/lib/modules/$k/modules.dep"
modprobe -d "$fs" -S "$k" --show-depends evdev >/dev/null
