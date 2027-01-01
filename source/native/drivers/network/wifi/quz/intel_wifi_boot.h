// Adapted from ProjectOS/ProjectOS/intel_wifi_boot.h for the Native QuZ driver.
#pragma once
#include "intel_wifi.h"
#include "wifi_wpa.h"

#include "channels.h"
#include <string.h>


// QuZ Gen2 only. iwlwifi v6.12 iwl-context-info.h, iwl-fh.h and pcie/ctxt-info.c.
typedef struct Context
{
    uint16_t mac, version, dwords, reserved;
    uint32_t flags, padding[3];
    uint64_t freeRing, usedRing, status, commands;
    uint8_t commandSize, unused[135];
    uint64_t umac[64], lmac[64], paging[64], tail[8];
} Context;
_Static_assert(sizeof(Context) == 1792 && offsetof(Context, freeRing) == 24 &&
              offsetof(Context, commands) == 48 && offsetof(Context, umac) == 192);

// All device-visible addresses are offsets within one Native DMA allocation.
enum { page = 4096, slots = 512, posted = slots - 8 };
enum { freeAt = page, usedAt = 2 * page, statusAt = 3 * page, commandsAt = 4 * page };
enum { rxAt = commandsAt + 256 * 256, imageAt = rxAt + slots * page };
enum { commandData = imageAt + 46 * 32768 };
enum { mgmtRing = commandData + 18 * page, mgmtCounts = mgmtRing + 256 * 256 };
enum { mgmtData = mgmtCounts + page, dataRing = mgmtData + 2 * page };
enum { dataCounts = dataRing + 256 * 256, keyData = dataCounts + page };
enum { ipData = keyData + 2 * page, dmaBytes = ipData + 4 * page };
_Static_assert(dmaBytes % 4096 == 0, "QuZ DMA must occupy whole pages");
static inline bool prepare(uint8_t *mem, uint64_t bus, const uint8_t *image, const Firmware *fw)
{
    if (!mem || !image || !bus || (bus & 4095) || bus > (1ull << 32) - dmaBytes ||
        fw->count[0] != 12 || fw->count[1] != 14 || fw->count[2] != 20)
        return false;
    memset(mem, 0, dmaBytes);
    Context *ctx = (Context *)(mem);
    ctx->mac = 0x351;
    ctx->dwords = sizeof(Context) / 4;
    ctx->flags = 0x100 | (9 << 4) | (4 << 9); // Long TFD, 512 RBDs, 4 KiB buffers.
    ctx->freeRing = bus + freeAt;
    ctx->usedRing = bus + usedAt;
    ctx->status = bus + statusAt;
    ctx->commands = bus + commandsAt;
    ctx->commandSize = 5; // log2(256) - 3
    uint64_t *descriptors = (uint64_t *)(mem + freeAt);
    for (unsigned i = 0; i < posted; ++i)
        descriptors[i] = (bus + rxAt + i * page) | (i + 1);
    uint64_t *groups[] = {ctx->lmac, ctx->umac, ctx->paging};
    size_t next = imageAt;
    for (unsigned group = 0; group < 3; ++group)
        for (unsigned i = 0; i < fw->count[group]; ++i)
        {
            struct Section section = fw->sections[group][i];
            if (!section.size || section.size > 32768 || section.offset > QUZ_BYTES - section.size)
                return false;
            memcpy(mem + next, image + section.offset, section.size);
            groups[group][i] = bus + next;
            next += 32768;
        }
    return true;
}

// QuZ RX_MPDU descriptor v1 (iwlwifi fw/api/rx.h) followed by an IEEE 802.11
// beacon or probe response. SSIDs are length-delimited and can contain NULs.
typedef struct Network
{
    uint8_t bssid[6], ssid[32], length, channel;
    uint8_t energy, dtim, dtimCount;
    uint16_t interval;
    uint32_t gp2;
    uint64_t tsf;
    bool privacy, psk, sae, ccmp, pmfRequired, groupCcmp;
} Network;
static inline bool personal(const Network *self)
{
    return self->length && self->privacy && self->psk && self->ccmp && self->groupCcmp && !self->pmfRequired;
}

