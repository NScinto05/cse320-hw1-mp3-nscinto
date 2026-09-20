#include "mp3_id3.h"
#include "mp3_sections.h"
#include "util.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

int mp3_has_id3v2(const uint8_t *data, size_t size)
{
    if (!data||size<10) return 0;
    return data[0] == 'I' &&
           data[1] == 'D' &&
           data[2] == '3';
}

int mp3_has_id3v1(const uint8_t *data, size_t size)
{
    size_t offset;
    if (!data||size<128) return 0;

    offset = size-128;

    return data[offset] == 'T' &&
           data[offset + 1] == 'A' &&
           data[offset + 2] == 'G';
}

size_t mp3_id3v2_total_size(const uint8_t *data, size_t size)
{

    uint32_t tag_payload_size;
    size_t total;

    if (!mp3_has_id3v2(data, size)) return 0;

    tag_payload_size = read_u32_syncsafe(data + 6);

    total = 10 + (size_t)tag_payload_size;

    if (total > size) return 0;

    return total;
}

size_t mp3_id3v1_offset(const uint8_t *data, size_t size)
{
    if (!mp3_has_id3v1(data, size)) return size;
    return size - 128;
}

size_t mp3_mpeg_audio_start(const uint8_t *data, size_t size)
{
    size_t start;
    mp3_frame_header_t header;

    if (!data || size < 4) return 0;

    if (mp3_has_id3v2(data, size)) {
        start = mp3_id3v2_total_size(data, size);

        if (!start || start >= size) return 0;

        if (size - start >= 4 && !mp3_parse_frame_header(data + start, &(mp3_frame_header_t){0})) 
            return start;

        for (size_t i = start; i + 4 <= size; i++) 
            if (!mp3_parse_frame_header(data + i, &header)) 
                return i;
        

        return 0;
    }

    for (size_t i = 0; i + 4 <= size; i++) 
        if (!mp3_parse_frame_header(data + i, &header)) 
            return i;
    

    return 0;
}

size_t mp3_mpeg_audio_end(const uint8_t *data, size_t size)
{
    if (!data) return 0;

    if (mp3_has_id3v1(data, size)) return size - 128;

    return size;
}

static void copy_id3v1_field(char *dst, size_t dst_size, const uint8_t *src, size_t src_size)
{
    size_t length;

    if (!dst || !dst_size ) return;

    length = 0;

    while (length < src_size && length + 1 < dst_size) {
        uint8_t c = src[length];

        if (c == '\0') break;

        length++;
    }

    while (length > 0 && src[length - 1] == ' ') length --;

    memcpy(dst, src, length);
    dst[length] = '\0';
}

static int valid_frame_id(const uint8_t *id)
{
    if (!id) return 0;

    for (int i = 0; i < 4; i++) {
        unsigned char c = id[i];

        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
    }

    return 1;
}

static char *ascii_fallback(const uint8_t *data, size_t size)
{
    size_t capacity;
    size_t out_len = 0;
    char *out;

    if (!data && size) return NULL;

    capacity = (size * 2) + 1;

    out = malloc(capacity);
    if (!out) return NULL;

    for (size_t i = 0; i < size; i++) {
        unsigned char c = data[i];

        if (c == '\0') break;

        if (isprint(c) || c == '\t') 
            out[out_len++] = (char)c;
        else 
            out[out_len++] = '.';

        if (out_len + 1 >= capacity) break;
        
    }

    out[out_len] = '\0';

    return out;
}

