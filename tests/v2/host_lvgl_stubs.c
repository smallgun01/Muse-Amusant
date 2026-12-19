/* Host stubs for the pieces of LVGL 9.6 that the font code references but the glyph and caption
 * regression never reaches (file-system fonts, image cache, the default font, the allocator).
 * Only used by tests/v2/run_noto_tc_caption.py. */
#include <stdlib.h>
#include "lvgl.h"

void *lv_malloc(size_t size) { return malloc(size); }
void *lv_malloc_zeroed(size_t size) { return calloc(1, size); }
void lv_free(void *data) { free(data); }

const lv_font_t lv_font_montserrat_14 = {0};

lv_fs_res_t lv_fs_open(lv_fs_file_t *file, const char *path, lv_fs_mode_t mode)
{
    (void)file; (void)path; (void)mode;
    return LV_FS_RES_NOT_IMP;
}
lv_fs_res_t lv_fs_close(lv_fs_file_t *file)
{
    (void)file;
    return LV_FS_RES_NOT_IMP;
}
lv_fs_res_t lv_fs_write(lv_fs_file_t *file, const void *buf, uint32_t btw, uint32_t *bw)
{
    (void)file; (void)buf; (void)btw; (void)bw;
    return LV_FS_RES_NOT_IMP;
}
void lv_image_cache_drop(const void *src) { (void)src; }