// Keep full association data only for the selected peer.
typedef struct {
    uint8_t ssid[32],length,channel,energy;
    bool privacy,personal;
} ScanEntry;
typedef struct {ScanEntry entries[64];unsigned count;} Catalog;
static inline void add(Catalog *list,const Network *ap)
{
    if(!ap->length||ap->length>32||!ap->interval)return;
    bool join=personal(ap);
    unsigned i=0;
    for(;i<list->count;i++){
        ScanEntry *old=list->entries+i;
        if(old->length!=ap->length||old->personal!=join||
           (old->channel>14)!=(ap->channel>14)||!equal(old->ssid,ap->ssid,ap->length))continue;
        if(old->energy&&(!ap->energy||ap->energy>=old->energy))return;
        break;
    }
    if(i>=64)return;
    if(i==list->count)list->count++;
    while(i){
        ScanEntry *prev=list->entries+i-1;
        if(prev->personal!=join?prev->personal:
           !ap->energy||(prev->energy&&prev->energy<=ap->energy))break;
        list->entries[i--]=*prev;
    }
    ScanEntry entry={.length=ap->length,.channel=ap->channel,.energy=ap->energy,
                     .personal=join,.privacy=ap->privacy};
    memcpy(entry.ssid,ap->ssid,sizeof entry.ssid);
    list->entries[i]=entry;
}

// IEEE 802.11 RSN IE (48). Accept only the IEEE OUI for CCMP-128, PSK and SAE.
static inline bool parse_rsn(const uint8_t *p, size_t n, Network *net)
{
    if (n < 6 || p[0] != 1 || p[1])
        return false;
    net->groupCcmp = !p[2] && p[3] == 0x0f && p[4] == 0xac && p[5] == 4;
    size_t pos = 6;
    for (unsigned list = 0; list < 2; ++list)
    {
        if (n - pos < 2)
            return false;
        unsigned count = p[pos] | ((unsigned)(p[pos + 1]) << 8);
        pos += 2;
        if (!count || count > (n - pos) / 4)
            return false;
        for (unsigned i = 0; i < count; ++i, pos += 4)
        {
            const uint8_t *suite = p + pos;
            if (suite[0] || suite[1] != 0x0f || suite[2] != 0xac)
                continue;
            if (!list && suite[3] == 4)
                net->ccmp = true;
            if (list && suite[3] == 2)
                net->psk = true;
            if (list && suite[3] == 8)
                net->sae = true;
        }
    }
    if (pos == n)
        return true;
    if (n - pos < 2)
        return false;
    net->pmfRequired = (p[pos] & 0x40) != 0;
    pos += 2;
    if (pos == n)
        return true;
    if (n - pos < 2)
        return false;
    unsigned ids = p[pos] | ((unsigned)(p[pos + 1]) << 8);
    pos += 2;
    if (ids > (n - pos) / 16)
        return false;
    pos += ids * 16;
    return pos == n || n - pos == 4;
}
static inline bool parse_network(const uint8_t *desc, size_t bytes, Network *out, const uint8_t **rsnIe )
{
    static const size_t descriptor = 48;
    if (bytes < descriptor || (desc[12] & 3) != 3 || !desc[34])
        return false;
    size_t size = little32(desc) & 0xffff;
    size_t padding = (desc[3] & 0x20) ? 2 : 0;
    size_t trailer = (desc[2] >> 4) * 2;
    if (size > bytes - descriptor || size < 36 + padding + trailer)
        return false;
    const uint8_t *frame = desc + descriptor;
    if ((frame[0] != 0x80 && frame[0] != 0x50) || (frame[1] & 0x47) || (frame[16] & 1))
        return false;
    size -= trailer;
    Network candidate = {0};
    memcpy(candidate.bssid, frame + 16, 6);
    candidate.channel = desc[34];
    candidate.gp2 = little32(desc + 36);
    memcpy(&candidate.tsf, frame + 24 + padding, 8);
    candidate.energy = !desc[32] || (desc[33] && desc[33] < desc[32]) ? desc[33] : desc[32];
    candidate.interval = (uint16_t)(frame[32 + padding] | (frame[33 + padding] << 8));
    candidate.privacy = (frame[34 + padding] & 0x10) != 0;
    bool found = false, rsn = false;
    for (size_t offset = 36 + padding; offset < size;)
    {
        if (size - offset < 2)
            return false;
        uint8_t tag = frame[offset], count = frame[offset + 1];
        offset += 2;
        if (count > size - offset)
            return false;
        if (!tag)
        {
            if (found || count > sizeof(candidate.ssid))
                return false;
            found = true;
            candidate.length = count;
            memcpy(candidate.ssid, frame + offset, count);
        }
        if (tag == 5 && count >= 4)
        {
            candidate.dtimCount = frame[offset];
            candidate.dtim = frame[offset + 1];
        }
        if (tag == 48)
        {
            if (rsn || !parse_rsn(frame + offset, count, &candidate))
                return false;
            rsn = true;
            if (rsnIe)
                *rsnIe = frame + offset - 2;
        }
        offset += count;
    }
    if (found)
        *out = candidate;
    return found;
}

