#include "mp3_overlay.h"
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
        return -1;
    }

    if (mp3_codec_decode(*file_data + start, end - start, pcm)) {
        free(*file_data);
        *file_data = NULL;
        return -1;
    }

    if (!(pcm->samples) || !(pcm->sample_count) || (pcm->channels != 1 && pcm->channels != 2) ||
        pcm->sample_rate_hz <= 0 || (pcm->sample_count % (size_t)pcm->channels)) {
        mp3_codec_free_pcm(pcm);
        free(*file_data);
        *file_data = NULL;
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

    if (frames > (double)SIZE_MAX) return -1;

    *out_frame = (size_t)frames;
    return 0;
}

static int resample_pcm(const mp3_pcm_buffer_t *src, int dst_rate, int16_t **out_samples, 
        size_t *out_frames)
{
    size_t src_frames;
    size_t dst_frames;
    size_t sample_count;
    int16_t *samples;

    if (!src || !out_samples || !out_frames || !(src->samples) || src->channels < 1 ||
        src->channels > 2 || !(src->sample_count) || (src->sample_count % (size_t)src->channels) ||
        src->sample_rate_hz <= 0 || dst_rate <= 0) return -1;

    *out_samples = NULL;
    *out_frames = 0;

    src_frames = src->sample_count / (size_t)src->channels;

    if (src->sample_rate_hz == dst_rate) {
        if (src->sample_count > SIZE_MAX / sizeof(int16_t)) return -1;

        samples = malloc(src->sample_count * sizeof(int16_t));

        if (!samples ) return -1;
        
        memcpy(samples, src->samples, src->sample_count * sizeof(int16_t));

        *out_samples = samples;
        *out_frames = src_frames;

        return 0;
    }

    {
        double target = (double)src_frames * (double)dst_rate / (double)src->sample_rate_hz;

        if (target < 1.0) target = 1.0;

        if (target > (double)SIZE_MAX) return -1;

        dst_frames = (size_t)target;
    }

    if (!dst_frames) return -1;

    if (dst_frames > SIZE_MAX / (size_t)src->channels) return -1;

    sample_count = dst_frames * (size_t)src->channels;

    if (sample_count > SIZE_MAX / sizeof(int16_t)) return -1;

    samples = malloc(sample_count * sizeof(int16_t));

    if (!samples) return -1;

    for (size_t i = 0; i < dst_frames; i++) {
        double source_position;
        size_t left;
        size_t right;
        double fraction;

        if (dst_frames == 1 || src_frames == 1) {
            left = 0;
            right = 0;
            fraction = 0.0;
        } else {
            source_position = (double)i * (double)(src_frames - 1) / (double)(dst_frames - 1);

            left = (size_t)source_position;

            if (left >= src_frames - 1) {
                left = src_frames - 1;
                right = left;
                fraction = 0.0;
            } else {
                right = left + 1;
                fraction = source_position - (double)left;
            }
        }

        for (int channel = 0; channel < src->channels; channel++) {
            int16_t a = src->samples[left * (size_t)src->channels + (size_t)channel];

            int16_t b = src->samples[right * (size_t)src->channels + (size_t)channel];

            double value = (double)a + ((double)b - (double)a) * fraction;

            /* clamp */
            if (value > 32767.0) 
                value = 32767.0;
            else if (value < -32768.0) 
                value = -32768.0;

            samples[i * (size_t)src->channels + (size_t)channel] = (int16_t)value;
        }
    }

    *out_samples = samples;
    *out_frames = dst_frames;

    return 0;
}

