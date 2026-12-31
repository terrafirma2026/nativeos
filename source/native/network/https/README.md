# Store downloads

With Ethernet online, open Store and press **U**. A download checks one [catalogue on the 2026 Pages site](https://terrafirma2026.github.io/nativeos/catalog/native.cat). It never follows a redirect or accepts a user-supplied URL. The Store validates the catalogue and saves it for offline use. A separate **Install** or **Update** action activates each item.

## Working without SSH

The Ethernet lease supplies a subnet mask, gateway and DNS address. The outbound [next hop](../web_route.h) is independent of both SSH return paths. Only solicited ARP replies populate that hop. For routed traffic the incoming link address may differ from the outgoing neighbor. The receiver matches local and remote IP addresses, protocol and ports before passing the packet to lwIP.

The [client](transfer.h) owns one DNS lookup and one outbound TCP connection. The Store never opens a listener. Each foreground turn advances one phase or lends a single record buffer to the socket. The existing timer, transport and device paths drive progress. The transfer has an 18-second deadline. TLS operations within a turn can still consume CPU time. There is no hard latency guarantee.

The [TLS adapter](client.c) uses [BearSSL](https://www.bearssl.org/api1.html) with TLS 1.2, ephemeral ECDH and authenticated encryption. It validates the fixed hostname and certificate dates against the system clock. The build checks the fingerprints of [ISRG Root X1 and X2](https://letsencrypt.org/certificates/) in the distribution's CA bundle. A change to an unrelated certificate chain requires a reviewed trust update. The session uses RDSEED and ChaCha20 for entropy. A missing seed source prevents a session from starting.

The [HTTP parser](response.h) accepts a bounded HTTP/1.1 200 response with one Content-Length and an unencoded body. The desktop task calls the same [signed import routine](../../packages/store.h) used by the USB path. The response cannot select a file path or run code. Download failure preserves the prior catalogue. Catalogue trust and the separate executable allowlist are described in the [Store guide](../../packages/README.md).

## Testing

Run from `source/native`. The ordinary `bash check.sh` suite uses synthetic packets and checks accepted and rejected headers without opening a network connection.

The following additional test makes a real request. It requires libslirp development files and pkg-config on Linux. It uses the production DNS, TCP and TLS client with a user-mode Ethernet gateway. The remote catalogue must already match the checkout.

```sh
bash build.sh
bash network/https/check-live.sh
```

The build uses the [Ubuntu source package](https://archive.ubuntu.com/ubuntu/pool/universe/b/bearssl/) for BearSSL 0.6+dfsg.1. The compiler verifies the source archive digest and builds a freestanding static library. See [BearSSL-LICENSE.txt](BearSSL-LICENSE.txt).