static char *decode_text_frame(const uint8_t *data, size_t size)
{
    unsigned int encoding;
    size_t start;
    size_t capacity;
    size_t out_len = 0;
    char *out;

    if (!data || !size) return strdup("");

    encoding = data[0];
    start = 1;

    if (encoding == 0 || encoding == 3) {
        size_t text_len = size - start;

        while (text_len > 0 && data[start + text_len - 1] == '\0') text_len--;

        out = malloc(text_len + 1);
        if (!out) return NULL;

        memcpy(out, data + start, text_len);
        out[text_len] = '\0';

        return out;
    }

    if (encoding == 1 || encoding == 2) {
        int big_endian = (encoding == 2);

        if (encoding == 1 && size - start >= 2) {
            if (data[start] == 0xFE && data[start + 1] == 0xFF) {
                big_endian = 1;
                start += 2;
            } else if (data[start] == 0xFF && data[start + 1] == 0xFE) {
                big_endian = 0;
                start += 2;
            }
        }

        capacity = ((size - start) / 2) + 1;

        out = malloc(capacity);
        if (!out) return NULL;

        for (size_t i = start; i + 1 < size; i += 2) {
            uint16_t value;

            if (big_endian) 
                value = ((uint16_t)data[i] << 8) | (uint16_t)data[i + 1];
            else
                value = ((uint16_t)data[i + 1] << 8) | (uint16_t)data[i];

            if (value == 0) break;

            if (value >= 32 && value <= 126) 
                out[out_len++] = (char)value;
           else 
                out[out_len++] = '?';
            
        }

        out[out_len] = '\0';
        return out;
    }

    return ascii_fallback(data + 1, size - 1);
}

static char *decode_comment_frame(const uint8_t *data, size_t size)
{
    unsigned int encoding;
    size_t pos;

    if (!data || !size) return strdup("");

    encoding = data[0];

    if (size < 4) return ascii_fallback(data, size);

    pos = 4;

    if (encoding == 0 || encoding == 3) {
        while (pos < size && data[pos] != '\0') pos++;

        if (pos < size) pos++;

        if (encoding == 3) {
            size_t remaining = size - pos;
            uint8_t *tmp = malloc(remaining + 1);
            char *result;

            if (!tmp) return NULL;

            tmp[0] = 3;

            if (remaining > 0) memcpy(tmp + 1, data + pos, remaining);

            result = decode_text_frame(tmp, remaining + 1);
            free(tmp);

            return result;
        }

        return ascii_fallback(data + pos, size - pos);
    }

    if (encoding == 1 || encoding == 2) {
        while (pos + 1 < size) {
            if (data[pos] == 0x00 && data[pos + 1] == 0x00) {
                pos += 2;
                break;
            }

            pos += 2;
        }

        if (pos > size) pos = size;

        if (pos < size) {
            size_t remaining = size - pos;
            uint8_t *tmp = malloc(remaining + 1);
            char *result;

            if (!tmp) return NULL;

            tmp[0] = (uint8_t)encoding;
            memcpy(tmp + 1, data + pos, remaining);

            result = decode_text_frame(tmp, remaining + 1);

            free(tmp);
            return result;
        }

        return strdup("");
    }

    return ascii_fallback(data + 4, size - 4);
}