typedef struct BootResult
{
    uint32_t closed, received, status, major, minor;
    unsigned submitted, replies, tx, rx, channels, scanStatus;
    uint8_t allowed[47];
    uint64_t probeMask;
    bool retry, directed;
    bool initialized, scanning;
    uint8_t target[32];
    size_t targetSize;
    uint8_t local[6];
    bool seen, selected;
    Network peer;
    unsigned stationStatus;
    unsigned queue, next, sent, aid;
    bool session, txDone, answered, accepted;
    Catalog catalog;
    Client *client;
    unsigned dataQueue, dataNext, keyStep, keysSet;
    bool keyPending;
    struct { uint64_t pn[2][16]; bool bound,pending; } link;

    unsigned recycled;
    uint64_t completed[8];
} BootResult;
static inline void record(BootResult *r,const Network *ap,const uint8_t *rsn)
{
    unsigned i=0;
    while(i<r->channels&&r->allowed[i]!=ap->channel)i++;
    bool valid=i<r->channels;
    if(valid)add(&r->catalog,ap);
    if(!r->targetSize||r->targetSize!=ap->length||r->targetSize>sizeof r->target||
       !equal(r->target,ap->ssid,r->targetSize))return;
    r->seen=true;
    if(!valid||!ap->interval||!ap->privacy||!ap->ccmp||!(ap->psk||ap->sae))return;
    if(r->client&&(!rsn||!personal(ap)))return;
    if(r->selected&&(!ap->energy||(r->peer.energy&&ap->energy>=r->peer.energy)))return;
    r->selected=true;
    r->peer=*ap;
    if(r->client){
        r->client->rsnBytes=2u+rsn[1];
        memcpy(r->client->beaconRsn,rsn,r->client->rsnBytes);
    }
}
// API 77: fw/api/nvm-reg.h NVM_GET_INFO response v4 and iwl-nvm-parse.c.
static inline bool read_channels(const uint8_t *p, unsigned len, BootResult *r)
{
    if (len != 468 || (little32(p) & 1))
        return false;
    uint32_t count = little32(p + 24), bands = little32(p + 8);
    if (!count || count > 110)
        return false;
    r->tx = little32(p + 12);
    r->rx = little32(p + 16);
    if (!r->tx || !r->rx || ((r->tx | r->rx) & ~7u))
        return false;
    // QuZ extended NVM order, iwl-nvm-parse.c.
    static const uint8_t profile[] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,36,40,44,48,52,56,60,64,
                                   68,72,76,80,84,88,92,96,100,104,108,112,116,120,124,128,
                                   132,136,140,144,149,153,157,161,165};
    _Static_assert(sizeof(profile) == sizeof(r->allowed));
    r->channels = 0;
    r->probeMask = 0;
    for (unsigned i = 0; i < count && i < sizeof(profile); ++i)
    {
        uint32_t flags = little32(p + 28 + 4 * i);
        if (!(bands & (i < 14 ? 1 : 2)) || !(flags & 1))
            continue;
        // iwl-nvm-parse.c: NVM_CHANNEL_ACTIVE, never radar or indoor-only.
        uint8_t ch = profile[i];
        if ((flags & 0x38) == 8 && (ch <= 11 || (ch >= 36 && ch <= 48) || ch >= 149))
            r->probeMask |= 1ull << r->channels;
        r->allowed[r->channels++] = profile[i];
    }
    return true;
}

static inline void set_buffer(uint8_t *tfd, unsigned n, uint64_t address, uint16_t bytes)
{
    memcpy(tfd + 2 + 10 * n, &bytes, 2);
    memcpy(tfd + 4 + 10 * n, &address, 8);
}

static const uint8_t rates24[] = {1,8,2,4,11,22,12,18,24,36,50,4,48,72,96,108};
static const uint8_t rates5[] = {1,8,12,18,24,36,48,72,96,108};

