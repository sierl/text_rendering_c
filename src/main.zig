const std = @import("std");
const Io = std.Io;

const ft = @import("freetype");
const rl = @import("raylib");

const Pixel = extern struct {
    r: u8,
    g: u8,
    b: u8,
    a: u8,
};

fn write_ppm(framebuffer: []u8, width: usize, height: usize, io: std.Io) !void {
    std.debug.assert(framebuffer.len == (width * height * 4));

    const file = try Io.Dir.cwd().createFile(io, "image.ppm", .{});
    defer file.close(io);

    var buffer: [1024]u8 = undefined;
    var file_writer = file.writer(io, &buffer);
    var writer = &file_writer.interface;

    try writer.writeAll("P3\n");
    try writer.print("{} {}\n", .{ width, height });
    try writer.writeAll("255\n");

    const pixels = std.mem.bytesAsSlice(Pixel, framebuffer);
    for (pixels) |p| {
        // blend alpha with background into pixels
        try writer.print("{} {} {}\n", .{ p.r, p.g, p.b });
    }
}

fn blend_channel(fg: u8, bg: u8, alpha: u8) u8 {
    const a: u16 = alpha;

    return @intCast((a * fg + (255 - a) * bg) / 255);
}

// TODO: For ideal rendering on a screen this function should perform linear blending with gamma correction,
// using the bitmap as an alpha channel.
fn draw_bitmap(
    framebuffer: []Pixel,
    framebuffer_width: usize,
    framebuffer_height: usize,
    bitmap: ft.FT_Bitmap,
    left: isize,
    top: isize,
    foreground_color: Pixel,
) void {
    for (0..bitmap.rows) |y| {
        const dest_y = top + @as(isize, @intCast(y));
        if (dest_y < 0 or dest_y >= @as(isize, @intCast(framebuffer_height))) continue;

        for (0..bitmap.width) |x| {
            const dest_x = left + @as(isize, @intCast(x));
            if (dest_x < 0 or dest_x >= @as(isize, @intCast(framebuffer_width))) continue;

            const coverage = bitmap.buffer[(y * @as(usize, @intCast(bitmap.pitch))) + x];
            if (coverage == 0) continue;

            const idx = (@as(usize, @intCast(dest_y)) * framebuffer_width) + @as(usize, @intCast(dest_x));

            const background_color = framebuffer[idx];
            framebuffer[idx] = Pixel{
                .r = blend_channel(foreground_color.r, background_color.r, coverage),
                .g = blend_channel(foreground_color.g, background_color.g, coverage),
                .b = blend_channel(foreground_color.b, background_color.b, coverage),
                .a = 255,
            };
        }
    }
}

pub fn main(init: std.process.Init) !void {
    std.debug.print("Start\n", .{});

    const width = 1280;
    const height = 720;

    const allocator = init.arena.allocator();
    const framebuffer = try allocator.alloc(Pixel, width * height);
    defer allocator.free(framebuffer);

    @memset(framebuffer, Pixel{ .r = 0, .g = 0, .b = 0, .a = 255 });

    // Initialize library
    var library: ft.FT_Library = undefined;
    var error_code = ft.FT_Init_FreeType(&library);
    if (error_code != ft.FT_Err_Ok) {
        std.debug.print("Failed to initialize freetype. Error code = {}\n", .{error_code});
        return error.FreeTypeInitFailed;
    }

    defer _ = ft.FT_Done_FreeType(library);

    // Load font face
    var face: ft.FT_Face = undefined;
    error_code = ft.FT_New_Face(library, "asset/Poppins-Regular.ttf", 0, &face);
    if (error_code == ft.FT_Err_Unknown_File_Format) {
        std.debug.print("Error: font is of unknown format\n", .{});
        return error.FreeTypeUnknownFileFormat;
    } else if (error_code != ft.FT_Err_Ok) {
        std.debug.print("Error: unable to load font file. Error code = {}\n", .{error_code});
        return error.FreeTypeErrorLoadingFont;
    }

    defer _ = ft.FT_Done_Face(face);

    std.debug.print("  num_glyphs = {any}\n", .{face.*.num_glyphs});
    std.debug.print("  units_per_EM = {any}\n", .{face.*.units_per_EM});
    std.debug.print("  num_fixed_sizes = {any}\n", .{face.*.num_fixed_sizes});

    // Set font size
    error_code = ft.FT_Set_Pixel_Sizes(face, 0, 48);
    if (error_code != ft.FT_Err_Ok) {
        std.debug.print("Error({any}): unable to set pixel size\n", .{error_code});
        return error.FreeTypeFailedSetPixelSize;
    }

    var pen_x: isize = 100;
    const pen_y: isize = 100;

    // var utf8_view = try std.unicode.Utf8View.init("Desh");
    var utf8_view = try std.unicode.Utf8View.init("नमस्ते, आप कैसे हैं");
    var utf8_iterator = utf8_view.iterator();
    while (utf8_iterator.nextCodepoint()) |codepoint| {
        // load glyph image into the slot (erase previous one)
        error_code = ft.FT_Load_Char(face, codepoint, ft.FT_LOAD_RENDER);
        if (error_code != ft.FT_Err_Ok) {
            std.debug.print("Error({any}): unable to load character\n", .{error_code});
            return error.FreeTypeFailedLoadChar;
        }

        const slot = face.*.glyph;

        draw_bitmap(
            framebuffer,
            width,
            height,
            slot.*.bitmap,
            pen_x + @as(isize, slot.*.bitmap_left),
            pen_y - @as(isize, slot.*.bitmap_top),
            Pixel{ .r = 255, .g = 0, .b = 0, .a = 255 },
        );

        pen_x += slot.*.advance.x >> 6;
    }

    rl.initWindow(width, height, "Framebuffer");
    defer rl.closeWindow();

    rl.setTargetFPS(60);

    const image = rl.Image{
        .data = framebuffer.ptr,
        .width = width,
        .height = height,
        .mipmaps = 1,
        .format = rl.PixelFormat.uncompressed_r8g8b8a8,
    };

    const texture = try rl.loadTextureFromImage(image);
    defer rl.unloadTexture(texture);

    while (!rl.windowShouldClose()) {
        // Upload framebuffer to GPU
        rl.updateTexture(texture, framebuffer.ptr);

        rl.beginDrawing();
        defer rl.endDrawing();

        rl.clearBackground(rl.Color.black);

        rl.drawTexture(texture, 0, 0, rl.Color.white);
    }

    // try write_ppm(std.mem.sliceAsBytes(framebuffer), width, height, init.io);

    std.debug.print("end\n", .{});
}
