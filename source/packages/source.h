// One signed feed for Store, the native HTTPS client and the UEFI installer.
#ifndef NATIVE_STORE_SOURCE_H
#define NATIVE_STORE_SOURCE_H
enum { STORE_LIMIT=6656 }; // Maximum signed catalogue, including payloads.
#define NATIVE_STORE_OWNER "terrafirma2026"
#define NATIVE_STORE_PROJECT "nativeos"
#define NATIVE_STORE_REPO NATIVE_STORE_OWNER "/" NATIVE_STORE_PROJECT
#define NATIVE_STORE_HOST NATIVE_STORE_OWNER ".github.io"
#define NATIVE_STORE_PATH "/" NATIVE_STORE_PROJECT "/catalog/native.cat"
#endif