// iwlwifi pcie/tx-gen2.c: queue zero, one outstanding command, first TB <= 20 bytes.
static inline void put_word(uint8_t *payload, unsigned pos, uint32_t value){ memcpy(payload + pos, &value, 4); }
static inline bool build_command(uint8_t *mem, uint64_t bus, const BootResult *r)
{
    // API 77: fw/api/{commands,phy-ctxt,datapath,mac,binding,sta}.h.
    static const uint8_t commands[] = {3, 0, 2, 0x0c, 0x0d, 0x98, 8, 8, 0x28, 0x2b, 0x18, 0x17, 5, 0x28, 0x17, 0x18, 0x18};
    static const uint8_t groups[] = {2, 12, 12, 1, 1, 1, 1, 5, 1, 1, 1, 5, 3, 1, 5, 5, 5};
    static const uint16_t sizes[] = {4, 4, 4, 12, 1940, 4, 32, 32, 148, 28, 48, 36, 24, 148, 36, 80, 80};
    _Static_assert(commandData + (sizeof(commands) + 1) * page == mgmtRing);
    unsigned slot = r->submitted, idx = slot - (unsigned)(r->retry);
    if (idx >= sizeof(commands) || slot != r->replies || (idx >= 2 && !r->initialized) ||
        (idx >= 5 && (!r->selected || r->scanStatus != 1)) ||
        (idx >= 13 && (!r->accepted || !r->client)) ||
        (idx >= 15 && (r->keyStep != 4 || r->keysSet != idx - 15)) ||
        (idx >= 3 && (!r->channels || r->channels > sizeof(r->allowed))))
        return false;
    uint8_t *tfd = mem + commandsAt + 256 * slot;
    size_t offset = commandData + page * slot;
    uint8_t *cmd = mem + offset;
    uint8_t *payload = cmd + 8;
    unsigned size = sizes[idx];
    memset(cmd, 0, page);
    cmd[0] = commands[idx];
    cmd[1] = groups[idx];
    cmd[2] = (uint8_t)(slot);
    cmd[4] = (uint8_t)(size);
    cmd[5] = (uint8_t)(size >> 8);
    if (idx == 0)
        payload[0] = 2; // INIT_EXTENDED_CFG, BIT(IWL_INIT_NVM).
    if (idx == 3)
    {
        payload[4] = (uint8_t)(r->tx);
        payload[8] = (uint8_t)(r->rx);
    }
    if (idx == 4)
    {
        // fw/api/scan.h v15: one schedule per UID, separate DMA slots for both attempts.
        payload[0] = (uint8_t)(r->retry);
        uint8_t *general = payload + 8;
        general[0] = r->directed ? 0x42 : 2; // PASS_ALL, USE_ALL_RX_CHAINS for directed scan
        general[1] = r->directed ? 0 : 8; // FORCE_PASSIVE
        general[4] = general[5] = 30;
        general[32] = general[33] = 215; // Allow two typical 100 TU beacon periods.
        uint8_t *channels = general + 36;
        for (unsigned i = 0; i < r->channels; ++i)
        {
            if (r->directed && !(r->probeMask & (1ull << i)))
                continue;
            uint8_t *entry = channels + 4 + channels[1]++ * 8;
            entry[0] = (uint8_t)(r->directed); // direct_scan[0]
            entry[4] = r->allowed[i];
            entry[5] = r->allowed[i] <= 14 ? 1 : 0;
            entry[6] = 1;
        }
        channels[540 + 2] = 1;
        if (r->directed)
        {
            if (!r->retry || !channels[1] || !r->targetSize || r->targetSize > 32)
                return false;
            // scan_probe_params_v4: five segment descriptors, 512-byte template,
            // four bytes of counts/reserved, then direct_scan. Firmware inserts the SSID.
            uint8_t *probe = channels + 540 + 12;
            uint8_t *frame = probe + 20;
            uint8_t *ssid = frame + 512 + 4;
            probe[2] = 26;
            frame[0] = 0x40;
            memset(frame + 4, 0xff, 6);
            memcpy(frame + 10, r->local, 6);
            memset(frame + 16, 0xff, 6);
            // IEEE 802.11 Supported Rates and Extended Supported Rates, units of 500 kb/s.
            probe[4] = 26;
            probe[6] = sizeof(rates24);
            probe[8] = 26 + sizeof(rates24);
            probe[10] = sizeof(rates5);
            memcpy(frame + probe[4], rates24, sizeof(rates24));
            memcpy(frame + probe[8], rates5, sizeof(rates5));
            ssid[1] = (uint8_t)(r->targetSize);
            memcpy(ssid + 2, r->target, r->targetSize);
        }
    }
    const Network ap = r->peer;
    switch (idx)
    {
    case 5:
        put_word(payload, 0, r->tx);
        break;
    case 6: // PHY_CONTEXT v4, PHY 0, single LMAC, primary 20 MHz.
        put_word(payload, 4, 1);
        put_word(payload, 8, ap.channel);
        payload[12] = ap.channel <= 14 ? 1 : 0;
        break;
    case 7: // RLC_CONFIG v2, one idle and one active chain.
        cmd[7] = 2;
        put_word(payload, 4, (r->rx << 1) | (1 << 10) | (1 << 12));
        break;
    case 8:
    case 13: // MAC_CONTEXT: only set is_assoc after the AP provided a valid AID.
        put_word(payload, 4, idx == 8 ? 1 : 2);
        put_word(payload, 8, 5);
        memcpy(payload + 16, r->local, 6);
        memcpy(payload + 24, ap.bssid, 6);
        put_word(payload, 32, ap.channel <= 14 ? 0xf : 0);
        put_word(payload, 36, 0x15);
        put_word(payload, 48, ap.channel > 14 ? 16 : 0);
        put_word(payload, 52, (1 << 6) | (1 << 2));
        put_word(payload, 116, ap.interval);
        put_word(payload, 124, (unsigned)(ap.interval) * ap.dtim);
        put_word(payload, 132, 1);
        if (idx == 13)
        {
            // mvm/mac-ctxt.c iwl_mvm_set_fw_dtim_tbtt.
            if (!ap.dtim || ap.dtimCount >= ap.dtim)
                return false;
            unsigned delta = (unsigned)(ap.dtimCount) * ap.interval * 1024;
            uint64_t tsf = ap.tsf + delta;
            put_word(payload, 100, 1);
            put_word(payload, 104, ap.gp2 + delta);
            memcpy(payload + 108, &tsf, 8);
            put_word(payload, 132, 10);
            put_word(payload, 136, r->aid);
            put_word(payload, 140, ap.gp2);
        }
        break;
    case 9: // BINDING_CONTEXT v2: MAC 0 to PHY 0. Two unused MAC slots.
        put_word(payload, 4, 1);
        put_word(payload, 12, ~0u);
        put_word(payload, 16, ~0u);
        break;
    case 10: // ADD_STA: AP peer, no aggregation, 20 MHz SISO.
        payload[2] = payload[3] = 0xff;
        memcpy(payload + 8, ap.bssid, 6);
        put_word(payload, 24, (3u << 26) | (3u << 28) | (1u << 17));
        break;
    case 11: // fw/api/datapath.h SCD_QUEUE_CONFIG v3 ADD, station 0, management TID.
    case 14: // Separate TID 0 queue for EAPOL.
    {
        put_word(payload, 4, 1);
        payload[8] = idx == 11 ? 15 : 0;
        put_word(payload, 16, 5); // iwl-fh.h TFD_QUEUE_CB_SIZE(256)
        uint64_t counts = bus + (idx == 11 ? mgmtCounts : dataCounts);
        uint64_t ring = bus + (idx == 11 ? mgmtRing : dataRing);
        memcpy(payload + 20, &counts, 8);
        memcpy(payload + 28, &ring, 8);
        break;
    }
    case 12: // fw/api/time-event.h SESSION_PROTECTION v1: keep MAC 0 on channel.
        put_word(payload, 4, 1);
        put_word(payload, 12, r->client ? 8000 : 2000);
        break;
    case 15:
    case 16: // fw/api/datapath.h SEC_KEY_CMD v1, CCMP-128 pairwise then group.
        put_word(payload, 0, 1);
        put_word(payload, 4, 1);
        put_word(payload, 8, idx == 15 ? 0 : r->client->gtkIndex);
        put_word(payload, 12, idx == 15 ? 2 : 0x42);
        memcpy(payload + 16, idx == 15 ? r->client->ptk + 32 : r->client->gtk, 16);
        if (idx == 16)
            memcpy(payload + 64, r->client->rsc, 8);
        break;
    }
    tfd[0] = size > 12 ? 2 : 1;
    set_buffer(tfd, 0, bus + offset, (uint16_t)(size > 12 ? 20 : size + 8));
    if (size > 12)
        set_buffer(tfd, 1, bus + offset + 20, (uint16_t)(size - 12));
    return true;
}

