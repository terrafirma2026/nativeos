# Shared by the single and dual session tests in isolated network namespaces.
tmp=$(mktemp -d)
trap 'if [ -n "${srv:-}" ]; then kill "$srv" 2>/dev/null || true; fi; rm -rf -- "$tmp"' EXIT
(cd ../.. && bash version.sh "$tmp")
bash ../../filesystem/ntfs/build.sh "$tmp/nt.o"
bash ../../network/build.sh "$tmp"
gcc -Wl,--gc-sections -I"$tmp" -Wall -O2 "$@" "${fixture_source:-tun.c}" ../../boot/x86/stack.S "$tmp/nt.o" ../../filesystem/workspace.c ../../filesystem/fatfs/ff.c "$tmp/libnetwork.a" -o "$tmp/server"
cd "$tmp"
for key in host good other; do ssh-keygen -q -t ed25519 -f "$key" -N ''; done
python3 - <<'PY'
import base64, pathlib
def get(s):
 n=int.from_bytes(s[:4],'big');return s[4:4+n],s[4+n:]
k=base64.b64decode(b''.join(open("host","rb").readlines()[1:-1]))
assert k.startswith(b'openssh-key-v1\0')
k=k[15:]
for _ in range(3): _,k=get(k)
_,k=get(k[4:]);v,_=get(k)
v=v[8:]
for _ in range(2): _,v=get(v)
raw,_=get(v)
user=base64.b64decode(open("good.pub").read().split()[1])[-32:]
assert len(raw)==64 and len(user)==32
pathlib.Path("keys").write_bytes(raw[:32]+user)
PY
echo "[192.0.2.2]:2222 $(cat host.pub)" > hosts

start_server(){
  ./server < keys &
  srv=$!
  for i in $(seq 1 40);do test -d /sys/class/net/labtun && break; sleep .05;done
  ip addr add 192.0.2.1/24 dev labtun
  ip link set labtun up
}
client(){
 timeout 10 ssh -F /dev/null -T -o BatchMode=yes -o IdentitiesOnly=yes -o StrictHostKeyChecking=yes -o GlobalKnownHostsFile=/dev/null -o UserKnownHostsFile=hosts -p 2222 "$@"
}
check_console(){
  local pair id user i
  for pair in 'other lab' 'good wrong';do
   read -r id user <<< "$pair"
   if client -i "$id" "$user@192.0.2.2" status 2>err;then echo "unexpected access";exit 1;fi
   grep -i 'Permission denied' err
  done
  printf 'help\nnet\nidentify\nclear\nexit\n' | client -i good lab@192.0.2.2 > out
  cat out
  grep -q 'Goodbye' out
  if client -i good lab@192.0.2.2 invalid; then exit 1; else test "$?" = 127;fi
  for i in {1..5};do client -i good lab@192.0.2.2 net | grep -q 'RTL8168H';done
}
