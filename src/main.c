#include <ft2build.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include FT_FREETYPE_H
#include <hb-ft.h>
#include <hb.h>
#include <raylib.h>

// TODO: make sure this structure is packed
typedef struct Pixel {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} Pixel;

static_assert(sizeof(Pixel) == 4, "Error: Unexpected struct size!");

typedef struct {
    Pixel *pixels;
    int width;
    int height;
} FrameBuffer;

// TODO: add proper error handling
void write_ppm(Pixel *framebuffer, size_t framebuffer_width, size_t framebuffer_height) {
    FILE *file = fopen("../image.ppm", "wb");
    if (file == NULL) {
        fprintf(stderr, "Error: failed to opening file\n");
        return;
    }

    fputs("P3\n", file);
    fprintf(file, "%zu %zu\n", framebuffer_width, framebuffer_height);
    fputs("255\n", file);

    for (size_t i = 0; i < framebuffer_width * framebuffer_height; ++i) {
        fprintf(file, "%hhu %hhu %hhu\n", framebuffer[i].r, framebuffer[i].g, framebuffer[i].b);
    }

    fclose(file);
}

uint8_t blend_channel(uint8_t fg, uint8_t bg, uint8_t alpha) {
    uint16_t a = alpha;

    return (a * fg + (255 - a) * bg) / 255;
}

void draw_bitmap(
    FrameBuffer fb,
    FT_Bitmap bitmap,
    int left,
    int top,
    Pixel foreground_color
) {
    for (size_t y = 0; y < bitmap.rows; ++y) {
        size_t dest_y = top + y;
        if (dest_y < 0 || dest_y >= fb.height)
            continue;

        // TODO: should we use bitmap.pitch?
        for (size_t x = 0; x < bitmap.width; ++x) {
            size_t dest_x = left + x;
            if (dest_x < 0 || dest_x >= fb.width)
                continue;

            uint8_t coverage = bitmap.buffer[(y * bitmap.pitch) + x];
            if (coverage == 0)
                continue;

            size_t idx = (dest_y * fb.width) + dest_x;

            Pixel background_color = fb.pixels[idx];
            fb.pixels[idx] = (Pixel) {
                .r = blend_channel(foreground_color.r, background_color.r, coverage),
                .g = blend_channel(foreground_color.g, background_color.g, coverage),
                .b = blend_channel(foreground_color.b, background_color.b, coverage),
                .a = 255,
            };
        }
    }
}

void draw_glyph(
    FrameBuffer fb,
    FT_Face face,
    hb_codepoint_t glyph_index,
    hb_position_t x,
    hb_position_t y
) {
    FT_Error error;

    error = FT_Load_Glyph(face, glyph_index, FT_LOAD_DEFAULT | FT_LOAD_NO_HINTING);
    if (error) {
        fprintf(stderr, "Error(%d): Failed to load glyph\n", error);
        exit(1);
    }

    error = FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL);
    if (error) {
        fprintf(stderr, "Error(%d): Failed to rneder glyph\n", error);
        exit(1);
    }

    draw_bitmap(
        fb,
        face->glyph->bitmap,
        (x / 64.0) + face->glyph->bitmap_left,
        (y / 64.0) - face->glyph->bitmap_top,
        (Pixel) { .r = 255, .g = 255, .b = 255, .a = 255 }
    );
}

hb_position_t measure_line_width(hb_font_t *font, const char *text) {
    hb_buffer_t *buf = hb_buffer_create();
    if (!hb_buffer_allocation_successful(buf)) {
        fprintf(stderr, "Error: Failed to allocate buffer for text\n");
        return -1;
    }

    hb_buffer_add_utf8(buf, text, -1, 0, -1);
    hb_buffer_guess_segment_properties(buf);
    // hb_buffer_set_direction(buf, HB_DIRECTION_LTR);
    // hb_buffer_set_script(buf, HB_SCRIPT_DEVANAGARI);
    // hb_buffer_set_language(buf, hb_language_from_string("hi", -1));

    hb_shape(font, buf, NULL, 0);

    unsigned int count;
    hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buf, &count);

    hb_position_t width = 0;
    for (unsigned int i = 0; i < count; ++i) {
        width += pos[i].x_advance;
    }

    hb_buffer_destroy(buf);
    return width;
}