// QuZ TX_CMD v9. Firmware supplies the CCMP IV and MIC on protected data.
static inline void prepare_tx(uint8_t *mem, uint64_t bus, const BootResult *r, size_t offset, unsigned length, bool data)
{
    unsigned slot = data ? r->dataNext : r->next;
    uint8_t *tfd = mem + (data ? dataRing : mgmtRing) + slot * 256;
    uint8_t *cmd = mem + offset;
    cmd[0] = 0x1c;
    cmd[2] = (uint8_t)(slot);
    cmd[3] = (uint8_t)((data ? r->dataQueue : r->queue) & 31);
    uint16_t bytes = (uint16_t)(length);
    memcpy(cmd + 4, &bytes, 2);
    cmd[7] = 12;
    cmd[8] = data && r->keysSet == 2 ? 1 : 3; // CMD_RATE, ENCRYPT_DIS only before keys
    uint32_t rate = ((r->tx & (0u - r->tx)) << 14) | (r->peer.channel > 14 ? 1u << 8 : 0);
    memcpy(cmd + 20, &rate, 4);
    tfd[0] = 3;
    set_buffer(tfd, 0, bus + offset, 20);
    set_buffer(tfd, 1, bus + offset + 20, 28);
    set_buffer(tfd, 2, bus + offset + 48, (uint16_t)(length - 24));
    uint16_t words = (uint16_t)((length + 3) / 4);
    memcpy(mem + (data ? dataCounts : mgmtCounts) + slot * 2, &words, 2);
}

