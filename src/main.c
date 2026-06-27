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
    Pixel *framebuffer,
    size_t framebuffer_width,
    size_t framebuffer_height,
    FT_Bitmap bitmap,
    int left,
    int top,
    Pixel foreground_color
) {
    for (size_t y = 0; y < bitmap.rows; ++y) {
        size_t dest_y = top + y;
        if (dest_y < 0 || dest_y >= framebuffer_height)
            continue;

        // TODO: should we use bitmap.pitch?
        for (size_t x = 0; x < bitmap.width; ++x) {
            size_t dest_x = left + x;
            if (dest_x < 0 || dest_x >= framebuffer_width)
                continue;

            uint8_t coverage = bitmap.buffer[(y * bitmap.pitch) + x];
            if (coverage == 0)
                continue;

            size_t idx = (dest_y * framebuffer_width) + dest_x;

            Pixel background_color = framebuffer[idx];
            framebuffer[idx] = (Pixel) {
                .r = blend_channel(foreground_color.r, background_color.r, coverage),
                .g = blend_channel(foreground_color.g, background_color.g, coverage),
                .b = blend_channel(foreground_color.b, background_color.b, coverage),
                .a = 255,
            };
        }
    }
}

int main() {
    size_t width = 1280;
    size_t height = 720;

    Pixel *framebuffer = (Pixel *)malloc(width * height * sizeof(Pixel));
    if (framebuffer == NULL) {
        fprintf(stderr, "Failed to allocate framebuffer\n");
        return 1;
    }

    for (size_t i = 0; i < width * height; ++i) {
        framebuffer[i] = (Pixel) {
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
    error = FT_New_Face(library, "../asset/OpenSans-Regular.ttf", 0, &face);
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

    int pen_x = 100;
    int pen_y = 100;

    // TODO: add support to iterate over utf-8 strings and get codepoints.
    const char *text = "Desh";
    for (size_t i = 0; i < strlen(text); ++i) {
        error = FT_Load_Char(face, text[i], FT_LOAD_RENDER);
        if (error) {
            fprintf(stderr, "Error(%d): Failed to load character\n", error);
            return 1;
        }

        draw_bitmap(
            framebuffer,
            width,
            height,
            face->glyph->bitmap,
            pen_x + face->glyph->bitmap_left,
            pen_y - face->glyph->bitmap_top,
            (Pixel) { .r = 255, .g = 0, .b = 0, .a = 255 }
        );

        pen_x += face->glyph->advance.x >> 6;
    }

    InitWindow(width, height, "Framebuffer");
    SetTargetFPS(60);

    Image image = {
        .data = framebuffer,
        .width = width,
        .height = height,
        .mipmaps = 1,
        .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
    };
    Texture2D texture = LoadTextureFromImage(image);

    while (!WindowShouldClose()) {
        UpdateTexture(texture, framebuffer);

        BeginDrawing();

        ClearBackground(BLACK);
        DrawTexture(texture, 0, 0, WHITE);

        EndDrawing();
    }

    UnloadTexture(texture);
    CloseWindow();

    // write_ppm(framebuffer, width, height);

    // free everything
    FT_Done_Face(face);
    FT_Done_FreeType(library);
    free(framebuffer);
}