int mp3_extract_metadata(const char *filename, mp3_metadata_t *out)
{
    uint8_t *data = NULL;
    size_t size = 0;

    if (!filename || !out) return -1;

    memset(out, 0, sizeof(*out));

    if (util_read_file(filename, &data, &size)) return -1;

    if (mp3_has_id3v2(data, size)) {
        size_t tag_end;
        size_t pos;
        size_t frame_capacity = 0;

        tag_end = mp3_id3v2_total_size(data, size);

        if (tag_end < 10 || tag_end > size) {
            free(data);
            return -1;
        }

        out->has_v2 = 1;
        out->v2.major = data[3];
        out->v2.minor = data[4];

        pos = 10;

        while (pos < tag_end) {
            uint32_t frame_size;
            size_t remaining;
            mp3_id3v2_frame_t *new_frames;
            mp3_id3v2_frame_t *frame;

            remaining = tag_end - pos;

            if (remaining < 10) {
                int all_zero = 1;

                for (size_t i = pos; i < tag_end; i++)
                    if (data[i]) {
                        all_zero = 0;
                        break;
                    }

                if (all_zero) break;

                free(data);
                mp3_free_metadata(out);
                return -1;
            }

            if (data[pos] == 0 &&
                data[pos + 1] == 0 &&
                data[pos + 2] == 0 &&
                data[pos + 3] == 0) {
                break;
            }

            if (!valid_frame_id(data + pos)) {
                free(data);
                mp3_free_metadata(out);
                return -1;
            }

            if (out->v2.major == 4) 
                frame_size = read_u32_syncsafe(data + pos + 4);
             else 
                frame_size = read_u32_be(data + pos + 4);

            if ((size_t)frame_size > remaining - 10) {
                free(data);
                mp3_free_metadata(out);
                return -1;
            }

            if (out->v2.frame_count == frame_capacity) {
                size_t new_capacity =
                    (frame_capacity == 0) ? 8 : frame_capacity * 2;

                new_frames = realloc(
                    out->v2.frames,
                    new_capacity * sizeof(mp3_id3v2_frame_t));

                if (!new_frames) {
                    free(data);
                    mp3_free_metadata(out);
                    return -1;
                }

                out->v2.frames = new_frames;
                frame_capacity = new_capacity;
            }

            frame = &out->v2.frames[out->v2.frame_count];

            memset(frame, 0, sizeof(*frame));

            memcpy(frame->frame_id, data + pos, 4);
            frame->frame_id[4] = '\0';

            if (!strcmp(frame->frame_id, "COMM")) 
                frame->value = decode_comment_frame(data + pos + 10, (size_t)frame_size);
            /* fix first char missing in PRIV category */
            else if (!strcmp(frame->frame_id, "PRIV"))
                frame->value = decode_text_frame(data + pos + 9, (size_t)frame_size);
            else 
                frame->value = decode_text_frame(data + pos + 10, (size_t)frame_size);
            

            if (!(frame->value)) {
                free(data);
                mp3_free_metadata(out);
                return -1;
            }

            out->v2.frame_count++;
            pos += 10 + (size_t)frame_size;
        }
    }

    if (mp3_has_id3v1(data, size)) {
        size_t offset = size - 128;

        out->has_v1 = 1;
        copy_id3v1_field(out->v1.title, sizeof(out->v1.title), data + offset + 3, 30);
        copy_id3v1_field(out->v1.artist, sizeof(out->v1.artist), data + offset + 33, 30);
        copy_id3v1_field(out->v1.album, sizeof(out->v1.album), data + offset + 63, 30);
        copy_id3v1_field(out->v1.year, sizeof(out->v1.year), data + offset + 93, 4);

        if (data[offset + 125] == 0) {
            copy_id3v1_field(out->v1.comment, sizeof(out->v1.comment), data + offset + 97, 28);
            out->v1.has_track = 1;
            out->v1.track = data[offset + 126];
        } else {
            copy_id3v1_field(out->v1.comment, sizeof(out->v1.comment), data + offset + 97, 30);
            out->v1.has_track = 0;
            out->v1.track = 0;
        }
        out->v1.genre = data[offset + 127];
    }
    free(data);
    if (!out->has_v2 && !out->has_v1) return -1;

    return 0;
}

void mp3_free_metadata(mp3_metadata_t *meta)
{
    if (!meta) return;

    if (meta->v2.frames) {
        for (size_t i = 0; i < meta->v2.frame_count; i++) {
            free(meta->v2.frames[i].value);
            meta->v2.frames[i].value = NULL;
        }
        free(meta->v2.frames);
    }

    memset(meta, 0, sizeof(*meta));
}