static inline bool build_management(uint8_t *mem, uint64_t bus, BootResult *r)
{
    const Network ap = r->peer;
    if (!r->session || (r->stationStatus & 255) != 1 || !r->queue || r->queue >= 512 || r->next >= 256 || r->sent >= 2 ||
        !r->selected || !ap.length || ap.length > 32 || !ap.psk || (ap.sae && !r->client) || ap.pmfRequired ||
        !ap.groupCcmp || !ap.ccmp || !r->tx || (r->sent && (!r->txDone || !r->answered)))
        return false;
    uint32_t slot = r->next;
    size_t offset = mgmtData + r->sent * page;
    uint8_t *cmd = mem + offset;
    uint8_t *frame = cmd + 24;
    memcpy(frame + 4, ap.bssid, 6);
    memcpy(frame + 10, r->local, 6);
    memcpy(frame + 16, ap.bssid, 6);
    unsigned length = 30;
    if (!r->sent)
    {
        frame[0] = 0xb0; // IEEE 802.11 Open System, transaction 1 before RSN association.
        frame[26] = 1;
    }
    else
    {
        frame[24] = 0x11; // ESS and privacy.
        frame[25] = 4; // Short slot time.
        frame[26] = 10;
        frame[29] = ap.length;
        memcpy(frame + 30, ap.ssid, ap.length);
        length += ap.length;
        size_t count = ap.channel > 14 ? sizeof(rates5) : sizeof(rates24);
        memcpy(frame + length, ap.channel > 14 ? rates5 : rates24, count);
        length += (unsigned)(count);
        // One CCMP-128 pairwise/group cipher and PSK AKM. No open fallback.
        memcpy(frame + length, requestRsn, sizeof(requestRsn));
        length += sizeof(requestRsn);
    }
    prepare_tx(mem, bus, r, offset, length, false);
    r->next = (slot + 1) & 255;
    ++r->sent;
    r->answered = r->txDone = false;
    return true;
}

static inline const char *management_reply(const uint8_t *desc, size_t bytes, BootResult *r)
{
    if (!r->sent || r->sent > 2 || r->answered || bytes < 48 || (desc[12] & 3) != 3 ||
        desc[34] != r->peer.channel)
        return NULL;
    const uint8_t *frame = desc + 48;
    uint32_t size = little32(desc) & 0xffff;
    unsigned pad = desc[3] & 0x20 ? 2 : 0;
    if (size > bytes - 48 || size < 30 + pad + (desc[2] >> 4) * 2 ||
        frame[0] != (r->sent == 1 ? 0xb0 : 0x10) || (frame[1] & 0x47) || (frame[22] & 15))
        return NULL;
    for (unsigned j = 0; j < 6; ++j)
        if (frame[4 + j] != r->local[j] || frame[10 + j] != r->peer.bssid[j] || frame[16 + j] != r->peer.bssid[j])
            return NULL;
    const uint8_t *body = frame + 24 + pad;
    if (r->sent == 1 && little32(body) != 0x00020000)
        return NULL;
    const uint8_t *status = body + (r->sent == 1 ? 4 : 2);
    if (status[0] || status[1])
        return r->sent == 1 ? "AUTH_REJECTED" : "ASSOC_REJECTED";
    r->answered = true;
    if (r->sent == 2)
    {
        unsigned aid = (body[4] | ((unsigned)(body[5]) << 8)) & 0x3fff;
        if (!aid || aid > 2007)
            return "BAD_AID";
        r->aid = aid;
    }
    return NULL;
}

