#include "dxl_proto.h"

static uint8_t checksum(const uint8_t *p, size_t n)
{
    unsigned s = 0;
    for (size_t i = 0; i < n; i++) s += p[i];
    return (uint8_t)(~s);
}

size_t dxl_build_packet(uint8_t *out, uint8_t id, uint8_t instr,
                        const uint8_t *params, size_t n)
{
    out[0] = 0xFF;
    out[1] = 0xFF;
    out[2] = id;
    out[3] = (uint8_t)(n + 2);
    out[4] = instr;
    for (size_t i = 0; i < n; i++) out[5 + i] = params[i];
    out[5 + n] = checksum(out + 2, n + 3);
    return n + 6;
}

int dxl_parse_status(const uint8_t *buf, size_t len, uint8_t *id, uint8_t *err,
                     const uint8_t **params, size_t *n)
{
    if (len < 6) return -2;
    if (buf[0] != 0xFF || buf[1] != 0xFF) return -3;
    size_t total = (size_t)buf[3] + 4;
    if (buf[3] < 2) return -3;
    if (len < total) return -2;
    if (checksum(buf + 2, total - 3) != buf[total - 1]) return -3;
    *id = buf[2];
    *err = buf[4];
    *params = buf + 5;
    *n = buf[3] - 2;
    return 0;
}
