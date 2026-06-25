const std = @import("std");
const Io = std.Io;

const ft = @import("freetype");

pub fn main() !void {
    std.debug.print("Start\n", .{});

    var library: ft.FT_Library = undefined;
    if (ft.FT_Init_FreeType(&library) != 0) {
        return error.FreeTypeInitFailed;
    }
    defer _ = ft.FT_Done_FreeType(library);

    std.debug.print("end\n", .{});
}
