# mmFree: tell the display-list cache which heap pages were freed. A cached
# list trusted to be unchanged (S3D_DL_TRUST, gx_dlcache.c) must be checked
# again once the memory it lived in is freed, or a new list allocated at the
# same address replays the old geometry (heap page generations).
s|^void mmFree(void\* p)$|void gx_dl_heap_freed(const void* p, unsigned int size);\n&|
s|^                    heapFree(region, i);$|                    gx_dl_heap_freed(p, (unsigned int)base[i].size);\n&|
