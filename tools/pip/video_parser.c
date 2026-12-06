#include "pip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int start_code_length(const uint8_t *data, size_t available)
{
    if (available >= 3 && data[0] == 0 && data[1] == 0 && data[2] == 1)
        return 3;
    if (available >= 4 && data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 1)
        return 4;
    return 0;
}

static int inspect_annex_b(const uint8_t *data, size_t bytes, struct pip_h264_info *info)
{
    size_t cursor = 0;
    int have_start_code = 0;

    memset(info, 0, sizeof(*info));
    info->bytes = bytes;
    while (cursor < bytes) {
        int code = start_code_length(data + cursor, bytes - cursor);
        uint8_t type;

        if (!code) {
            cursor++;
            continue;
        }
        have_start_code = 1;
        cursor += (size_t)code;
        if (cursor >= bytes)
            return PIP_ERR_FORMAT;
        type = data[cursor] & 0x1f;
        if (!type || type > 23)
            return PIP_ERR_FORMAT;
        info->nal_units++;
        if (type >= 1 && type <= 5)
            info->vcl_units++;
        if (type == 5)
            info->idr_units++;
        if (type == 7)
            info->sps_units++;
        if (type == 8)
            info->pps_units++;
        cursor++;
    }
    return have_start_code ? PIP_OK : PIP_ERR_FORMAT;
}

int pip_h264_inspect_file(const char *path, struct pip_h264_info *info)
{
    FILE *file;
    long size;
    uint8_t *data;
    int result;

    if (!path || !info)
        return PIP_ERR_ARGUMENT;
    file = fopen(path, "rb");
    if (!file)
        return PIP_ERR_IO;
    if (fseek(file, 0, SEEK_END) || (size = ftell(file)) < 1 ||
        fseek(file, 0, SEEK_SET)) {
        fclose(file);
        return PIP_ERR_IO;
    }
    data = malloc((size_t)size);
    if (!data) {
        fclose(file);
        return PIP_ERR_IO;
    }
    if (fread(data, 1, (size_t)size, file) != (size_t)size) {
        free(data);
        fclose(file);
        return PIP_ERR_IO;
    }
    fclose(file);
    result = inspect_annex_b(data, (size_t)size, info);
    free(data);
    return result;
}

int pip_h264_self_test(void)
{
    static const uint8_t fixture[] = {
        0, 0, 0, 1, 0x67, 0x42, 0, 0x1f,
        0, 0, 1, 0x68, 0xce, 0x06,
        0, 0, 1, 0x65, 0x88, 0x84,
    };
    struct pip_h264_info info;

    if (inspect_annex_b(fixture, sizeof(fixture), &info) != PIP_OK ||
        info.nal_units != 3 || info.sps_units != 1 || info.pps_units != 1 ||
        info.idr_units != 1 || info.vcl_units != 1)
        return PIP_ERR_STATE;
    return PIP_OK;
}
