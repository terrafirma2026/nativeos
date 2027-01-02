// External controller protocol v1. All fields are octets. A link frame is
// {operation, USB address, transaction, body bytes} and exactly that body.
#pragma once
enum { XU_HELLO=1, XU_CONNECT, XU_DISCONNECT, XU_TRANSFER, XU_CANCEL, XU_HALT,
       XU_SETUP, XU_REPLY, XU_STALL, XU_ALT,
       XU_ACK=128, XU_ERROR=255, XU_VERSION=1, XU_PACKET=64, XU_FRAME=112 };
enum { XU_OP, XU_EP, XU_ID, XU_LEN, XU_BODY };
enum { XU_CAP_CONTROL=1, XU_CAP_ALT=2 };
static inline int xu_valid(const unsigned char *p,unsigned n){
    return n>=XU_BODY&&n<=XU_FRAME&&p[XU_LEN]==n-XU_BODY&&p[XU_ID];
}
