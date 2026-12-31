// Lists a folder, or prints a file, of a LittleFS image, with names of 64 at most, as Arduino's build has:   lfsread IMAGE PATH
#include "lfs.h"
#include <stdio.h>
static FILE *f;
static int rd(const struct lfs_config *c, lfs_block_t b, lfs_off_t o, void *p, lfs_size_t n) { fseek(f, (long)b * 4096 + o, 0); return fread(p, 1, n, f) == n ? 0 : LFS_ERR_IO; }
static int no(const struct lfs_config *c, lfs_block_t b, lfs_off_t o, const void *p, lfs_size_t n) { return LFS_ERR_IO; }
static int ne(const struct lfs_config *c, lfs_block_t b) { return LFS_ERR_IO; }
static int sy(const struct lfs_config *c) { return 0; }
int main(int a, char **v)
{
    f = fopen(v[1], "rb");
    struct lfs_config c = {.read = rd, .prog = no, .erase = ne, .sync = sy, .read_size = 128, .prog_size = 128, .block_size = 4096, .block_count = 0x1F0000 / 4096, .cache_size = 512, .lookahead_size = 128, .block_cycles = 512};
    static lfs_t l; static lfs_file_t h; static lfs_dir_t d; struct lfs_info i; char b[512]; int n;
    if ((n = lfs_mount(&l, &c))) { printf("can't be mounted: %d\n", n); return 1; }
    if (!lfs_file_open(&l, &h, v[2], LFS_O_RDONLY)) { while ((n = lfs_file_read(&l, &h, b, sizeof b)) > 0) fwrite(b, 1, n, stdout); return 0; }
    if (lfs_dir_open(&l, &d, v[2])) return 1;
    while (lfs_dir_read(&l, &d, &i) > 0) if (i.name[0] != '.') printf("%s\n", i.name);
    return 0;
}
