#include "image/image_internal.h"

#include "platform/dmfm.h"

#include <stdio.h>
#include <jpeglib.h>
#include <jerror.h>
#include <limits.h>
#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define JPEG_PROGRESSIVE_MAX_COEFF_BYTES (10u * 1024u * 1024u)

struct jpeg_error_ctx {
    struct jpeg_error_mgr pub;
    jmp_buf jump;
    char message[JMSG_LENGTH_MAX];
    bool truncated;
};

struct jpeg_ctx {
    struct jpeg_decompress_struct cinfo;
    struct jpeg_error_ctx err;
    bool created;
    uint32_t *pixels;
    uint32_t *midrow;
    JSAMPLE *rows;
    JSAMPROW *row_ptrs;
};

static int jpeg_progressive_coeff_bytes(const struct jpeg_decompress_struct *cinfo,
                                        uint64_t *bytes_out)
{
    uint64_t total = 0;
    if (cinfo->num_components <= 0 || cinfo->max_h_samp_factor <= 0 ||
        cinfo->max_v_samp_factor <= 0) {
        return -1;
    }
    for (int ci = 0; ci < cinfo->num_components; ci++) {
        const jpeg_component_info *comp = &cinfo->comp_info[ci];
        if (comp->h_samp_factor <= 0 || comp->v_samp_factor <= 0) {
            return -1;
        }
        uint64_t wb =
            ((uint64_t)cinfo->image_width * (uint64_t)comp->h_samp_factor +
             (uint64_t)cinfo->max_h_samp_factor * DCTSIZE - 1u) /
            ((uint64_t)cinfo->max_h_samp_factor * DCTSIZE);
        uint64_t hb =
            ((uint64_t)cinfo->image_height * (uint64_t)comp->v_samp_factor +
             (uint64_t)cinfo->max_v_samp_factor * DCTSIZE - 1u) /
            ((uint64_t)cinfo->max_v_samp_factor * DCTSIZE);
        uint64_t hpad = (uint64_t)comp->h_samp_factor;
        uint64_t vpad = (uint64_t)comp->v_samp_factor;
        uint64_t cols = ((wb + hpad - 1u) / hpad) * hpad;
        uint64_t rows = ((hb + vpad - 1u) / vpad) * vpad;
        if (cols != 0 && rows > UINT64_MAX / cols) {
            return -1;
        }
        uint64_t blocks = cols * rows;
        if (blocks > UINT64_MAX / sizeof(JBLOCK) ||
            total > UINT64_MAX - blocks * sizeof(JBLOCK)) {
            return -1;
        }
        total += blocks * sizeof(JBLOCK);
    }
    *bytes_out = total;
    return 0;
}

static void jpeg_error_exit(j_common_ptr cinfo)
{
    struct jpeg_error_ctx *err = (struct jpeg_error_ctx *)cinfo->err;
    (*cinfo->err->format_message)(cinfo, err->message);
    longjmp(err->jump, 1);
}

static void jpeg_emit_message(j_common_ptr cinfo, int msg_level)
{
    struct jpeg_error_ctx *err = (struct jpeg_error_ctx *)cinfo->err;
    if (msg_level < 0) {
        if (cinfo->err->msg_code == JWRN_JPEG_EOF) {
            err->truncated = true;
        }
        cinfo->err->num_warnings++;
    }
}

static struct jpeg_ctx *jpeg_ctx_open(const unsigned char *data, size_t len)
{
    if (data == NULL || len == 0 || len > (size_t)ULONG_MAX) {
        return NULL;
    }
    struct jpeg_ctx *j = dmfm_calloc(1, sizeof(*j));
    if (j == NULL) {
        return NULL;
    }
    j->cinfo.err = jpeg_std_error(&j->err.pub);
    j->err.pub.error_exit = jpeg_error_exit;
    j->err.pub.emit_message = jpeg_emit_message;
    if (setjmp(j->err.jump) != 0) {
        if (j->created) {
            jpeg_destroy_decompress(&j->cinfo);
        }
        DMFM_FREE(j->row_ptrs);
        DMFM_FREE(j->rows);
        DMFM_FREE(j->midrow);
        DMFM_FREE(j->pixels);
        DMFM_FREE(j);
        return NULL;
    }
    jpeg_create_decompress(&j->cinfo);
    j->created = true;
    jpeg_mem_src(&j->cinfo, data, (unsigned long)len);
    return j;
}

