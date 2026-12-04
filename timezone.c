#include "chat.h"
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Read the authoritative transition table without changing the process TZ. */
static uint32_t be32(const unsigned char *d)
{
    return (uint32_t)d[0] << 24 | (uint32_t)d[1] << 16 | (uint32_t)d[2] << 8 | d[3];
}

static int64_t transition(const unsigned char *p, size_t width)
{
    return width == 4 ? (int32_t)be32(p) : (int64_t)((uint64_t)be32(p) << 32 | be32(p + 4));
}

bool zone_offset(const char *zone, Id when, int *offset)
{
    *offset = 0;
    if (!strcmp(zone, "UTC") || !strcmp(zone, "Etc/UTC")) return true;
    if (!*zone || strlen(zone) > 96 || zone[0] == '/' || strstr(zone, "//") ||
        strspn(zone, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789/_+-") != strlen(zone))
        return false;
    const char *base = getenv("CHAT_ZONEINFO_DIR");
    char path[512];
    int n = snprintf(path, sizeof(path), "%s/%s", base && *base ? base : "/usr/share/zoneinfo", zone);
    if (n < 0 || (size_t)n >= sizeof(path)) return false;
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    unsigned char data[32768];
    size_t len = fread(data, 1, sizeof(data), file);
    fclose(file);
    if (len < 44 || memcmp(data, "TZif", 4)) return false;
    size_t header = 0, width = 4;
    if (data[4] >= '2') {
        header = 44ULL + 5ULL * be32(data+32) + 6ULL * be32(data+36) + be32(data+40) +
            8ULL * be32(data+28) + be32(data+24) + be32(data+20);
        if (header + 44 > len || memcmp(data + header, "TZif", 4)) return false;
        width = 8;
    }
    size_t count = be32(data+header+32), types = be32(data+header+36), start = header+44;
    size_t indices = start + count*width, table = indices + count;
    if (!types || types > 256 || table + types*6 > len) return false;
    size_t low = 0, high = count;
    while (low < high) {
        size_t mid = low+(high-low)/2;
        if (transition(data+start+mid*width, width) <= when) low = mid+1;
        else high = mid;
    }
    size_t kind = low ? data[indices+low-1] : 0;
    if (kind >= types) return false;
    *offset = (int32_t)be32(data+table+kind*6);
    return true;
}
