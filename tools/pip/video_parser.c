#include "pip.h"

#include <stdio.h>
#include <string.h>

void pip_h264_parser_init(struct pip_h264_parser *parser)
{
    memset(parser, 0, sizeof(*parser));
}

int pip_h264_parser_feed(struct pip_h264_parser *parser, const uint8_t *data,
                         size_t bytes)
{
    size_t cursor;

    if (!parser || (!data && bytes))
        return PIP_ERR_ARGUMENT;
    for (cursor = 0; cursor < bytes; cursor++) {
        uint8_t byte = data[cursor];
        uint8_t type;

        parser->info.bytes++;
        if (parser->expecting_nal_header) {
            if (byte == 0)
                return PIP_ERR_FORMAT;
            type = byte & 0x1f;
            if (!type || type > 23)
                return PIP_ERR_FORMAT;
            parser->info.nal_units++;
            if (type >= 1 && type <= 5)
                parser->info.vcl_units++;
            if (type == 5)
                parser->info.idr_units++;
            if (type == 7)
                parser->info.sps_units++;
            if (type == 8)
                parser->info.pps_units++;
            parser->expecting_nal_header = 0;
            parser->zero_bytes = 0;
            continue;
        }
        if (byte == 0) {
            if (parser->zero_bytes < 3)
                parser->zero_bytes++;
        } else if (byte == 1 && parser->zero_bytes >= 2) {
            parser->saw_start_code = 1;
            parser->expecting_nal_header = 1;
            parser->zero_bytes = 0;
        } else {
            parser->zero_bytes = 0;
        }
    }
    return PIP_OK;
}

int pip_h264_parser_finish(const struct pip_h264_parser *parser,
                           struct pip_h264_info *info)
{
    if (!parser || !info)
        return PIP_ERR_ARGUMENT;
    if (!parser->saw_start_code || parser->expecting_nal_header)
        return PIP_ERR_FORMAT;
    *info = parser->info;
    return PIP_OK;
}

int pip_h264_inspect_file(const char *path, struct pip_h264_info *info)
{
    FILE *file;
    uint8_t data[4096];
    size_t count;
    struct pip_h264_parser parser;
    int result = PIP_OK;

    if (!path || !info)
        return PIP_ERR_ARGUMENT;
    file = fopen(path, "rb");
    if (!file)
        return PIP_ERR_IO;
    pip_h264_parser_init(&parser);
    while ((count = fread(data, 1, sizeof(data), file)) != 0) {
        result = pip_h264_parser_feed(&parser, data, count);
        if (result != PIP_OK)
            break;
    }
    if (ferror(file) && result == PIP_OK)
        result = PIP_ERR_IO;
    fclose(file);
    if (result == PIP_OK)
        result = pip_h264_parser_finish(&parser, info);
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
    struct pip_h264_parser parser;
    size_t split;

    for (split = 1; split < sizeof(fixture); split++) {
        pip_h264_parser_init(&parser);
        if (pip_h264_parser_feed(&parser, fixture, split) != PIP_OK ||
            pip_h264_parser_feed(&parser, fixture + split, sizeof(fixture) - split) != PIP_OK ||
            pip_h264_parser_finish(&parser, &info) != PIP_OK ||
            info.nal_units != 3 || info.sps_units != 1 || info.pps_units != 1 ||
            info.idr_units != 1 || info.vcl_units != 1)
            return PIP_ERR_STATE;
    }
    pip_h264_parser_init(&parser);
    if (pip_h264_parser_feed(&parser, fixture, 3) != PIP_OK ||
        pip_h264_parser_finish(&parser, &info) != PIP_ERR_FORMAT)
        return PIP_ERR_STATE;
    pip_h264_parser_init(&parser);
    if (pip_h264_parser_feed(&parser, fixture, 4) != PIP_OK ||
        pip_h264_parser_finish(&parser, &info) != PIP_ERR_FORMAT)
        return PIP_ERR_STATE;
    pip_h264_parser_init(&parser);
    if (pip_h264_parser_feed(&parser, (const uint8_t[]){0, 0, 1, 0}, 4) != PIP_ERR_FORMAT)
        return PIP_ERR_STATE;
    return PIP_OK;
}
