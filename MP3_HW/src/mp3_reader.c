#include "mp3_reader.h"
#include "mp3_id3.h"
#include "mp3_sections.h"
#include "util.h"
#include <stdlib.h>
#include <string.h>

FILE *mp3_open(const char *path)
{
    if(!path) return NULL;
    return fopen(path,"rb");
}

/* manage section array */
static int append_section(mp3_section_t **sections, size_t *count, size_t *capacity, const char *type,
    const char *id, size_t offset, uint32_t length, const uint8_t *data)
{
    mp3_section_t *new_sections;
    mp3_section_t *section;

    if (!sections || !count || !capacity || !type || !data ) return -1;

    if (*count == *capacity) {
        size_t new_capacity = (*capacity == 0) ? 16 : (*capacity * 2);

        new_sections = realloc(*sections, new_capacity * sizeof(mp3_section_t));
        if (!new_sections ) return -1;

        *sections = new_sections;
        *capacity = new_capacity;
    }

    section = &(*sections)[*count];

    memset(section, 0, sizeof(*section));

    section->offset = offset;
    section->length = length;

    strncpy(section->type, type, sizeof(section->type) - 1);
    section->type[sizeof(section->type) - 1] = '\0';

    if (id) {
        strncpy(section->id, id, sizeof(section->id) - 1);
        section->id[sizeof(section->id) - 1] = '\0';
    }

    if (length > 0) {
        section->data = malloc(length);
        if (!(section->data)) return -1;

        memcpy(section->data, data, length);
    }

    (*count)++;

    return 0;
}

int mp3_summary(const char *filename, mp3_section_t **out_summary, size_t *out_count)
{
    uint8_t *data = NULL;
    size_t size = 0;
    size_t cursor = 0;
    size_t mpeg_start;
    size_t mpeg_end;
    size_t count = 0;
    size_t capacity = 0;
    mp3_section_t *sections = NULL;

    if (!filename||!out_summary||!out_count) return -1;

    *out_summary = NULL;
    *out_count = 0;

    if (util_read_file(filename, &data, &size)) return -1;

    if (mp3_has_id3v2(data, size)) {
        size_t tag_size = mp3_id3v2_total_size(data, size);

        if (tag_size < 10 || tag_size > size) {
            free(data);
            return -1;
        }

        if (append_section(&sections, &count, &capacity, "ID3H", NULL, 0, 10, data)) goto fail; 

        cursor = 10;

        while (cursor < tag_size) {
            uint32_t frame_length;
            size_t remaining;
            char frame_id[5];
            int i;

            /*
             * Remaining bytes that are all zero represent ID3 padding.
             */
            remaining = tag_size - cursor;

            if (!remaining) break;

            if (remaining < 10) goto fail;

            if (data[cursor] == 0 && data[cursor + 1] == 0 &&
                data[cursor + 2] == 0 && data[cursor + 3] == 0) break;

            memcpy(frame_id, data + cursor, 4);
            frame_id[4] = '\0';

            for (i = 0; i < 4; i++) {
                unsigned char c = (unsigned char)frame_id[i];

                if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) goto fail;
            }

            if (data[3] == 4) 
                frame_length = read_u32_syncsafe(data + cursor + 4);
            else 
                frame_length = read_u32_be(data + cursor + 4);

            if ((size_t)frame_length > remaining - 10) goto fail;

            if (append_section(&sections, &count, &capacity, "ID3F", frame_id,
                        cursor, frame_length, data + cursor + 10)) goto fail;

            cursor += 10 + (size_t)frame_length;
        }
    }

    mpeg_start = mp3_mpeg_audio_start(data, size);
    mpeg_end = mp3_mpeg_audio_end(data, size);

    if (mpeg_start >= size || mpeg_start >= mpeg_end) goto fail;

    cursor = mpeg_start;

    while (cursor < mpeg_end) {
        mp3_frame_header_t header;

        if (mpeg_end - cursor < 4) goto fail;

        if (mp3_parse_frame_header(data + cursor, &header) != 0) goto fail;

        if (header.frame_size == 0 || header.frame_size > mpeg_end - cursor) goto fail;

        if (append_section(&sections, &count, &capacity, "MPEG", NULL,
                cursor, (uint32_t)header.frame_size, data + cursor) != 0) goto fail;

        cursor += header.frame_size;
    }

    if (mp3_has_id3v1(data, size)) {
        size_t offset = mp3_id3v1_offset(data, size);

        if (offset < mpeg_end || offset + 128 > size) goto fail;

        if (append_section(&sections, &count, &capacity, "ID3V1", NULL,
                           offset, 128, data + offset)) goto fail;
    }

    free(data);

    if (!count) {
        free(sections);
        return -1;
    }

    *out_summary = sections;
    *out_count = count;

    return 0;

fail:
    free(data);
    mp3_free_sections(sections, count);
    return -1;
}

int mp3_extract_frame_header(const char *filename, mp3_frame_header_t *out)
{
    uint8_t *data = NULL;
    size_t size = 0;
    size_t start;

    if (!filename||!out) return -1;

    if (util_read_file(filename, &data, &size)) return -1;

    start = mp3_mpeg_audio_start(data, size);

    if (start >= size || size - start < 4) {
        free(data);
        return -1;
    }

    if (mp3_parse_frame_header(data + start, out)) {
        free(data);
        return -1;
    }

    free(data);
    return 0;
}
void mp3_free_section(mp3_section_t *sec) {
    if (!sec) return;
    free(sec->data);
    sec->data = NULL;
}

void mp3_free_sections(mp3_section_t *sections, size_t count)
{
    if (!sections) return;
    size_t i;
    for(i = 0; i < count; ++i) mp3_free_section(&sections[i]);
    free(sections);
}