static void jpeg_ctx_close(struct jpeg_ctx *j)
{
    if (j == NULL) {
        return;
    }
    if (j->created) {
        jpeg_destroy_decompress(&j->cinfo);
    }
    DMFM_FREE(j->row_ptrs);
    DMFM_FREE(j->rows);
    DMFM_FREE(j->midrow);
    DMFM_FREE(j->pixels);
    DMFM_FREE(j);
}

int image_codec_jpeg_probe(const unsigned char *data, size_t len, int *width,
                           int *height, char *err, size_t errlen)
{
    struct jpeg_ctx *j = jpeg_ctx_open(data, len);
    if (j == NULL) {
        image_codec_error(err, errlen,
                          len > (size_t)ULONG_MAX || data == NULL || len == 0
                              ? "invalid image data"
                              : "invalid JPEG data");
        return -1;
    }
    if (setjmp(j->err.jump) != 0) {
        image_codec_error(err, errlen,
                          j->err.message[0] != '\0' ? j->err.message : "invalid JPEG data");
        jpeg_ctx_close(j);
        return -1;
    }
    if (jpeg_read_header(&j->cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "invalid JPEG header");
        return -1;
    }
    long w = (long)j->cinfo.image_width;
    long h = (long)j->cinfo.image_height;
    if (w <= 0 || h <= 0 || w > IMAGE_MAX_DIMENSION || h > IMAGE_MAX_DIMENSION) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "image is too large");
        return -1;
    }
    if (width != NULL) {
        *width = (int)w;
    }
    if (height != NULL) {
        *height = (int)h;
    }
    jpeg_ctx_close(j);
    return 0;
}

