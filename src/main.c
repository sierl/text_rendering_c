#include <ft2build.h>
#include FT_FREETYPE_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unicode/urename.h>
#include <unicode/utypes.h>

#include "output.h"

#include <hb-ft.h>
#include <hb-icu.h>
#include <hb.h>

#include <raylib.h>

#include <unicode/ubidi.h>
#include <unicode/uchar.h>
#include <unicode/uscript.h>
#include <unicode/ustring.h>
#include <unicode/utf8.h>

#include "usc_impl.h"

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
void write_ppm(FrameBuffer fb) {
    FILE *file = fopen("../image.ppm", "wb");
    if (file == NULL) {
        fprintf(stderr, "Error: failed to opening file\n");
        return;
    }

    fputs("P3\n", file);
    fprintf(file, "%d %d\n", fb.width, fb.height);
    fputs("255\n", file);

    for (size_t i = 0; i < fb.width * fb.height; ++i) {
        fprintf(file, "%hhu %hhu %hhu\n", fb.pixels[i].r, fb.pixels[i].g, fb.pixels[i].b);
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

typedef struct {
    FT_Face ft_face;
    hb_font_t *hb_font;
} Font_;

typedef struct {
    Font_ *fonts;
    size_t count;
} FontList;

FontList load_fonts(FT_Library library, const char **paths, size_t count, unsigned int font_size) {
    FontList list = {
        .fonts = malloc(count * sizeof(Font_)),
        .count = count,
    };

    for (size_t i = 0; i < count; ++i) {
        FT_Error err = FT_New_Face(library, paths[i], 0, &list.fonts[i].ft_face);
        if (err) {
            fprintf(stderr, "Failed to load font: %s\n", paths[i]);
            exit(1);
        }
        FT_Set_Pixel_Sizes(list.fonts[i].ft_face, 0, font_size);
        list.fonts[i].hb_font = hb_ft_font_create_referenced(list.fonts[i].ft_face);
    }

    return list;
}

// Returns the first font in the list that has a glyph for every codepoint
// in [byte_start, byte_end) of text. Falls back to the last font if none
// fully covers the run.
Font_ *select_font(
    FontList *fonts,
    const char *text,
    size_t byte_start,
    size_t byte_end
) {
    for (size_t fi = 0; fi < fonts->count; ++fi) {
        FT_Face face = fonts->fonts[fi].ft_face;
        bool covers_all = true;

        size_t i = byte_start;
        while (i < byte_end) {
            UChar32 cp;
            U8_NEXT(text, i, (int32_t)byte_end, cp);
            if (cp <= 0x20)
                continue; // skip spaces/control chars
            if (FT_Get_Char_Index(face, cp) == 0) {
                covers_all = false;
                break;
            }
        }

        if (covers_all)
            return &fonts->fonts[fi];
    }

    // Nothing covers it fully — return last font (usually a fallback like Noto)
    return &fonts->fonts[fonts->count - 1];
}

typedef struct {
    size_t byte_start;
    size_t byte_end;
    hb_script_t script;
    hb_direction_t direction;
    Font_ *font;
} TextRun;

// Convert a single UTF-16 index to a UTF-8 byte offset.
static int32_t utf16_index_to_utf8(const UChar *utf16, int32_t utf16_index) {
    UErrorCode err = U_ZERO_ERROR;
    int32_t utf8_offset = 0;
    // passing only the prefix [0, utf16_index) — destLength becomes its UTF-8 length
    u_strToUTF8(NULL, 0, &utf8_offset, utf16, utf16_index, &err);
    // U_BUFFER_OVERFLOW_ERROR is expected and fine here
    return utf8_offset;
}

TextRun *itemize(const char *text, FontList *fonts, size_t *out_count) {
    // FIXME: do proper cleanup of resources
    UErrorCode error_code = U_ZERO_ERROR;

    int32_t utf16_length = 0;
    u_strFromUTF8(NULL, 0, &utf16_length, text, -1, &error_code);
    if (error_code != U_BUFFER_OVERFLOW_ERROR && U_FAILURE(error_code)) {
        fprintf(stderr, "Error: unable to get utf-16 string length (%s)\n", u_errorName(error_code));
        exit(1);
    }

    UChar *utf16 = malloc((utf16_length + 1) * sizeof(UChar));
    if (utf16 == NULL) {
        fprintf(stderr, "Error: unable to allocate memory\n");
        exit(1);
    }

    error_code = U_ZERO_ERROR;
    u_strFromUTF8(utf16, utf16_length + 1, NULL, text, -1, &error_code);
    if (U_FAILURE(error_code)) {
        fprintf(stderr, "Error: unable to convert utf-8 string to utf-16 (%s)\n", u_errorName(error_code));
        exit(1);
    }

    UBiDi *bidi = ubidi_open();

    error_code = U_ZERO_ERROR;
    ubidi_setPara(bidi, utf16, -1, UBIDI_DEFAULT_LTR, NULL, &error_code);
    if (U_FAILURE(error_code)) {
        fprintf(stderr, "Error: unable to bidi text\n");
        exit(1);
    }

    error_code = U_ZERO_ERROR;
    int32_t icu_run_count = ubidi_countRuns(bidi, &error_code);
    if (U_FAILURE(error_code)) {
        fprintf(stderr, "Error: unable to count bidi text\n");
        exit(1);
    }

    size_t run_cap = (size_t)icu_run_count * 4;
    TextRun *runs = malloc(run_cap * sizeof(TextRun));
    size_t run_count = 0;

    for (int32_t i = 0; i < icu_run_count; ++i) {
        int32_t u16_start;
        int32_t u16_len;
        UBiDiDirection icu_direction = ubidi_getVisualRun(bidi, i, &u16_start, &u16_len);
        hb_direction_t direction = (icu_direction == UBIDI_RTL)
            ? HB_DIRECTION_RTL
            : HB_DIRECTION_LTR;

        error_code = U_ZERO_ERROR;
        UScriptRun *script_run = Uscript_openRun(utf16 + u16_start, u16_len, &error_code);
        if (U_FAILURE(error_code)) {
            fprintf(stderr, "uscript_openRuns failed: %s\n", u_errorName(error_code));
            continue;
        }

        int32_t sc_start, sc_limit;
        UScriptCode script;
        while (Uscript_nextRun(script_run, &sc_start, &sc_limit, &script)) {
            // sc_start/sc_limit are relative to the pointer we passed
            // to uscript_openRuns, so add u16_start for absolute indices.
            size_t byte_start = utf16_index_to_utf8(utf16, u16_start + sc_start);
            size_t byte_end = utf16_index_to_utf8(utf16, u16_start + sc_limit);

            if (run_count >= run_cap) {
                run_cap *= 2;
                runs = realloc(runs, run_cap * sizeof(TextRun));
            }

            runs[run_count++] = (TextRun) {
                .byte_start = byte_start,
                .byte_end = byte_end,
                .script = hb_icu_script_to_script(script),
                .direction = direction,
                .font = select_font(fonts, text, byte_start, byte_end),
            };
        }

        Uscript_closeRun(script_run);

        // printf(
        //     "Run %d: start=%d length=%d direction=%s\n",
        //     i,
        //     u16_start,
        //     u16_len,
        //     icu_direction == UBIDI_LTR ? "LTR" : "RTL"
        // );
    }

    ubidi_close(bidi);
    free(utf16);

    *out_count = run_count;
    return runs;
}

// MARK: ShapedRun
typedef struct {
    TextRun *run; // source itemization run
    hb_buffer_t *buf; // keep alive — glyph arrays point into it
    hb_glyph_info_t *info;
    hb_glyph_position_t *pos;
    unsigned int glyph_count;
} ShapedRun;

ShapedRun shaped_run_create(TextRun *run, const char *text) {
    hb_buffer_t *buf = hb_buffer_create();
    hb_buffer_add_utf8(buf, text, -1, run->byte_start, run->byte_end - run->byte_start);

    hb_buffer_set_direction(buf, run->direction);
    hb_buffer_set_script(buf, run->script);

    hb_shape(run->font->hb_font, buf, NULL, 0);

    unsigned int glyph_count;
    hb_glyph_info_t *glyph_info = hb_buffer_get_glyph_infos(buf, &glyph_count);
    hb_glyph_position_t *glyph_pos = hb_buffer_get_glyph_positions(buf, &glyph_count);

    return (ShapedRun) {
        .run = run,
        .buf = buf,
        .info = glyph_info,
        .pos = glyph_pos,
        .glyph_count = glyph_count,
    };
}

void shaped_run_destroy(ShapedRun *self) {
    hb_buffer_destroy(self->buf);
}

ShapedRun *shape_runs(TextRun *runs, size_t run_count, const char *text) {
    ShapedRun *shaped_runs = malloc(run_count * sizeof(ShapedRun));
    if (shaped_runs == NULL) {
        // TODO: err
    }

    for (size_t i = 0; i < run_count; ++i) {
        shaped_runs[i] = shaped_run_create(&runs[i], text);
    }

    return shaped_runs;
}

// Points to a specific glyph within a specific run
typedef struct {
    size_t run_idx;
    unsigned int glyph_idx;
} GlyphRef;

// A line is a half-open range [start, end) of GlyphRefs
typedef struct {
    GlyphRef start;
    GlyphRef end;
} LineRange;

static bool is_break_opportunity(
    const char *text,
    ShapedRun *shaped,
    size_t run_idx,
    unsigned int glyph_idx
) {
    ShapedRun *sr = &shaped[run_idx];
    hb_glyph_info_t *info = sr->info;

    // Only allow breaks at cluster boundaries
    if (glyph_idx > 0 && info[glyph_idx].cluster == info[glyph_idx - 1].cluster) {
        return false;
    }

    // Absolute byte offset of this cluster in the original text
    size_t abs_offset = sr->run->byte_start + info[glyph_idx].cluster;

    // Is the character immediately before this cluster a space?
    if (abs_offset == 0)
        return false;
    if (text[abs_offset - 1] != ' ')
        return false;

    // Respect HarfBuzz's unsafe-to-break flag
    if (info[glyph_idx].mask & HB_GLYPH_FLAG_UNSAFE_TO_BREAK)
        return false;

    return true;
}

LineRange *wrap_runs(
    const char *text,
    ShapedRun *shaped,
    size_t run_count,
    hb_position_t max_width,
    size_t *out_line_count
) {
    size_t cap = 16;
    LineRange *lines = malloc(cap * sizeof(LineRange));
    size_t line_count = 0;

    GlyphRef line_start = { 0, 0 };
    GlyphRef last_break = { 0, 0 };
    bool has_break = false;

    hb_position_t line_width = 0;
    hb_position_t width_at_break = 0;

    for (size_t ri = 0; ri < run_count; ++ri) {
        ShapedRun *sr = &shaped[ri];

        for (unsigned int gi = 0; gi < sr->glyph_count; ++gi) {
            GlyphRef here = { ri, gi };

            if (is_break_opportunity(text, shaped, ri, gi)) {
                last_break = here;
                width_at_break = line_width;
                has_break = true;
            }

            line_width += sr->pos[gi].x_advance;

            if (line_width > max_width && has_break) {
                // Emit [line_start, last_break) as a line
                if (line_count >= cap) {
                    cap *= 2;
                    lines = realloc(lines, cap * sizeof(LineRange));
                }
                lines[line_count++] = (LineRange) {
                    .start = line_start,
                    .end = last_break,
                };

                // Recompute width from last_break to here (inclusive)
                line_width = 0;
                for (size_t rj = last_break.run_idx; rj <= ri; ++rj) {
                    ShapedRun *srj = &shaped[rj];
                    unsigned int gstart = (rj == last_break.run_idx)
                        ? last_break.glyph_idx
                        : 0;
                    unsigned int gend = (rj == ri)
                        ? gi + 1
                        : srj->glyph_count;
                    for (unsigned int gj = gstart; gj < gend; ++gj) {
                        line_width += srj->pos[gj].x_advance;
                    }
                }

                line_start = last_break;
                has_break = false;
            }
        }
    }

    // Final line — whatever remains after the last break
    GlyphRef text_end = {
        run_count - 1,
        shaped[run_count - 1].glyph_count
    };
    if (line_start.run_idx < run_count) {
        if (line_count >= cap) {
            cap *= 2;
            lines = realloc(lines, cap * sizeof(LineRange));
        }
        lines[line_count++] = (LineRange) {
            .start = line_start,
            .end = text_end,
        };
    }

    *out_line_count = line_count;
    return lines;
}

void draw_line(
    FrameBuffer fb,
    ShapedRun *shaped,
    LineRange *line,
    hb_position_t cursor_x,
    hb_position_t cursor_y
) {
    size_t start_run = line->start.run_idx;
    size_t end_run = line->end.run_idx;

    for (size_t ri = start_run; ri <= end_run; ++ri) {
        ShapedRun *sr = &shaped[ri];

        unsigned int gstart = (ri == start_run) ? line->start.glyph_idx : 0;
        unsigned int gend = (ri == end_run)
            ? line->end.glyph_idx
            : sr->glyph_count;

        for (unsigned int gi = gstart; gi < gend; ++gi) {
            draw_glyph(
                fb, sr->run->font->ft_face, sr->info[gi].codepoint, cursor_x + sr->pos[gi].x_offset, cursor_y + sr->pos[gi].y_offset
            );
            cursor_x += sr->pos[gi].x_advance;
            cursor_y += sr->pos[gi].y_advance;
        }
    }
}

const char *script_to_font(hb_script_t script) {
    switch (script) {
    case HB_SCRIPT_LATIN:
        return "./asset/NotoSans-Regular.ttf";
    case HB_SCRIPT_CYRILLIC:
        return "./asset/NotoSans-Regular.ttf";
    case HB_SCRIPT_DEVANAGARI:
        return "./asset/NotoSans-Regular.ttf";
    case HB_SCRIPT_ARABIC:
        return "./asset/NotoSansArabic-Regular.ttf";
    case HB_SCRIPT_COMMON:
        return "./asset/NotoEmoji-Regular.ttf";
    case HB_SCRIPT_HIRAGANA:
        return "./asset/NotoSansJP-Regular.ttf";
    case HB_SCRIPT_KATAKANA:
        return "./asset/NotoSansJP-Regular.ttf";
    case HB_SCRIPT_HANGUL:
        return "./asset/NotoSansKR-Regular.ttf";
    default:
        return "./asset/NotoSans-Regular.ttf";
    };
}

FT_Face change_active_font_face(FT_Library library, FT_Face current_active_face, const char *path_to_new_face, unsigned int font_size) {
    // FIXME: try to free current font face
    // if (current_active_face) {
    //     FT_Done_Face(current_active_face);
    //     current_active_face = NULL;
    // }

    FT_Error error;

    FT_Face face;
    error = FT_New_Face(library, path_to_new_face, 0, &face);
    if (error) {
        fprintf(stderr, "Error(%d): Failed to load font (%s)\n", error, path_to_new_face);
        return NULL;
    }

    // printf(" num_glyphs = %ld\n", face->num_glyphs);
    // printf(" units_per_EM = %hu\n", face->units_per_EM);

    error = FT_Set_Pixel_Sizes(face, 0, font_size);
    if (error) {
        fprintf(stderr, "Error(%d): Failed to set pixel size\n", error);
        return NULL;
    }

    return face;
}

void draw_text(FrameBuffer fb, FT_Library library, FT_Face face, unsigned int font_size, const char *text, TextRun *runs, size_t runs_count) {
    // hb_position_t max_width = (fb.width) << 6; // leave ~100px margin each side
    // size_t line_count;
    // char **lines = wrap_text(text, font, max_width, &line_count);

    // int max_lines = fb.height / (face->size->metrics.height >> 6);
    // printf("MAX LINES = %d\n", max_lines);
    // printf("TEXT HEIGHT = %zu\n", line_count * (face->size->metrics.height >> 6));

    // line height from font metrics (26.6 fixed point already)
    hb_position_t line_height = face->size->metrics.height;
    hb_position_t cursor_x = 0 << 6;

    hb_position_t cursor_y = face->size->metrics.ascender;
    for (size_t i = 0; i < runs_count; ++i) {
        const char *font_path = script_to_font(runs[i].script);

        FT_Face new_face = change_active_font_face(library, face, font_path, font_size);

        hb_font_t *font = hb_ft_font_create_referenced(new_face);
        hb_buffer_t *buf = hb_buffer_create();

        hb_buffer_add_utf8(buf, text, -1, runs[i].byte_start, runs[i].byte_end - runs[i].byte_start);

        hb_buffer_set_direction(buf, runs[i].direction);
        hb_buffer_set_script(buf, runs[i].script);

        hb_shape(font, buf, NULL, 0);

        unsigned int glyph_count;
        hb_glyph_info_t *glyph_info = hb_buffer_get_glyph_infos(buf, &glyph_count);
        hb_glyph_position_t *glyph_pos = hb_buffer_get_glyph_positions(buf, &glyph_count);

        // hb_position_t cursor_x = 0 << 6;
        for (unsigned int i = 0; i < glyph_count; i++) {
            draw_glyph(
                fb, new_face, glyph_info[i].codepoint, cursor_x + glyph_pos[i].x_offset, cursor_y + glyph_pos[i].y_offset
            );
            cursor_x += glyph_pos[i].x_advance;
            cursor_y += glyph_pos[i].y_advance;
        }

        hb_buffer_destroy(buf);
        hb_font_destroy(font);

        cursor_y += new_face->size->metrics.height;
        FT_Done_Face(new_face);
    }
}
// void draw_text(FrameBuffer fb, hb_font_t *font, FT_Face face, const char *text) {
//     hb_position_t max_width = (fb.width) << 6; // leave ~100px margin each side
//     size_t line_count;
//     char **lines = wrap_text(text, font, max_width, &line_count);

//     int max_lines = fb.height / (face->size->metrics.height >> 6);
//     printf("MAX LINES = %d\n", max_lines);
//     printf("TEXT HEIGHT = %zu\n", line_count * (face->size->metrics.height >> 6));

//     // line height from font metrics (26.6 fixed point already)
//     hb_position_t line_height = face->size->metrics.height;

//     hb_position_t cursor_y = face->size->metrics.ascender;
//     for (size_t li = 0; li < line_count; ++li) {
//         hb_buffer_t *buf = hb_buffer_create();
//         hb_buffer_add_utf8(buf, lines[li], -1, 0, -1);
//         hb_buffer_guess_segment_properties(buf);
//         hb_shape(font, buf, NULL, 0);

//         unsigned int glyph_count;
//         hb_glyph_info_t *glyph_info = hb_buffer_get_glyph_infos(buf, &glyph_count);
//         hb_glyph_position_t *glyph_pos = hb_buffer_get_glyph_positions(buf, &glyph_count);

//         hb_position_t cursor_x = 0 << 6;
//         for (unsigned int i = 0; i < glyph_count; i++) {
//             draw_glyph(
//                 fb, face, glyph_info[i].codepoint, cursor_x + glyph_pos[i].x_offset, cursor_y + glyph_pos[i].y_offset
//             );
//             cursor_x += glyph_pos[i].x_advance;
//         }

//         hb_buffer_destroy(buf);
//         cursor_y += line_height;

//         free(lines[li]);
//     }
//     free(lines);
// }

int main() {
    setup_utf8_output();

    printf(u8"हिन्दी\n");

    // size_t runs_count = 0;
    // const char *s = u8"hello नमस्ते cześć もしもし привіт 안녕 مرحبًا 👋😀🎷🇯🇵☝🏾";
    // TextRun *runs = itemize(s, &runs_count);
    // for (size_t i = 0; i < runs_count; ++i) {
    //     hb_tag_t script_tag = hb_script_to_iso15924_tag(runs[i].script);
    //     char tag_str[5];

    //     hb_tag_to_string(script_tag, tag_str);
    //     tag_str[4] = '\0'; // Ensure null-termination

    //     printf(
    //         "Run %zu: \"%.*s\" direction=%s script=%s\n",
    //         i,
    //         (int)(runs[i].byte_end - runs[i].byte_start),
    //         s + runs[i].byte_start,
    //         runs[i].direction == HB_DIRECTION_LTR ? "LTR" : "RTL",
    //         tag_str
    //     );
    // }

    size_t width = 1280;
    size_t height = 720;

    unsigned int font_size = 28;
    const char *font_path = "./asset/NotoSans-Regular.ttf";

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

    error = FT_Set_Pixel_Sizes(face, 0, font_size);
    if (error) {
        fprintf(stderr, "Error(%d): Failed to set pixel size\n", error);
        return 1;
    }

    // const char *text = "Desh";
    // const char *text = "नमस्ते, आप कैसे हैं";
    // const char *text = "चूंकि मानव अधिकारों के प्रति उपेक्षा";
    // const char *text = "चूंकि मानव अधिकारों के प्रति उपेक्षा और घृणा के फलस्वरूप ही ऐसे बर्बर कार्य हुए जिनसे मनुष्य";
    // const char *text = "किसी व्यक्ति की एकान्तता, परिवार, घर या पत्रव्यवहार के प्रति कोई मनमाना हस्तक्षेप न किया जाएगा, न किसी के सम्मान और ख्याति पर कोई आक्षेप हो सकेगा। ऐसे हस्तक्षेप या आधेपों के विरुद्ध प्रत्येक को क़ानूनी रक्षा का अधिकार प्राप्त है। रत्येक व्यक्ति को विचार, अन्तरात्मा और धर्म की आज़ादी का अधिकार है। इस अधिकार के अन्तर्गत अपना धर्म या विश्वास बदलने और अकेले या दूसरों के साथ मिलकर तथा सार्वजनिक रूप में अथवा निजी तोर पर अपने धर्म या विश्वास को शिक्षा, क्रिया, उपासना, तथा व्यवहार के द्वारा प्रकट करने की स्वतन्त्रता है।";
    const char *text = "hello नमस्ते cześć もしもし привіт 안녕 مرحبًا 👋😀🎷🇯🇵☝🏾"
                       " hello नमस्ते cześć もしもし привіт 안녕 مرحبًا 👋😀🎷🇯🇵☝🏾"
                       " hello नमस्ते cześć もしもし привіт 안녕 مرحبًا 👋😀🎷🇯🇵☝🏾"
                       " hello नमस्ते cześć もしもし привіт 안녕 مرحبًا 👋😀🎷🇯🇵☝🏾"
                       " hello नमस्ते cześć もしもし привіт 안녕 مرحبًا 👋😀🎷🇯🇵☝🏾";
    // const char *text = "لمّا كان الاعتراف بالكرامة مرحبًا";
    // const char *text = "Lorem ipsum dolor sit amet, consectetur adipiscing elit. Ut gravida, sem vel facilisis porttitor, tortor diam suscipit ipsum, at tristique nulla urna in ex. In hac habitasse platea dictumst. Cras faucibus ut dolor eu ornare. Donec eu rutrum elit. Nunc vitae libero sollicitudin, dictum quam quis, accumsan dui. Sed congue euismod dui, finibus semper quam feugiat consectetur. Integer aliquet vel odio in pulvinar. Vestibulum lobortis erat non nisl pretium tempus. Donec vestibulum sem eu erat luctus eleifend. Pellentesque at dictum tortor. Morbi ac porta ligula. Etiam euismod non ex at vestibulum. Nam in ante vel orci sodales tristique id vitae arcu. Ut quis feugiat magna, sed facilisis diam. Cras orci augue, porttitor et hendrerit vitae, suscipit ac enim.";
    // const char *text = "hello how are you doing?";
    // const char *text = "नमस्ते, आप कैसे हैं";
    // const char *text = "cześć, jak się masz?";
    // const char *text = "привіт, як справи?";
    // const char *text = "こんにちは ラーメン";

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

    hb_font_t *font = hb_ft_font_create_referenced(face);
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

    const char *font_paths[] = {
        // "./asset/Poppins-Regular.ttf", // primary — Latin
        // "../asset/NotoSansDevanagari-Regular.ttf", // Devanagari
        // "../asset/NotoColorEmoji.ttf", // emoji fallback
        "./asset/NotoSans-Regular.ttf",
        "./asset/NotoSansArabic-Regular.ttf",
        "./asset/NotoEmoji-Regular.ttf",
        "./asset/NotoSansJP-Regular.ttf",
        "./asset/NotoSansKR-Regular.ttf",
    };
    FontList fonts = load_fonts(library, font_paths, sizeof(font_paths) / sizeof(font_paths[0]), font_size);

    size_t run_count;
    TextRun *runs = itemize(text, &fonts, &run_count);
    for (size_t i = 0; i < run_count; ++i) {
        hb_tag_t script_tag = hb_script_to_iso15924_tag(runs[i].script);
        char tag_str[5];

        hb_tag_to_string(script_tag, tag_str);
        tag_str[4] = '\0'; // Ensure null-termination

        printf(
            "Run %zu: \"%.*s\" direction=%s script=%s\n",
            i,
            (int)(runs[i].byte_end - runs[i].byte_start),
            text + runs[i].byte_start,
            runs[i].direction == HB_DIRECTION_LTR ? "LTR" : "RTL",
            tag_str
        );
    }

    ShapedRun *shaped = shape_runs(runs, run_count, text);

    hb_position_t max_width = (width - 200) << 6;
    size_t line_count;
    LineRange *lines = wrap_runs(text, shaped, run_count, max_width, &line_count);

    hb_position_t line_height = face->size->metrics.height;
    hb_position_t cursor_y = face->size->metrics.ascender;

    for (size_t li = 0; li < line_count; ++li) {
        draw_line(fb, shaped, &lines[li], 0 << 6, cursor_y);
        // cursor_y += line_height;
        cursor_y += runs[lines[li].start.run_idx].font->ft_face->size->metrics.height;
    }

    // Cleanup
    free(lines);
    for (size_t i = 0; i < run_count; ++i)
        hb_buffer_destroy(shaped[i].buf);
    free(shaped);
    free(runs);
    for (size_t i = 0; i < fonts.count; ++i) {
        hb_font_destroy(fonts.fonts[i].hb_font);
        FT_Done_Face(fonts.fonts[i].ft_face);
    }
    free(fonts.fonts);
    //

    // draw_text(fb, library, face, font_size, text, runs, runs_count);

    // SetConfigFlags(FLAG_WINDOW_RESIZABLE);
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
        // if (IsWindowResized()) {
        //     int new_width = GetScreenWidth();
        //     int new_height = GetScreenHeight();

        //     Pixel *new_pixels = malloc(new_width * new_height * sizeof(Pixel));
        //     if (fb.pixels == NULL) {
        //         fprintf(stderr, "Failed to allocate framebuffer\n");
        //         return 1;
        //     }

        //     for (size_t i = 0; i < new_width * new_height; ++i) {
        //         new_pixels[i] = (Pixel) {
        //             .r = 0, .g = 0, .b = 0, .a = 255
        //         };
        //     }

        //     free(fb.pixels);

        //     fb.pixels = new_pixels;
        //     fb.width = new_width;
        //     fb.height = new_height;

        //     // draw_text(fb.pixels, );
        //     draw_text(fb, library, face, font_size, text, runs, runs_count);

        //     UnloadTexture(texture);

        //     Image image = {
        //         .data = fb.pixels,
        //         .width = fb.width,
        //         .height = fb.height,
        //         .mipmaps = 1,
        //         .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
        //     };

        //     texture = LoadTextureFromImage(image);
        // }

        UpdateTexture(texture, fb.pixels);

        BeginDrawing();

        ClearBackground(BLACK);
        DrawTexture(texture, 0, 0, WHITE);
        DrawFPS(GetScreenWidth() - 80, GetScreenHeight() - 20);

        EndDrawing();
    }

    UnloadTexture(texture);
    CloseWindow();

    // write_ppm(fb);

    // free everything
    // hb_buffer_destroy(buf);

    FT_Done_Face(face);
    FT_Done_FreeType(library);

    free(fb.pixels);

    return 0;
}
