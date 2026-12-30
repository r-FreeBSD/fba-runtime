extern "c" fn fba_probe(language: [*:0]const u8) c_int;
extern "c" fn exit(status: c_int) noreturn;

pub fn main() void {
    exit(fba_probe("Zig"));
}
