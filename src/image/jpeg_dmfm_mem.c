/* DMFM-backed libjpeg memory manager (replaces jmemnobs.c). */
#define JPEG_INTERNALS
#include "jinclude.h"
#include "jpeglib.h"
#include "jerror.h"
#include "jmemsys.h"

#include "platform/dmfm.h"

#include <stddef.h>

GLOBAL(void *)
jpeg_get_small(j_common_ptr cinfo, size_t sizeofobject)
{
    (void)cinfo;
    return dmfm_malloc(sizeofobject);
}

GLOBAL(void)
jpeg_free_small(j_common_ptr cinfo, void *object, size_t sizeofobject)
{
    (void)cinfo;
    (void)sizeofobject;
    dmfm_free(object);
}

GLOBAL(void *)
jpeg_get_large(j_common_ptr cinfo, size_t sizeofobject)
{
    (void)cinfo;
    return dmfm_malloc(sizeofobject);
}

GLOBAL(void)
jpeg_free_large(j_common_ptr cinfo, void *object, size_t sizeofobject)
{
    (void)cinfo;
    (void)sizeofobject;
    dmfm_free(object);
}

GLOBAL(size_t)
jpeg_mem_available(j_common_ptr cinfo, size_t min_bytes_needed,
                   size_t max_bytes_needed, size_t already_allocated)
{
    (void)min_bytes_needed;
    if (cinfo != NULL && cinfo->mem != NULL && cinfo->mem->max_memory_to_use) {
        if ((size_t)cinfo->mem->max_memory_to_use > already_allocated) {
            return cinfo->mem->max_memory_to_use - already_allocated;
        }
        return 0;
    }
    return max_bytes_needed;
}

GLOBAL(void)
jpeg_open_backing_store(j_common_ptr cinfo, backing_store_ptr info,
                        long total_bytes_needed)
{
    (void)info;
    (void)total_bytes_needed;
    ERREXIT(cinfo, JERR_NO_BACKING_STORE);
}

GLOBAL(long)
jpeg_mem_init(j_common_ptr cinfo)
{
    (void)cinfo;
    return 0;
}

GLOBAL(void)
jpeg_mem_term(j_common_ptr cinfo)
{
    (void)cinfo;
}
