// Host entry: loads image.bin at the recompiled base and calls the NSO entry.
#include "botw_rt.h"

int main(int argc, char** argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s image.bin base_hex\n", argv[0]); return 1; }
    uint64_t base = strtoull(argv[2], nullptr, 16);
    rt_mem_init();
    FILE* f = fopen(argv[1], "rb");
    if (!f) { perror("image"); return 1; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (fread(g_mem + base, 1, n, f) != (size_t)n) return 1;
    fclose(f);
    rt_register_all();
    Ctx c;
    c.sp = 0x30000000ull;               // guest stack (1 MiB below this, mapped lazily by the OS)
    c.tpidr_el0 = 0x31000000ull;        // TLS block
    rt_call(c, base);                   // NSO entry (_start)
    return 0;
}