const char *mp3_id3v1_genre_name(uint8_t genre)
{
    static const char *const genres[] = {
        "Blues",
        "Classic Rock",
        "Country",
        "Dance",
        "Disco",
        "Funk",
        "Grunge",
        "Hip-Hop",
        "Jazz",
        "Metal",
        "New Age",
        "Oldies",
        "Other",
        "Pop",
        "R&B",
        "Rap",
        "Reggae",
        "Rock",
        "Techno",
        "Industrial",
        "Alternative",
        "Ska",
        "Death Metal",
        "Pranks",
        "Soundtrack",
        "Euro-Techno",
        "Ambient",
        "Trip-Hop",
        "Vocal",
        "Jazz+Funk",
        "Fusion",
        "Trance",
        "Classical",
        "Instrumental",
        "Acid",
        "House",
        "Game",
        "Sound Clip",
        "Gospel",
        "Noise",
        "AlternRock",
        "Bass",
        "Soul",
        "Punk",
        "Space",
        "Meditative",
        "Instrumental Pop",
        "Instrumental Rock",
        "Ethnic",
        "Gothic",
        "Darkwave",
        "Techno-Industrial",
        "Electronic",
        "Pop-Folk",
        "Eurodance",
        "Dream",
        "Southern Rock",
        "Comedy",
        "Cult",
        "Gangsta",
        "Top 40",
        "Christian Rap",
        "Pop/Funk",
        "Jungle",
        "Native US",
        "Cabaret",
        "New Wave",
        "Psychadelic",
        "Rave",
        "Showtunes",
        "Trailer",
        "Lo-Fi",
        "Tribal",
        "Acid Punk",
        "Acid Jazz",
        "Polka",
        "Retro",
        "Musical",
        "Rock & Roll",
        "Hard Rock",
        "Folk",
        "Folk-Rock",
        "National Folk",
        "Swing",
        "Fast Fusion",
        "Bebob",
        "Latin",
        "Revival",
        "Celtic",
        "Bluegrass",
        "Avantgarde",
        "Gothic Rock",
        "Progressive Rock",
        "Psychedelic Rock",
        "Symphonic Rock",
        "Slow Rock",
        "Big Band",
        "Chorus",
        "Easy Listening",
        "Acoustic",
        "Humour",
        "Speech",
        "Chanson",
        "Opera",
        "Chamber Music",
        "Sonata",
        "Symphony",
        "Booty Bass",
        "Primus",
        "Porn Groove",
        "Satire",
        "Slow Jam",
        "Club",
        "Tango",
        "Samba",
        "Folklore",
        "Ballad",
        "Power Ballad",
        "Rhythmic Soul",
        "Freestyle",
        "Duet",
        "Punk Rock",
        "Drum Solo",
        "A capella",
        "Euro-House",
        "Dance Hall",
        "Goa",
        "Drum & Bass",
        "Club-House",
        "Hardcore",
        "Terror",
        "Indie",
        "BritPop",
        "Negerpunk",
        "Polsk Punk",
        "Beat",
        "Christian Gangsta Rap",
        "Heavy Metal",
        "Black Metal",
        "Crossover",
        "Contemporary Christian",
        "Christian Rock",
        "Merengue",
        "Salsa",
        "Thrash Metal",
        "Anime",
        "JPop",
        "Synthpop",
        "Christmas",
        "Art Rock",
        "Baroque",
        "Bhangra",
        "Big Beat",
        "Breakbeat",
        "Chillout",
        "Downtempo",
        "Dub",
        "EBM",
        "Eclectic",
        "Electro",
        "Electroclash",
        "Emo",
        "Garage",
        "Illbient",
        "Industro-Gothic",
        "Jam Band",
        "Krautrock",
        "Leftfield",
        "Lounge",
        "Math Rock",
        "New Romantic",
        "Nu-Breakz",
        "Post-Punk",
        "Post-Rock",
        "Psytrance",
        "Shoegaze",
        "Space Rock",
        "Trop Rock",
        "World Music",
        "Neoclassical",
        "Audiobook",
        "Audio Theatre",
        "Neue Deutsche Welle",
        "Podcast",
        "Indie-Rock",
        "G-Funk",
        "Dubstep",
        "Garage Rock",
        "Psybient"
    };

    size_t count = sizeof(genres) / sizeof(genres[0]);

    if ((size_t)genre >= count) {
        return "Unknown";
    }

    return genres[genre];
}