int image_codec_jpeg_decode(const unsigned char *data, size_t len,
                            const struct image_limits *limits,
                            struct image_decoded *out, char *err, size_t errlen)
{
    struct jpeg_ctx *j = jpeg_ctx_open(data, len);
    if (j == NULL) {
        image_codec_error(err, errlen,
                          len > (size_t)ULONG_MAX || data == NULL || len == 0
                              ? "invalid image data"
                              : "invalid JPEG data");
        return -1;
    }
    if (setjmp(j->err.jump) != 0) {
        image_codec_error(err, errlen,
                          j->err.message[0] != '\0' ? j->err.message : "invalid JPEG data");
        jpeg_ctx_close(j);
        return -1;
    }
    if (jpeg_read_header(&j->cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "invalid JPEG header");
        return -1;
    }
    long nw = (long)j->cinfo.image_width;
    long nh = (long)j->cinfo.image_height;
    if (nw <= 0 || nh <= 0 || nw > IMAGE_MAX_DIMENSION || nh > IMAGE_MAX_DIMENSION ||
        j->cinfo.data_precision != 8) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "unsupported or oversized JPEG");
        return -1;
    }
    if (j->cinfo.progressive_mode) {
        uint64_t coeff_bytes = 0;
        if (jpeg_progressive_coeff_bytes(&j->cinfo, &coeff_bytes) != 0 ||
            coeff_bytes > JPEG_PROGRESSIVE_MAX_COEFF_BYTES) {
            jpeg_ctx_close(j);
            image_codec_error(err, errlen, "JPEG is too large");
            return -1;
        }
    }
    int target_w = 0;
    int target_h = 0;
    if (image_plan_size((int)nw, (int)nh, limits->max_width, limits->max_height,
                        limits->max_pixels, &target_w, &target_h) != 0) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "image is too large");
        return -1;
    }

    j->cinfo.out_color_space = JCS_RGB;
    j->cinfo.do_fancy_upsampling = FALSE;
    j->cinfo.do_block_smoothing = FALSE;
    double rw = (double)target_w / (double)nw;
    double rh = (double)target_h / (double)nh;
    double ratio = j->cinfo.progressive_mode ? (rw < rh ? rw : rh) : (rw > rh ? rw : rh);
    int scale;
    if (j->cinfo.progressive_mode) {
        if (ratio >= 1.0) {
            scale = 8;
        } else {
            scale = (int)(ratio * 8.0 + 1e-9);
            if (scale < 1) {
                scale = 1;
            }
            if (scale > 8) {
                scale = 8;
            }
        }
    } else {
        if (ratio >= 1.0) {
            scale = 8;
        } else {
            scale = (int)(ratio * 8.0 - 1e-9);
            if ((double)scale < ratio * 8.0) {
                scale++;
            }
            if (scale < 1) {
                scale = 1;
            }
            if (scale > 8) {
                scale = 8;
            }
        }
    }
    j->cinfo.scale_num = (unsigned int)scale;
    j->cinfo.scale_denom = 8;
    if (!jpeg_start_decompress(&j->cinfo)) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "JPEG decode suspended");
        return -1;
    }
    if (j->err.truncated) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "truncated JPEG");
        return -1;
    }
    long iw = (long)j->cinfo.output_width;
    long ih = (long)j->cinfo.output_height;
    int comps = j->cinfo.output_components;
    if (iw <= 0 || ih <= 0 || iw > IMAGE_MAX_DIMENSION || ih > IMAGE_MAX_DIMENSION ||
        (comps != 3 && comps != 1)) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "unsupported JPEG output");
        return -1;
    }
    int dst_w = iw < target_w ? (int)iw : target_w;
    int dst_h = ih < target_h ? (int)ih : target_h;
    if (dst_w < 1) {
        dst_w = 1;
    }
    if (dst_h < 1) {
        dst_h = 1;
    }
    if ((uint64_t)dst_w * (uint64_t)dst_h > (uint64_t)limits->max_pixels &&
        limits->max_pixels > 0) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "image is too large");
        return -1;
    }
    if ((size_t)dst_w > SIZE_MAX / sizeof(uint32_t) / (size_t)dst_h) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "image is too large");
        return -1;
    }
    j->pixels = dmfm_malloc((size_t)dst_w * (size_t)dst_h * sizeof(uint32_t));
    j->midrow = dmfm_malloc((size_t)iw * sizeof(uint32_t));
    int rec = j->cinfo.rec_outbuf_height;
    if (rec < 1) {
        rec = 1;
    }
    if (rec > 32) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "invalid JPEG scanline height");
        return -1;
    }
    if ((size_t)iw > SIZE_MAX / (size_t)comps / (size_t)rec) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "image is too large");
        return -1;
    }
    j->rows = dmfm_malloc((size_t)rec * (size_t)iw * (size_t)comps);
    j->row_ptrs = dmfm_malloc((size_t)rec * sizeof(JSAMPROW));
    if (j->pixels == NULL || j->midrow == NULL || j->rows == NULL ||
        j->row_ptrs == NULL) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "out of memory");
        return -1;
    }
    for (int r = 0; r < rec; r++) {
        j->row_ptrs[r] = j->rows + (size_t)r * (size_t)iw * (size_t)comps;
    }
    struct image_decoded result = { 0 };
    result.pixels = j->pixels;
    result.pixel_width = dst_w;
    result.pixel_height = dst_h;
    result.natural_width = (int)nw;
    result.natural_height = (int)nh;
    while (j->cinfo.output_scanline < j->cinfo.output_height) {
        JDIMENSION before = j->cinfo.output_scanline;
        JDIMENSION got = jpeg_read_scanlines(&j->cinfo, j->row_ptrs, (JDIMENSION)rec);
        if (got == 0) {
            jpeg_ctx_close(j);
            image_codec_error(err, errlen, "truncated JPEG");
            return -1;
        }
        for (JDIMENSION k = 0; k < got; k++) {
            const JSAMPLE *src = j->row_ptrs[k];
            for (long x = 0; x < iw; x++) {
                if (comps == 3) {
                    unsigned r = src[x * 3 + 0];
                    unsigned g = src[x * 3 + 1];
                    unsigned b = src[x * 3 + 2];
                    j->midrow[x] = image_pack_rgba(r, g, b, 255);
                } else {
                    unsigned g = src[x];
                    j->midrow[x] = image_pack_rgba(g, g, g, 255);
                }
            }
            image_store_row(&result, (int)iw, (int)ih, (int)(before + k), j->midrow);
        }
    }
    if (j->err.truncated || !jpeg_finish_decompress(&j->cinfo)) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "truncated JPEG");
        return -1;
    }
    if (j->err.truncated) {
        jpeg_ctx_close(j);
        image_codec_error(err, errlen, "truncated JPEG");
        return -1;
    }
    /* Transfer ownership of the checked pixel block to the caller. */
    *out = result;
    j->pixels = NULL;
    jpeg_ctx_close(j);
    return 0;
}
