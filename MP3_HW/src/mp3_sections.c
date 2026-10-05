#include "mp3_sections.h"

const char *mp3_mpeg_version_str(int version)
{
    switch (version) {
        case 3:
            return "MPEG 1";
        case 2:
            return "MPEG 2";
        case 0:
            return "MPEG 2.5";
        default:
            return "Reserved";
    }
}

const char *mp3_layer_str(int layer)
{
    switch (layer) {
        case 3:
            return "Layer I";
        case 2:
            return "Layer II";
        case 1:
            return "Layer III";
        default:
            return "Reserved";
    }
}

const char *mp3_channel_mode_str(int mode)
{
    switch (mode) {
        case 0:
            return "Stereo";
        case 1:
            return "Joint Stereo";
        case 2:
            return "Dual Channel";
        case 3:
            return "Mono";
            //return "Single Channel";
        default:
            return "Unknown";
    }
}

const char *mp3_emphasis_str(int emphasis)
{
    switch (emphasis) {
        case 0:
            return "none";
        case 1:
            return "50/15 ms";
        case 2:
            return "reserved";
        case 3:
            return "CCITT J.17";
        default:
            return "unknown";
    }
}

int mp3_is_sync(const uint8_t *buf)
{
    if (!buf) return 0;
    return buf[0] == 0xFF && (buf[1] & 0xE0) == 0xE0;
}

static int bitrate_from_index(int version, int idx)
{
    static const int mpeg1_bitrates[16] = {
        0,   32,  40,  48,
        56,  64,  80,  96,
        112, 128, 160, 192,
        224, 256, 320, 0
    };

    static const int mpeg2_bitrates[16] = {
        0,  8,  16,  24,
        32, 40,  48,  56,
        64, 80,  96, 112,
        128, 144, 160, 0
    };

    if (idx < 0 || idx > 15) return 0;

    if (version == 3) return mpeg1_bitrates[idx];

    if (version == 2 || version == 0) return mpeg2_bitrates[idx];

    return 0;
}

static int sample_rate_from_index(int version, int idx)
{
    static const int base_rates[3] = {
        44100,
        48000,
        32000
    };

    if (version != 3 && version != 2 && version != 0) return 0;
    if (idx < 0 || idx > 2) return 0;

    if (version == 3) return base_rates[idx];
    if (version == 2) return base_rates[idx] / 2;

    return base_rates[idx] / 4;
}

int mp3_parse_frame_header(const uint8_t *buf, mp3_frame_header_t *out)
{
    int version_bits;
    int layer_bits;
    int bitrate_index;
    int sample_rate_index;
    int bitrate;
    int sample_rate;
    int protection;
    int padding;

    if (!buf||!out) return -1;

    if (!mp3_is_sync(buf)) return -1;

    version_bits = (buf[1] >> 3) & 0x03;
    layer_bits = (buf[1] >> 1) & 0x03;
    protection = buf[1] & 0x01;

    if (version_bits == 1) return -1;

    if (layer_bits != 1) return -1;

    bitrate_index = (buf[2] >> 4) & 0x0F;
    sample_rate_index = (buf[2] >> 2) & 0x03;
    padding = (buf[2] >> 1) & 0x01;

    bitrate = bitrate_from_index(version_bits, bitrate_index);
    sample_rate = sample_rate_from_index(version_bits, sample_rate_index);

    if (bitrate <= 0 || sample_rate <= 0) return -1;

    out->mpeg_version = version_bits;
    out->layer = layer_bits;
    out->protection = protection;
    out->bitrate_kbps = bitrate;
    out->sample_rate_hz = sample_rate;
    out->padding = padding;
    out->private_bit = buf[2] & 0x01;
    out->channel_mode = (buf[3] >> 6) & 0x03;
    out->mode_extension = (buf[3] >> 4) & 0x03;
    out->copyright = (buf[3] >> 3) & 0x01;
    out->original = (buf[3] >> 2) & 0x01;
    out->emphasis = buf[3] & 0x03;

    if (version_bits == 3) {
        out->frame_size =
            (size_t)((144ULL * (uint64_t)bitrate * 1000ULL) /
                     (uint64_t)sample_rate)
            + (size_t)padding;
    } else {
        out->frame_size =
            (size_t)((72ULL * (uint64_t)bitrate * 1000ULL) /
                     (uint64_t)sample_rate)
            + (size_t)padding;
    }

    if (out->frame_size < 4) return -1;

    return 0;
}
