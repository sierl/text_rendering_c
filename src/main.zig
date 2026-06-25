const std = @import("std");
const Io = std.Io;

const ft = @import("ft");

pub fn main(init: std.process.Init) !void {
    // // Prints to stderr, unbuffered, ignoring potential errors.
    // std.debug.print("All your {s} are belong to us.\n", .{"codebase"});

    // // This is appropriate for anything that lives as long as the process.
    // const arena: std.mem.Allocator = init.arena.allocator();

    // // Accessing command line arguments:
    // const args = try init.minimal.args.toSlice(arena);
    // for (args) |arg| {
    //     std.log.info("arg: {s}", .{arg});
    // }

    // // In order to do I/O operations need an `Io` instance.
    const io = init.io;
    _ = io;

    // // Stdout is for the actual output of your application, for example if you
    // // are implementing gzip, then only the compressed bytes should be sent to
    // // stdout, not any debugging messages.
    // var stdout_buffer: [1024]u8 = undefined;
    // var stdout_file_writer: Io.File.Writer = .init(.stdout(), io, &stdout_buffer);
    // const stdout_writer = &stdout_file_writer.interface;

    // try stdout_writer.flush(); // Don't forget to flush!

    std.log.info("Stassrt", .{});

    var library: ft.FT_Library = undefined;
    if (ft.FT_Init_FreeType(&library) != 0) {
        return error.FreeTypeInitFailed;
    }
    defer _ = ft.FT_Done_FreeType(library);
    std.log.info("end", .{});
}