static inline void receive_key(const uint8_t *desc, unsigned bytes, BootResult *r)
{
    if (!r->client || r->sent != 2 || bytes < 48 || (desc[12] & 3) != 3 || desc[34] != r->peer.channel)
        return;
    unsigned size = little32(desc) & 65535;
    if (size > bytes - 48 || size < 32)
        return;
    const uint8_t *frame = desc + 48;
    if ((frame[0] != 8 && frame[0] != 0x88) || (frame[1] & 0xc7) != 2 || (frame[22] & 15) ||
        !equal(frame + 4, r->local, 6) || !equal(frame + 10, r->peer.bssid, 6) ||
        !equal(frame + 16, r->peer.bssid, 6))
        return;
    unsigned header = (frame[0] == 8 ? 24 : 26) + ((desc[3] & 32) ? 2 : 0);
    unsigned tail = (desc[2] >> 4) * 2;
    if (size < header + 8 + tail || !equal(frame + header, llc, 8))
        return;
    receive(r->client, frame + header + 8, size - header - 8 - tail);
}

extern void quz_beacon(void);
// QuZ RX_MPDU v1: CCMP header remains, padding follows the IV (mvm/rxmq.c).
static inline void receive_ip(const uint8_t *desc, unsigned bytes, BootResult *r)
{

    if (!r->client || r->keysSet != 2 || !r->link.bound || bytes < 48 || desc[34] != r->peer.channel)
        return;
    unsigned size = little32(desc) & 65535;
    if (size > bytes - 48 || size < 40 || (desc[3] & 0x40))
        return;
    const uint8_t *frame = desc + 48;
    if (frame[0] == 0x80 && !(frame[1] & 0x47) && (desc[12] & 3) == 3 &&
        equal(frame + 10, r->peer.bssid, 6) && equal(frame + 16, r->peer.bssid, 6)) {
        quz_beacon();
        return;
    }
    if ((frame[0] != 8 && frame[0] != 0x88) || (frame[1] & 0xc7) != 0x42 || (frame[22] & 15) ||
        !equal(frame + 10, r->peer.bssid, 6))
        return;
    static const uint8_t broadcast[] = {255,255,255,255,255,255};
    bool group = equal(frame + 4, broadcast, 6);
    if (!group && !equal(frame + 4, r->local, 6))
        return;
    bool qos = frame[0] == 0x88;
    if (qos && (frame[24] & 128))
        return;
    unsigned header = qos ? 26 : 24;
    unsigned tail = (desc[2] >> 4) * 2;
    unsigned skip = header + 8 + ((desc[3] & 32) ? 2 : 0);
    if (size < skip + 8 + tail)
        return;
    const uint8_t *iv = frame + header;
    // Require CRC, overrun and MIC checks, CCM cipher and the negotiated key ID.
    if ((little32(desc + 12) & 0x7c3) != 0x243 || iv[2] ||
        iv[3] != (0x20u | (group ? r->client->gtkIndex << 6 : 0u)))
        return;
    uint64_t pn = (little32(iv) & 65535) | ((uint64_t)(little32(iv + 4)) << 16);
    uint64_t *previous = &r->link.pn[group][qos ? frame[24] & 15 : 0];
    if (pn <= *previous)
        return;
    *previous = pn;
    quz_packet(frame,frame+skip,size-skip-tail);
}

