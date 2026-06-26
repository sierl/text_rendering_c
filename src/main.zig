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
    error_code = ft.FT_New_Face(library, "asset/OpenSans-Regular.ttf", 0, &face);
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

    var utf8_view = try std.unicode.Utf8View.init("Desh");
    var utf8_iterator = utf8_view.iterator();
    while (utf8_iterator.nextCodepoint()) |codepoint| {
        std.debug.print("{u}\n", .{codepoint});

        // Load glyph
        const glyph_index = ft.FT_Get_Char_Index(face, codepoint);
        std.debug.print("glyph index = {any}\n", .{glyph_index});

        error_code = ft.FT_Load_Glyph(face, glyph_index, ft.FT_LOAD_DEFAULT);
        if (error_code != ft.FT_Err_Ok) {
            std.debug.print("Error({any}): unable to load glyph\n", .{error_code});
            return error.FreeTypeFailedSetPixelSize;
        }

        error_code = ft.FT_Render_Glyph(face.*.glyph, ft.FT_RENDER_MODE_NORMAL);
        if (error_code != ft.FT_Err_Ok) {
            std.debug.print("Error({any}): unable to render glyph\n", .{error_code});
            return error.FreeTypeFailedSetPixelSize;
        }

        for (0..face.*.glyph.*.bitmap.rows) |y| {
            for (0..face.*.glyph.*.bitmap.width) |x| {
                framebuffer[((y + 100 - @as(usize, @intCast(face.*.glyph.*.bitmap_top))) * width) + (x + @as(usize, @intCast(pen_x)))] = Pixel{ .r = face.*.glyph.*.bitmap.buffer[(y * face.*.glyph.*.bitmap.width) + x], .g = 0, .b = 0, .a = 255 };
            }
        }

        pen_x += face.*.glyph.*.advance.x >> 6;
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
