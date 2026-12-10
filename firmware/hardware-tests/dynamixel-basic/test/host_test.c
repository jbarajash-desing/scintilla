// gcc -I../main host_test.c ../main/dxl_proto.c -o host_test && ./host_test
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "dxl_proto.h"

int main(void)
{
    uint8_t b[16];
    size_t n = dxl_build_packet(b, 1, DXL_INST_PING, NULL, 0);
    const uint8_t ping[] = { 0xFF, 0xFF, 0x01, 0x02, 0x01, 0xFB };
    assert(n == 6 && memcmp(b, ping, 6) == 0);

    uint8_t p[2] = { DXL_REG_MODEL, 2 };
    n = dxl_build_packet(b, 1, DXL_INST_READ, p, 2);
    const uint8_t rd[] = { 0xFF, 0xFF, 0x01, 0x04, 0x02, 0x00, 0x02, 0xF6 };
    assert(n == 8 && memcmp(b, rd, 8) == 0);

    const uint8_t st[] = { 0xFF, 0xFF, 0x01, 0x04, 0x00, 0x0C, 0x00, 0xEE };
    uint8_t id, err; const uint8_t *pr; size_t pn;
    assert(dxl_parse_status(st, 8, &id, &err, &pr, &pn) == 0);
    assert(id == 1 && err == 0 && pn == 2 && pr[0] == 12);

    uint8_t malo[8]; memcpy(malo, st, 8); malo[7] ^= 1;
    assert(dxl_parse_status(malo, 8, &id, &err, &pr, &pn) == -3);
    assert(dxl_parse_status(st, 5, &id, &err, &pr, &pn) == -2);
    uint8_t sw[] = { DXL_REG_GOAL_POS, 2, 2, 0x00, 0x02, 4, 0x00, 0x01 };
    n = dxl_build_packet(b, 0xFE, DXL_INST_SYNC_WRITE, sw, sizeof sw);
    const uint8_t sync[] = { 0xFF, 0xFF, 0xFE, 0x0A, 0x83, 0x1E, 0x02, 0x02,
                             0x00, 0x02, 0x04, 0x00, 0x01, 0x4B };
    assert(n == sizeof sync && memcmp(b, sync, n) == 0);
    puts("OK");
    return 0;
}
