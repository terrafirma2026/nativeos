// Adapted from ProjectOS/ProjectOS/intel_wifi.h for the Native QuZ driver.
#pragma once
#include <stdint.h>
#include <stddef.h>

#include <stdbool.h>
// Linux v6.12 iwlwifi: iwl-csr.h, iwl-config.h, pcie/drv.c and cfg/22000.c.
enum { control = 0x24 };
// iwlwifi v6.12 fw/file.h, pcie/ctxt-info.c. Offsets refer to the immutable TLV image.
#include "channels.h"
enum { QUZ_SECTIONS = 20 };
typedef struct Firmware
{
    struct Section
    {
        uint32_t offset, size;
    } sections[3][QUZ_SECTIONS];
    unsigned count[3];
} Firmware;
static inline uint32_t little32(const uint8_t *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)(p[3]) << 24);
}
static inline bool parse_firmware(const uint8_t *data, size_t size, Firmware *out)
{
    *out = (Firmware){0};
    if (!data || size != QUZ_BYTES || little32(data) || little32(data + 4) != 0x0a4c5749 ||
        little32(data + 72) != 77 || little32(data + 76) != 0xb405f9d4)
        return false;
    Firmware parsed = {0};
    unsigned group = 0, totals[3] = {0};
    bool version = false, cpus = false, paging = false;
    for (size_t pos = 88; pos < size;)
    {
        if (size - pos < 8)
            return false;
        uint32_t type = little32(data + pos), len = little32(data + pos + 4);
        pos += 8;
        if (len > size - pos)
            return false;
        const uint8_t *p = data + pos;
        if (type == 36)
        {
            if (version || len != 12 || little32(p) != 77 || little32(p + 4) != 0xb405f9d4 || little32(p + 8))
                return false;
            version = true;
        }
        if (type == 27 || type == 32)
        {
            bool *seen = type == 27 ? &cpus : &paging;
            if (*seen || len != 4 || little32(p) != (type == 27 ? 2u : 0x92000u))
                return false;
            *seen = true;
        }
        if (type == 19)
        {
            if (len <= 4 || len > 32772)
                return false;
            uint32_t addr = little32(p);
            if (addr == 0xffffcccc || addr == 0xaaaabbbb)
            {
                if (group != (addr == 0xffffcccc ? 0u : 1u) || len != 8 || little32(p + 4))
                    return false;
                ++group;
            }
            else
            {
                if (parsed.count[group] >= QUZ_SECTIONS)
                    return false;
                parsed.sections[group][parsed.count[group]++] = (struct Section){(uint32_t)(pos + 4), len - 4};
                totals[group] += len - 4;
            }
        }
        pos += (len + 3u) & ~3u;
        if (pos > size)
            return false;
    }
    if (!version || !cpus || !paging || parsed.count[0] != 12 || parsed.count[1] != 14 ||
        parsed.count[2] != 20 || totals[0] != 325520 || totals[1] != 380036 || totals[2] != 599672)
        return false;
    *out = parsed;
    return true;
}
