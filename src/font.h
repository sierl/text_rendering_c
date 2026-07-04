#ifndef FONT_H
#define FONT_H

#include <freetype/freetype.h>
#include <hb-ft.h>

typedef int FontError;

typedef struct {
    FT_Library library;
    FT_Face face;
    unsigned int font_size_in_px;
} FontContext;

FontContext font_init() {
    //
}

#endif
