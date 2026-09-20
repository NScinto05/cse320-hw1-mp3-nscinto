#include "util.h"
#include <stdlib.h>

uint32_t read_u32_be(const uint8_t *buf)
{
    if (!buf) return 0;
    return ((uint32_t)buf[0] << 24) |
           ((uint32_t)buf[1] << 16) |
           ((uint32_t)buf[2] << 8)  |
           ((uint32_t)buf[3]);
}

uint32_t read_u32_syncsafe(const uint8_t *buf)
{
    if (!buf) return 0;
    return ((uint32_t)(buf[0] & 0x7F) << 21) |
           ((uint32_t)(buf[1] & 0x7F) << 14) |
           ((uint32_t)(buf[2] & 0x7F) << 7)  |
           ((uint32_t)(buf[3] & 0x7F));
}

int util_read_file(const char *path, uint8_t **out_data, size_t *out_size)
{
    FILE *fp;
    long file_size;
    size_t size;
    uint8_t *data;

    if (!path||!out_data||!out_size) return -1;
    
    *out_data = NULL;
    *out_size = 0;

    fp = fopen(path, "rb");
    if (!fp) return -1;

    if (fseek(fp, 0L, SEEK_END)) {
        fclose(fp);
        return -1;
    }

    file_size = ftell(fp);
    if (file_size < 0) {
        fclose(fp);
        return -1;
    }

    if (fseek(fp, 0L, SEEK_SET)) {
        fclose(fp);
        return -1;
    }

    size = (size_t)file_size;

    data = (uint8_t *)malloc(size == 0 ? 1 : size);
    if (!data) {
        fclose(fp);
        return -1;
    }

    if (size > 0 && read_exact(fp, data, size)) {
        free(data);
        fclose(fp);
        return -1;
    }

    fclose(fp);
    *out_data = data;
    *out_size = size;

    return 0;
}

int util_write_file(const char *path, const uint8_t *data, size_t size)
{
    FILE *fp;
    size_t total = 0;
    if (!path || (!data && size)) return -1;
    fp = fopen(path, "wb");
    if (!fp) return -1;
    while (total < size) {
        size_t n = fwrite(data + total, 1, size - total, fp);
        if (!n) {
            fclose(fp);
            return -1;
        }
        total += n;
    }

    if (fclose(fp)) return -1;

    return 0;
}
int read_exact(FILE *fp, uint8_t *buf, size_t len)
{
    size_t total = 0;
    if (!fp || (!buf && len)) return -1;
    while (total < len) {
        size_t n = fread(buf + total, 1, len - total, fp);
        if (!n) return -1;
        total += n;
    }

    return 0;
}
