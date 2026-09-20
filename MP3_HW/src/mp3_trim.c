#include "mp3_trim.h"
#include "mp3_codec.h"
#include "mp3_id3.h"
#include "util.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static int load_pcm(const char *path, uint8_t **file_data, size_t *file_size, 
        size_t *mpeg_start, size_t *mpeg_end, mp3_pcm_buffer_t *pcm)
{
    size_t start;
    size_t end;

    if (!path || !file_data || !file_size || !mpeg_start || !mpeg_end || !pcm ) return -1;

    *file_data = NULL;
    *file_size = 0;
    *mpeg_start = 0;
    *mpeg_end = 0;

    memset(pcm, 0, sizeof(*pcm));

    if (util_read_file(path, file_data, file_size)) return -1;

    start = mp3_mpeg_audio_start(*file_data, *file_size);
    end = mp3_mpeg_audio_end(*file_data, *file_size);

    if (start >= *file_size || end > *file_size || start >= end) {
        free(*file_data);
        *file_data = NULL;
        *file_size = 0;
        return -1;
    }

    if (mp3_codec_decode(*file_data + start, end - start, pcm)) {
        free(*file_data);
        *file_data = NULL;
        *file_size = 0;
        return -1;
    }

    if (!(pcm->samples) || !(pcm->sample_count) || pcm->channels < 1 ||
        pcm->channels > 2 || pcm->sample_rate_hz <= 0 || (pcm->sample_count % (size_t)pcm->channels)) {
        mp3_codec_free_pcm(pcm);
        free(*file_data);
        *file_data = NULL;
        *file_size = 0;
        return -1;
    }

    *mpeg_start = start;
    *mpeg_end = end;

    return 0;
}

static int seconds_to_frame(double seconds, int sample_rate_hz, size_t *out_frame)
{
    double frames;

    if (!out_frame || sample_rate_hz <= 0 || seconds != seconds || seconds < 0.0) return -1;

    frames = seconds * (double)sample_rate_hz;

    if (frames < 0.0 || frames > (double)SIZE_MAX) return -1;

    *out_frame = (size_t)frames;
    return 0;
}

static int write_audio_result(const char *output_path, const uint8_t *original, size_t original_size,
        size_t mpeg_start, size_t mpeg_end, const uint8_t *new_mpeg, size_t new_mpeg_size)
{
    size_t prefix_size;
    size_t suffix_size;
    size_t output_size;
    size_t pos;
    uint8_t *output;

    if (!output_path || !original ||
        mpeg_start > mpeg_end ||
        mpeg_end > original_size ||
        (!new_mpeg && new_mpeg_size )) 
            return -1;

    prefix_size = mpeg_start;
    suffix_size = original_size - mpeg_end;

    if (prefix_size > SIZE_MAX - new_mpeg_size) return -1;

    output_size = prefix_size + new_mpeg_size;

    if (output_size > SIZE_MAX - suffix_size) return -1;

    output_size += suffix_size;

    output = malloc(output_size == 0 ? 1 : output_size);
    if (!output) return -1;

    pos = 0;

    if (prefix_size > 0) {
        memcpy(output + pos, original, prefix_size);
        pos += prefix_size;
    }

    if (new_mpeg_size > 0) {
        memcpy(output + pos, new_mpeg, new_mpeg_size);
        pos += new_mpeg_size;
    }

    if (suffix_size > 0) {
        memcpy(output + pos, original + mpeg_end, suffix_size);
        pos += suffix_size;
    }

    if (pos != output_size || util_write_file(output_path, output, output_size)) {
        free(output);
        return -1;
    }

    free(output);
    return 0;
}

int mp3_get_duration(const char *path, double *out_seconds)
{
    uint8_t *file_data = NULL;
    size_t file_size = 0;
    size_t mpeg_start = 0;
    size_t mpeg_end = 0;
    mp3_pcm_buffer_t pcm;
    size_t frame_count;
    int result = -1;

    if (!path || !out_seconds ) return -1;

    if (load_pcm(path, &file_data, &file_size, &mpeg_start, &mpeg_end, &pcm)) return -1;

    (void)file_size;
    (void)mpeg_start;
    (void)mpeg_end;

    frame_count = pcm.sample_count / (size_t)pcm.channels;

    *out_seconds = (double)frame_count / (double)pcm.sample_rate_hz;

    result = 0;

    mp3_codec_free_pcm(&pcm);
    free(file_data);

    return result;

}