// Splits text into lines that fit within max_width (in 26.6 fixed point).
// Returns a malloc'd array of malloc'd line strings; caller must free both
// each string and the array.
char **wrap_text(const char *text, hb_font_t *font, hb_position_t max_width, size_t *out_line_count) {
    size_t cap = 16;
    char **lines = malloc(cap * sizeof(char *));
    size_t line_count = 0;

    char buffer[4096]; // text we've accepted into the current line
    char candidate[4096]; // buffer + next word, used to test-fit
    buffer[0] = '\0';

    const char *cursor = text;
    while (*cursor) {
        // grab the next "word" = run of non-space chars + one trailing space (if any)
        const char *word_start = cursor;
        while (*cursor && *cursor != ' ')
            cursor++;
        if (*cursor == ' ')
            cursor++; // include the trailing space
        size_t word_len = cursor - word_start;

        snprintf(candidate, sizeof(candidate), "%s%.*s", buffer, (int)word_len, word_start);

        if (buffer[0] != '\0' && measure_line_width(font, candidate) > max_width) {
            // candidate doesn't fit; flush current buffer as a line,
            // start the new line with this word
            if (line_count >= cap) {
                cap *= 2;
                lines = realloc(lines, cap * sizeof(char *));
            }
            lines[line_count++] = strdup(buffer);

            snprintf(buffer, sizeof(buffer), "%.*s", (int)word_len, word_start);
        } else {
            strcpy(buffer, candidate);
        }
    }

    if (buffer[0] != '\0') {
        if (line_count >= cap) {
            cap *= 2;
            lines = realloc(lines, cap * sizeof(char *));
        }
        lines[line_count++] = strdup(buffer);
    }

    *out_line_count = line_count;
    return lines;
}

void draw_text(FrameBuffer fb, hb_font_t *font, FT_Face face, const char *text) {
    hb_position_t max_width = (fb.width) << 6; // leave ~100px margin each side
    size_t line_count;
    char **lines = wrap_text(text, font, max_width, &line_count);

    int max_lines = fb.height / (face->size->metrics.height >> 6);
    printf("MAX LINES = %d\n", max_lines);
    printf("TEXT HEIGHT = %zu\n", line_count * (face->size->metrics.height >> 6));

    // line height from font metrics (26.6 fixed point already)
    hb_position_t line_height = face->size->metrics.height;

    hb_position_t cursor_y = face->size->metrics.ascender;
    for (size_t li = 0; li < line_count; ++li) {
        hb_buffer_t *buf = hb_buffer_create();
        hb_buffer_add_utf8(buf, lines[li], -1, 0, -1);
        hb_buffer_guess_segment_properties(buf);
        hb_shape(font, buf, NULL, 0);

        unsigned int glyph_count;
        hb_glyph_info_t *glyph_info = hb_buffer_get_glyph_infos(buf, &glyph_count);
        hb_glyph_position_t *glyph_pos = hb_buffer_get_glyph_positions(buf, &glyph_count);

        hb_position_t cursor_x = 0 << 6;
        for (unsigned int i = 0; i < glyph_count; i++) {
            draw_glyph(
                fb, face, glyph_info[i].codepoint, cursor_x + glyph_pos[i].x_offset, cursor_y + glyph_pos[i].y_offset
            );
            cursor_x += glyph_pos[i].x_advance;
        }

        hb_buffer_destroy(buf);
        cursor_y += line_height;

        free(lines[li]);
    }
    free(lines);
}