static int convert_channels(const int16_t *src, size_t frames, 
        int src_channels, int dst_channels, int16_t **out_samples)
{
    size_t sample_count;
    int16_t *dst;

    if (!src || !out_samples || !frames || 
            (src_channels != 1 && src_channels != 2) || (dst_channels != 1 && dst_channels != 2)) 
        return -1;
    

    *out_samples = NULL;

    if (src_channels == dst_channels) {
        if (frames > SIZE_MAX / (size_t)src_channels) return -1;

        sample_count = frames * (size_t)src_channels;

        if (sample_count > SIZE_MAX / sizeof(int16_t)) return -1;

        dst = malloc(sample_count * sizeof(int16_t));
        if (!dst) return -1;

        memcpy(dst, src, sample_count * sizeof(int16_t));
        *out_samples = dst;
        return 0;
    }

    if (frames > SIZE_MAX / (size_t)dst_channels) return -1;

    sample_count = frames * (size_t)dst_channels;

    if (sample_count > SIZE_MAX / sizeof(int16_t)) return -1;

    dst = malloc(sample_count * sizeof(int16_t));
    if (!dst) return -1;

    if (src_channels == 1 && dst_channels == 2) {
        for (size_t i = 0; i < frames; i++) {
            int16_t sample = src[i];

            dst[i * 2] = sample;
            dst[i * 2 + 1] = sample;
        }
    } else {
        for (size_t i = 0; i < frames; i++) {
            int32_t left = src[i * 2];
            int32_t right = src[i * 2 + 1];

            dst[i] = (int16_t)((left + right) / 2);
        }
    }

    *out_samples = dst;
    return 0;
}

static int write_result(const char *output_path, const uint8_t *base_file, size_t base_size, 
        size_t mpeg_start, size_t mpeg_end, const uint8_t *mpeg, size_t mpeg_size)
{
    size_t prefix_size;
    size_t suffix_size;
    size_t output_size;
    size_t offset;
    uint8_t *output;

    if (!output_path || !base_file || mpeg_start > mpeg_end || mpeg_end > base_size ||
            (!mpeg && mpeg_size )) return -1;

    prefix_size = mpeg_start;
    suffix_size = base_size - mpeg_end;

    if (prefix_size > SIZE_MAX - mpeg_size) return -1;

    output_size = prefix_size + mpeg_size;

    if (output_size > SIZE_MAX - suffix_size) return -1;

    output_size += suffix_size;

    output = malloc(output_size == 0 ? 1 : output_size);

    if (!output ) return -1;

    offset = 0;

    if (prefix_size > 0) {
        memcpy(output, base_file, prefix_size);
        offset += prefix_size;
    }

    if (mpeg_size > 0) {
        memcpy(output + offset, mpeg, mpeg_size);
        offset += mpeg_size;
    }

    if (suffix_size > 0) {
        memcpy(output + offset, base_file + mpeg_end, suffix_size);
        offset += suffix_size;
    }

    if (offset != output_size || util_write_file(output_path, output, output_size)) {
        free(output);
        return -1;
    }

    free(output);
    return 0;
}