int mp3_get_loudest_timestamp(const char *path, double *out_seconds)
{
    uint8_t *file_data = NULL;
    size_t file_size = 0;
    size_t mpeg_start = 0;
    size_t mpeg_end = 0;
    mp3_pcm_buffer_t pcm;
    size_t frame_count;
    size_t loudest_frame = 0;
    int32_t loudest_peak = -1;

    if (!path || !out_seconds ) return -1;

    if (load_pcm(path, &file_data, &file_size, &mpeg_start, &mpeg_end, &pcm)) return -1;

    (void)file_size;
    (void)mpeg_start;
    (void)mpeg_end;

    frame_count = pcm.sample_count / (size_t)pcm.channels;

    for (size_t frame = 0; frame < frame_count; frame++) {
        int32_t peak = 0;

        for (int channel = 0; channel < pcm.channels; channel++) {
            int16_t sample = pcm.samples[frame * (size_t)pcm.channels + (size_t)channel];

            int32_t value = (int32_t)sample;

            if (value < 0) value = -value;

            if (value > peak) peak = value;
        }

        if (peak > loudest_peak) {
            loudest_peak = peak;
            loudest_frame = frame;
        }
    }

    if (loudest_peak < 0) {
        mp3_codec_free_pcm(&pcm);
        free(file_data);
        return -1;
    }

    *out_seconds = (double)loudest_frame / (double)pcm.sample_rate_hz;

    mp3_codec_free_pcm(&pcm);
    free(file_data);

    return 0;
}

int mp3_trim_audio(const char *input_path, double start_sec, double end_sec, const char *output_path)
{
    uint8_t *file_data = NULL;
    size_t file_size = 0;
    size_t mpeg_start = 0;
    size_t mpeg_end = 0;
    mp3_pcm_buffer_t pcm;

    size_t total_frames;
    size_t start_frame;
    size_t end_frame;
    size_t selected_frames;
    size_t selected_samples;
    size_t sample_offset;
    size_t sample_count_bytes;

    mp3_pcm_buffer_t trimmed_pcm;

    uint8_t *encoded = NULL;
    size_t encoded_size = 0;

    int result = -1;

    if (!input_path || !output_path ) return -1;

    if (start_sec < 0.0 || end_sec != end_sec || start_sec != start_sec || end_sec <= start_sec) return -1;

    if (load_pcm(input_path, &file_data, &file_size, &mpeg_start, &mpeg_end, &pcm)) return -1;

    total_frames = pcm.sample_count / (size_t)pcm.channels;

    if (seconds_to_frame(start_sec, pcm.sample_rate_hz, &start_frame) || 
            seconds_to_frame(end_sec, pcm.sample_rate_hz, &end_frame)) 
        goto cleanup;

    if (start_frame > total_frames ||
            end_frame > total_frames ||
            start_frame >= end_frame) 
        goto cleanup;
    

    selected_frames = end_frame - start_frame;

    if (selected_frames > SIZE_MAX / (size_t)pcm.channels) 
        goto cleanup;
    

    selected_samples = selected_frames * (size_t)pcm.channels;

    if (selected_samples > SIZE_MAX / sizeof(int16_t)) 
        goto cleanup;

    sample_offset = start_frame * (size_t)pcm.channels;

    if (sample_offset > pcm.sample_count || selected_samples > pcm.sample_count - sample_offset) 
        goto cleanup;
    

    memset(&trimmed_pcm, 0, sizeof(trimmed_pcm));

    sample_count_bytes = selected_samples * sizeof(int16_t);

    trimmed_pcm.samples = malloc(sample_count_bytes == 0 ? 1 : sample_count_bytes);

    if (!trimmed_pcm.samples) 
        goto cleanup;
    

    memcpy(trimmed_pcm.samples, pcm.samples + sample_offset, sample_count_bytes);

    trimmed_pcm.sample_count = selected_samples;
    trimmed_pcm.channels = pcm.channels;
    trimmed_pcm.sample_rate_hz = pcm.sample_rate_hz;
    trimmed_pcm.bitrate_kbps = pcm.bitrate_kbps;

    if (mp3_codec_encode(&trimmed_pcm, &encoded, &encoded_size)) 
        goto cleanup_trimmed;

    if (write_audio_result(output_path, file_data, file_size, mpeg_start, mpeg_end, encoded, encoded_size))
        goto cleanup_trimmed;
    

    result = 0;

cleanup_trimmed:
    free(trimmed_pcm.samples);
    free(encoded);

cleanup:
    mp3_codec_free_pcm(&pcm);
    free(file_data);

    return result;
}