// iwlwifi fw/api/alive.h and iwl-trans.h. Interrupt bit 0 alone is not an ALIVE response.
static inline const char *quz_receive(const uint8_t *mem, BootResult *r)
{
    unsigned index = *(const volatile uint16_t *)(mem + statusAt) & 0xfff;
    r->closed = r->received + ((index - r->received) & (unsigned)(slots - 1));
    if (index >= slots || r->closed > posted + r->recycled)
        return "BAD_RX_INDEX";
    dma_acquire();
    unsigned budget = 8;
    while (budget-- && r->received < r->closed)
    {
        uint32_t id = little32(mem + usedAt + (r->received++ % slots) * 4) & 0xfff;
        if (!id || id > posted)
            return "BAD_RX_ID";
        uint64_t bit = 1ull << (id % 64);
        if (r->completed[id / 64] & bit)
            return "DUPLICATE_RX_ID";
        r->completed[id / 64] |= bit;
        const uint8_t *buffer = mem + rxAt + (id - 1) * page;
        // iwl-trans.h FH_RSCSR_FRAME_ALIGN and FH_RSCSR_FRAME_INVALID.
        for (size_t offset = 0; offset < page;)
        {
            const uint8_t *p = buffer + offset;
            uint32_t header = little32(p);
            if (header == 0x55550000 || (offset && !header))
                break;
            unsigned len = header & 0x3fff;
            if (len < 4 || len > page - offset - 4)
                return "BAD_RX_LENGTH";
            offset += (len + 4 + 63) & ~63u;
            unsigned sequence = p[6] | ((unsigned)(p[7]) << 8);
            if (r->replies < r->submitted && sequence == r->replies)
            {
                const uint8_t *sent = mem + commandData + page * r->replies;
                if (p[4] != sent[0] || (p[5] != sent[1] && !(sent[1] == 1 && !p[5])))
                    return "REPLY_MISMATCH";
                if (r->replies == 2 && !read_channels(p + 8, len - 4, r))
                    return "NVM_INVALID";
                if (sent[0] == 0x17 && sent[1] == 5)
                {
                    if (len != 12)
                        return "QUEUE_SHORT";
                    unsigned queue = little32(p + 8) & 0xffff;
                    if (!queue || queue >= 512 || queue == r->queue)
                        return "QUEUE_INVALID";
                    *(r->accepted ? &r->dataQueue : &r->queue) = queue;
                    *(r->accepted ? &r->dataNext : &r->next) = little32(p + 12) & 255;
                }
                if (sent[0] == 0x18 && sent[1] == 5)
                {
                    if (len != 4 && (len != 8 || little32(p + 8)))
                        return "KEY_REJECTED";
                    ++r->keysSet;
                }
                if (sent[1] == 1 && (sent[0] == 0x2b || sent[0] == 0x18))
                {
                    if (len < 8)
                        return "SHORT_STATUS";
                    if (sent[0] == 0x2b)
                    {
                        if (little32(p + 8))
                            return "BIND_REJECTED";
                    }
                    else
                    {
                        r->stationStatus = little32(p + 8);
                        if ((r->stationStatus & 0xff) != 1)
                            return "STA_REJECTED";
                    }
                }
                ++r->replies;
                continue;
            }
            if (p[5] == 3 && p[4] == 0xfb && (sequence & 0x8000) && r->queue)
            {
                if (len != 20 || little32(p + 8) || little32(p + 20) || little32(p + 12) != 1)
                    return "SESSION_FAILED";
                r->session = little32(p + 16) == 1;
                if (!r->session && r->keysSet != 2)
                    return "SESSION_ENDED";
            }
            if (p[5] > 1)
                continue;
            if (p[4] == 0x1c && r->link.pending)
            {
                if (len < 52 || p[8] != 1 || (little32(p + 44) & 0xffff) != r->dataQueue || p[52] != r->dataNext)
                    return "DATA_TX_INVALID";
                if (p[48] != 1 && p[48] != 2)
                    return quz_no_ack;
                r->link.pending = false;
            }
            if (p[4] == 0x1c && r->keyPending)
            {
                if (len < 52 || p[8] != 1 || (little32(p + 44) & 0xffff) != r->dataQueue ||
                    p[52] != r->dataNext || (r->keyStep != 1 && r->keyStep != 3))
                    return "KEY_TX_INVALID";
                if (p[48] != 1 && p[48] != 2)
                    return "KEY_TX_FAILED";
                r->keyPending = false;
                ++r->keyStep;
            }
            if (p[4] == 0x1c && r->sent && !r->txDone)
            {
                // TX_RSP v7: one status followed by scheduler SSN (mvm/tx.c).
                if (len < 52 || p[8] != 1 || (little32(p + 44) & 0xffff) != r->queue || p[52] != r->next)
                    return "MGMT_TX_INVALID";
                if (p[48] != 1 && p[48] != 2)
                    return "MGMT_TX_FAILED";
                r->txDone = true;
            }
            if (p[4] == 0xc1 && (sequence & 0x8000) && r->sent)
            {
                if (r->keysSet == 2)
                    receive_ip(p + 8, len - 4, r);
                else
                {
                    receive_key(p + 8, len - 4, r);
                    const char *failure = management_reply(p + 8, len - 4, r);
                    if (failure)
                        return failure;
                }
            }
            if (p[4] == 4 && r->submitted >= 2 && (sequence & 0x8000))
                r->initialized = true;
            if (p[4] == 0x0f && r->scanning && (sequence & 0x8000))
            {
                if (len != 20 || little32(p + 8) != (unsigned)(r->retry) || r->scanStatus)
                    return "SCAN_INVALID";
                r->scanStatus = p[14];
                if (r->scanStatus != 1)
                    return "SCAN_ABORTED";
            }
            Network network = {0};
            if (p[4] == 0xc1 && r->scanning && !r->scanStatus)
            {
                const uint8_t *rsn = NULL;
                if (parse_network(p + 8, len - 4, &network, &rsn))
                    record(r, &network, rsn);
            }
            if (p[4] != 1)
                continue;
            if (r->status || len < 72)
                return "SHORT_ALIVE";
            r->status = little32(p + 8) & 0xffff;
            r->major = little32(p + 12);
            r->minor = little32(p + 16);
            return r->status == 0xcafe ? "ALIVE" : "ALIVE_REJECTED";
        }
    }
    return NULL;
}
