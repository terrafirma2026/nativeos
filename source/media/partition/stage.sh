# Inputs from the host builder: here, fs, system. Both hosts use the same files.
mkdir -p "$fs/install" "$fs/mnt"
cp "$here"/../partition/{install,resize,release}.py "$fs/install/"
cp -r "$system" "$fs/"
# RFC 8410 SubjectPublicKeyInfo, shared by both installer hosts.
python3 - "$here/../../packages/release.h" "$fs/install/root.der" <<'PYKEY'
from pathlib import Path
import sys,re
key=bytes(int(x,16) for x in re.findall(r'0x[0-9a-fA-F]{2}',Path(sys.argv[1]).read_text()))
assert len(key)==32
Path(sys.argv[2]).write_bytes(bytes.fromhex("302a300506032b6570032100")+key)
PYKEY
