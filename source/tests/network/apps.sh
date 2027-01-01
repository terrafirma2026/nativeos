#!/bin/bash
# Run with unshare -n. All addresses belong to the private TUN pair.
set -euo pipefail
cd "$(dirname "$0")/../../services/console"
fixture_source=../../tests/network/apps.c
source ./fixture.sh -I../../dev/tiny/include
for mode in off on; do
    if [[ $mode == off ]]; then export LAB_NO_SSH=1; else unset LAB_NO_SSH; fi
    start_server
    python3 - <<'PY'
import socket
host = '192.0.2.2'
socket.setdefaulttimeout(4)
udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
def echo(data):
    udp.sendto(data, (host, 9091))
    assert udp.recvfrom(32) == (data, (host, 9091))
echo(b'hello')
with socket.create_server(('192.0.2.1', 9090)) as server:
    echo(b'connect')
    client, _ = server.accept()
    with client:
        assert client.makefile('rb').read() == b'Native'
clients = [socket.create_connection((host, 8080)) for _ in range(20)]
for client in clients:
    client.sendall(b'GET / HTTP/1.1\r\nHost: native\r\n')
echo(b'pause')
for client in reversed(clients):
    client.sendall(b'\r\n')
    with client:
        assert client.makefile('rb').read().endswith(b'\r\n\r\nNativeOS\n')
echo(b'pause')
PY
    if [[ $mode == on ]]; then client -i good lab@192.0.2.2 net | grep -q RTL8168H; fi
    kill "$srv";wait "$srv" || true;srv=
    echo "PASS TCP connect, UDP echo, 20 overlapping HTTP requests, SSH $mode"
done