int main() {
    size_t width = 1280;
    size_t height = 720;

    const char *font_path = "../asset/Poppins-Regular.ttf";

    FrameBuffer fb = {
        .width = width,
        .height = height,
    };

    fb.pixels = malloc(fb.width * fb.height * sizeof(Pixel));
    if (fb.pixels == NULL) {
        fprintf(stderr, "Failed to allocate framebuffer\n");
        return 1;
    }

    for (size_t i = 0; i < width * height; ++i) {
        fb.pixels[i] = (Pixel) {
            .r = 0, .g = 0, .b = 0, .a = 255
        };
    }

    FT_Error error;

    FT_Library library;
    error = FT_Init_FreeType(&library);
    if (error) {
        fprintf(stderr, "Error(%d): Failed to init FreeType\n", error);
        return 1;
    }

    FT_Face face;
    error = FT_New_Face(library, font_path, 0, &face);
    if (error) {
        fprintf(stderr, "Error(%d): Failed to load font\n", error);
        return 1;
    }

    printf(" num_glyphs = %ld\n", face->num_glyphs);
    printf(" units_per_EM = %hu\n", face->units_per_EM);

    error = FT_Set_Pixel_Sizes(face, 0, 48);
    if (error) {
        fprintf(stderr, "Error(%d): Failed to set pixel size\n", error);
        return 1;
    }

    // const char *text = "Desh";
    // const char *text = "नमस्ते, आप कैसे हैं";
    // const char *text = "चूंकि मानव अधिकारों के प्रति उपेक्षा";
    // const char *text = "चूंकि मानव अधिकारों के प्रति उपेक्षा और घृणा के फलस्वरूप ही ऐसे बर्बर कार्य हुए जिनसे मनुष्य";
    const char *text = "किसी व्यक्ति की एकान्तता, परिवार, घर या पत्रव्यवहार के प्रति कोई मनमाना हस्तक्षेप न किया जाएगा, न किसी के सम्मान और ख्याति पर कोई आक्षेप हो सकेगा। ऐसे हस्तक्षेप या आधेपों के विरुद्ध प्रत्येक को क़ानूनी रक्षा का अधिकार प्राप्त है। रत्येक व्यक्ति को विचार, अन्तरात्मा और धर्म की आज़ादी का अधिकार है। इस अधिकार के अन्तर्गत अपना धर्म या विश्वास बदलने और अकेले या दूसरों के साथ मिलकर तथा सार्वजनिक रूप में अथवा निजी तोर पर अपने धर्म या विश्वास को शिक्षा, क्रिया, उपासना, तथा व्यवहार के द्वारा प्रकट करने की स्वतन्त्रता है।";
    hb_font_t *font = hb_ft_font_create_referenced(face);

    // hb_buffer_t *buf = hb_buffer_create();
    // if (!hb_buffer_allocation_successful(buf)) {
    //     fprintf(stderr, "Error: Failed to allocate buffer for text\n");
    //     return 1;
    // }

    // hb_buffer_add_utf8(buf, text, -1, 0, -1);
    // hb_buffer_guess_segment_properties(buf);
    // // hb_buffer_set_direction(buf, HB_DIRECTION_LTR);
    // // hb_buffer_set_script(buf, HB_SCRIPT_DEVANAGARI);
    // // hb_buffer_set_language(buf, hb_language_from_string("hi", -1));

    // // TODO: should I use freetype face or load our own with harfbuzz?
    // hb_font_t *font = hb_ft_font_create_referenced(face);

    // hb_shape(font, buf, NULL, 0);

    // unsigned int glyph_count;
    // hb_glyph_info_t *glyph_info = hb_buffer_get_glyph_infos(buf, &glyph_count);
    // hb_glyph_position_t *glyph_pos = hb_buffer_get_glyph_positions(buf, &glyph_count);

    // // the pen position in 26.6 cartesian space coordinates
    // hb_position_t cursor_x = 100 << 6;
    // hb_position_t cursor_y = face->size->metrics.ascender;
    // for (unsigned int i = 0; i < glyph_count; i++) {
    //     hb_codepoint_t glyph_id = glyph_info[i].codepoint;
    //     draw_glyph(
    //         framebuffer,
    //         width,
    //         height,
    //         face,
    //         glyph_id,
    //         cursor_x + glyph_pos[i].x_offset,
    //         cursor_y + glyph_pos[i].y_offset
    //     );

    //     cursor_x += glyph_pos[i].x_advance;
    //     cursor_y += glyph_pos[i].y_advance;
    // }

    // hb_font_t *font = hb_ft_font_create_referenced(face);
    // hb_position_t max_width = (width) << 6; // leave ~100px margin each side
    // size_t line_count;
    // char **lines = wrap_text(text, font, max_width, &line_count);

    // // line height from font metrics (26.6 fixed point already)
    // hb_position_t line_height = face->size->metrics.height;

    // hb_position_t cursor_y = face->size->metrics.ascender;
    // for (size_t li = 0; li < line_count; ++li) {
    //     hb_buffer_t *buf = hb_buffer_create();
    //     hb_buffer_add_utf8(buf, lines[li], -1, 0, -1);
    //     hb_buffer_guess_segment_properties(buf);
    //     hb_shape(font, buf, NULL, 0);

    //     unsigned int glyph_count;
    //     hb_glyph_info_t *glyph_info = hb_buffer_get_glyph_infos(buf, &glyph_count);
    //     hb_glyph_position_t *glyph_pos = hb_buffer_get_glyph_positions(buf, &glyph_count);

    //     hb_position_t cursor_x = 0 << 6;
    //     for (unsigned int i = 0; i < glyph_count; i++) {
    //         draw_glyph(
    //             framebuffer, width, height, face, glyph_info[i].codepoint, cursor_x + glyph_pos[i].x_offset, cursor_y + glyph_pos[i].y_offset
    //         );
    //         cursor_x += glyph_pos[i].x_advance;
    //     }

    //     hb_buffer_destroy(buf);
    //     cursor_y += line_height;

    //     free(lines[li]);
    // }
    // free(lines);
    draw_text(fb, font, face, text);

    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(width, height, "Framebuffer");
    // SetTargetFPS(60);

    Image image = {
        .data = fb.pixels,
        .width = fb.width,
        .height = fb.height,
        .mipmaps = 1,
        .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
    };
    Texture2D texture = LoadTextureFromImage(image);

    while (!WindowShouldClose()) {
        if (IsWindowResized()) {
            int new_width = GetScreenWidth();
            int new_height = GetScreenHeight();

            Pixel *new_pixels = malloc(new_width * new_height * sizeof(Pixel));
            if (fb.pixels == NULL) {
                fprintf(stderr, "Failed to allocate framebuffer\n");
                return 1;
            }

            for (size_t i = 0; i < new_width * new_height; ++i) {
                new_pixels[i] = (Pixel) {
                    .r = 0, .g = 0, .b = 0, .a = 255
                };
            }

            free(fb.pixels);

            fb.pixels = new_pixels;
            fb.width = new_width;
            fb.height = new_height;

            // draw_text(fb.pixels, );
            draw_text(fb, font, face, text);

            UnloadTexture(texture);

            Image image = {
                .data = fb.pixels,
                .width = fb.width,
                .height = fb.height,
                .mipmaps = 1,
                .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
            };

            texture = LoadTextureFromImage(image);
        }

        UpdateTexture(texture, fb.pixels);

        BeginDrawing();

        ClearBackground(BLACK);
        DrawTexture(texture, 0, 0, WHITE);
        DrawFPS(GetScreenWidth() - 80, GetScreenHeight() - 20);

        EndDrawing();
    }

    UnloadTexture(texture);
    CloseWindow();

    // write_ppm(framebuffer, width, height);

    // free everything
    // hb_buffer_destroy(buf);
    hb_font_destroy(font);

    FT_Done_Face(face);
    FT_Done_FreeType(library);

    free(fb.pixels);

    return 0;
}