int mp3_overlay_audio(const char *base_path, const char *overlay_path, double start_sec,
                      const char *output_path)
{
    uint8_t *base_file = NULL;
    size_t base_size = 0;
    size_t base_mpeg_start = 0;
    size_t base_mpeg_end = 0;

    uint8_t *overlay_file = NULL;
    size_t overlay_size = 0;
    size_t overlay_mpeg_start = 0;
    size_t overlay_mpeg_end = 0;

    mp3_pcm_buffer_t base_pcm;
    mp3_pcm_buffer_t overlay_pcm;

    size_t base_frames;
    size_t start_frame;

    int16_t *resampled_samples = NULL;
    size_t resampled_frames = 0;

    int16_t *converted_samples = NULL;

    size_t replacement_frames;
    size_t base_after;
    size_t skipped_base_frames;
    size_t output_frames;
    size_t output_samples;

    int16_t *output_pcm_samples = NULL;
    mp3_pcm_buffer_t output_pcm;

    uint8_t *encoded = NULL;
    size_t encoded_size = 0;

    int result = -1;

    if (!base_path || !overlay_path || !output_path ) return -1;

    if (start_sec < 0.0 || start_sec != start_sec) return -1;

    memset(&base_pcm, 0, sizeof(base_pcm));
    memset(&overlay_pcm, 0, sizeof(overlay_pcm));
    memset(&output_pcm, 0, sizeof(output_pcm));

    if (load_pcm(base_path, &base_file, &base_size, &base_mpeg_start, &base_mpeg_end, &base_pcm)) 
        return -1;

    if (load_pcm(overlay_path, &overlay_file, &overlay_size, &overlay_mpeg_start,
                 &overlay_mpeg_end, &overlay_pcm)) goto cleanup;

    (void)overlay_file;
    (void)overlay_size;
    (void)overlay_mpeg_start;
    (void)overlay_mpeg_end;

    base_frames = base_pcm.sample_count / (size_t)base_pcm.channels;

    if (seconds_to_frame(start_sec, base_pcm.sample_rate_hz, &start_frame)) goto cleanup;

    if (start_frame > base_frames) goto cleanup;

    if (resample_pcm(&overlay_pcm, base_pcm.sample_rate_hz, &resampled_samples, &resampled_frames))
        goto cleanup;

    if (convert_channels(resampled_samples, resampled_frames, overlay_pcm.channels, 
                base_pcm.channels, &converted_samples)) goto cleanup;

    replacement_frames = resampled_frames;

    base_after = base_frames - start_frame;

    if (replacement_frames < base_after) 
        skipped_base_frames = replacement_frames;
    else 
        skipped_base_frames = base_after;
    

    if (start_frame > SIZE_MAX - replacement_frames) goto cleanup;

    output_frames = start_frame + replacement_frames;

    if (base_after - skipped_base_frames > SIZE_MAX - output_frames) goto cleanup;

    output_frames += base_after - skipped_base_frames;

    if (output_frames == 0 || output_frames > SIZE_MAX / (size_t)base_pcm.channels) goto cleanup;

    output_samples = output_frames * (size_t)base_pcm.channels;

    if (output_samples > SIZE_MAX / sizeof(int16_t)) goto cleanup;

    output_pcm_samples = malloc(output_samples * sizeof(int16_t));

    if (!output_pcm_samples) goto cleanup;

    if (start_frame > 0) 
        memcpy(output_pcm_samples, base_pcm.samples, 
                start_frame * (size_t)base_pcm.channels * sizeof(int16_t));

    memcpy(output_pcm_samples + start_frame * (size_t)base_pcm.channels,
           converted_samples, replacement_frames * (size_t)base_pcm.channels * sizeof(int16_t));

    {
        size_t remaining_base_frames = base_after - skipped_base_frames;

        if (remaining_base_frames > 0) {
            size_t dst_frame = start_frame + replacement_frames;

            size_t src_frame = start_frame + skipped_base_frames;

            memcpy(output_pcm_samples + dst_frame * (size_t)base_pcm.channels,
                   base_pcm.samples + src_frame * (size_t)base_pcm.channels,
                   remaining_base_frames * (size_t)base_pcm.channels * sizeof(int16_t));
        }
    }

    output_pcm.samples = output_pcm_samples;
    output_pcm.sample_count = output_samples;
    output_pcm.channels = base_pcm.channels;
    output_pcm.sample_rate_hz = base_pcm.sample_rate_hz;
    output_pcm.bitrate_kbps = base_pcm.bitrate_kbps;

    if (mp3_codec_encode(&output_pcm, &encoded, &encoded_size)) goto cleanup;

    if (write_result(output_path, base_file, base_size, base_mpeg_start, base_mpeg_end,
                     encoded, encoded_size)) goto cleanup;

    result = 0;

cleanup:
    free(encoded);
    free(output_pcm_samples);
    free(converted_samples);
    free(resampled_samples);

    mp3_codec_free_pcm(&overlay_pcm);
    mp3_codec_free_pcm(&base_pcm);

    free(overlay_file);
    free(base_file);

    return result;
}
