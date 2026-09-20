#include "global.h"
#include "mp3_overlay.h"
#include "mp3_reader.h"
#include "mp3_trim.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *input_file = NULL;
    int have_f = 0;

    for (int i = 1; i < argc; i++) 
        if (!strcmp(argv[i], "-h")) {
            PRINT_USAGE(argv[0]);
            return EXIT_SUCCESS;
        }

    for (int i = 1; i < argc; i++) 
        if (!strcmp(argv[i], "-f")) {
            if (i + 1 >= argc ||
                argv[i + 1][0] == '\0' ||
                argv[i + 1][0] == '-') {
                PRINT_ERROR_F_REQUIRES_FILENAME();
                return EXIT_FAILURE;
            }
            input_file = argv[++i];
            have_f = 1;
        }

    if (!have_f) {
        PRINT_ERROR_MISSING_F_FLAG();
        return EXIT_FAILURE;
    }

    /* ensure file can be opened */
    {
        FILE *fp = mp3_open(input_file);

        if (!fp) {
            PRINT_ERROR_OPEN_FILE(input_file);
            return EXIT_FAILURE;
        }

        fclose(fp);
    }

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-f")) {
            i++;
            continue;
        }

        if (!strcmp(argv[i], "-s")) {
            mp3_section_t *sections = NULL;
            size_t count = 0;

            if (mp3_summary(input_file, &sections, &count)) {
                PRINT_ERROR_READ_SECTIONS();
                return EXIT_FAILURE;
            }

            PRINT_SECTION_SUMMARY_HEADER(input_file);

            for (size_t j = 0; j < count; j++) 
                PRINT_SECTION_INFO((int)j, sections[j]);

            mp3_free_sections(sections, count);
            continue;
        }

        if (!strcmp(argv[i], "-t")) {
            mp3_metadata_t metadata;

            if (mp3_extract_metadata(input_file, &metadata)) {
                PRINT_ERROR_READ_METADATA();
                return EXIT_FAILURE;
            }

            //PRINT_METADATA_HEADER(input_file);

            if (metadata.has_v2) {
                PRINT_METADATA_V2_VERSION(metadata.v2.major, metadata.v2.minor);

                for (size_t j = 0; j < metadata.v2.frame_count; j++) 
                    PRINT_METADATA_V2_FRAME(metadata.v2.frames[j].frame_id, metadata.v2.frames[j].value);
            }

            if (metadata.has_v1) {
                PRINT_METADATA_V1_TITLE(metadata.v1.title);
                PRINT_METADATA_V1_ARTIST(metadata.v1.artist);
                PRINT_METADATA_V1_ALBUM(metadata.v1.album);
                PRINT_METADATA_V1_YEAR(metadata.v1.year);
                if (metadata.v1.comment[0]) 
                    PRINT_METADATA_V1_COMMENT(metadata.v1.comment);

                if (metadata.v1.has_track) PRINT_METADATA_V1_TRACK(metadata.v1.track);
                

                PRINT_METADATA_V1_GENRE(metadata.v1.genre,mp3_id3v1_genre_name(metadata.v1.genre));
            }

            mp3_free_metadata(&metadata);
            continue;
        }

        if (!strcmp(argv[i], "-i")) {
            mp3_frame_header_t header;

            if (mp3_extract_frame_header(input_file, &header)) {
                PRINT_ERROR_READ_FRAME();
                return EXIT_FAILURE;
            }

            PRINT_FRAME_HEADER(input_file, header);
            continue;
        }

        if (!strcmp(argv[i], "-l")) {
            double seconds;

            if (mp3_get_duration(input_file, &seconds)) {
                PRINT_ERROR_DURATION_FAILED();
                return EXIT_FAILURE;
            }

            PRINT_DURATION(seconds);
            continue;
        }

        if (!strcmp(argv[i], "-p")) {
            double seconds;

            if (mp3_get_loudest_timestamp(input_file, &seconds)) {
                PRINT_ERROR_LOUDEST_FAILED();
                return EXIT_FAILURE;
            }

            PRINT_LOUDEST_TIMESTAMP(seconds);
            continue;
        }

        if (!strcmp(argv[i], "-c")) {
            char *endptr_start;
            char *endptr_end;
            double start_sec;
            double end_sec;
            const char *output_file;

            if (i + 4 >= argc || strcmp(argv[i + 3], "-o")) {
                PRINT_ERROR_TRIM_REQUIRES();
                return EXIT_FAILURE;
            }

            errno = 0;
            endptr_start = NULL;

            start_sec = strtod(argv[i + 1], &endptr_start);

            if (errno == ERANGE || endptr_start == argv[i + 1] || *endptr_start != '\0') {
                PRINT_ERROR_TRIM_REQUIRES();
                return EXIT_FAILURE;
            }

            errno = 0;
            endptr_end = NULL;

            end_sec = strtod(argv[i + 2], &endptr_end);

            if (errno == ERANGE || endptr_end == argv[i + 2] || *endptr_end != '\0') {
                PRINT_ERROR_TRIM_REQUIRES();
                return EXIT_FAILURE;
            }

            output_file = argv[i + 4];

            if (output_file[0] == '\0') {
                PRINT_ERROR_TRIM_REQUIRES();
                return EXIT_FAILURE;
            }

            if (mp3_trim_audio(input_file, start_sec, end_sec, output_file)) {
                PRINT_ERROR_TRIM_FAILED();
                return EXIT_FAILURE;
            }

            PRINT_TRIM_SUCCESS(output_file);

            i += 4;
            continue;
        }

        if (!strcmp(argv[i], "-m")) {
            const char *overlay_file;
            const char *output_file;
            char *endptr_start;
            double start_sec;

            if (i + 5 >= argc || strcmp(argv[i + 2], "-a") != 0 || strcmp(argv[i + 4], "-o") != 0) {
                PRINT_ERROR_OVERLAY_REQUIRES();
                return EXIT_FAILURE;
            }

            overlay_file = argv[i + 1];
            output_file = argv[i + 5];

            if (overlay_file[0] == '\0' || output_file[0] == '\0') {
                PRINT_ERROR_OVERLAY_REQUIRES();
                return EXIT_FAILURE;
            }

            /* start time */
            errno = 0;
            endptr_start = NULL;

            start_sec = strtod(argv[i + 3], &endptr_start);

            if (errno == ERANGE || endptr_start == argv[i + 3] || *endptr_start != '\0') {
                PRINT_ERROR_OVERLAY_REQUIRES();
                return EXIT_FAILURE;
            }

            if (mp3_overlay_audio(input_file, overlay_file, start_sec, output_file)) {
                PRINT_ERROR_OVERLAY_FAILED();
                return EXIT_FAILURE;
            }

            PRINT_OVERLAY_SUCCESS(output_file);

            i += 5;
            continue;
        }

        if (!strcmp(argv[i], "-h")) continue;

        /* if any options unkown */
        PRINT_ERROR_UNKNOWN_OPTION(argv[i]);
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
