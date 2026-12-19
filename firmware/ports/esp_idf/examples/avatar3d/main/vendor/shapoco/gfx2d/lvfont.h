#ifndef SHAPOGFX2D_LVFONT_H
#define SHAPOGFX2D_LVFONT_H

//--------------------------------------------------------------------------------
// The data structures of LVGL's bitmap fonts ("fmt_txt", the output of
// lv_font_conv --format lvgl and of the online converter at lvgl.io), as
// ShapoGFX reads them. Usable from C and C++.
//
// Derived from LVGL (https://github.com/lvgl/lvgl, MIT license, see LICENSE):
// src/font/lv_font.h and lv_font_fmt_txt.h of LVGL v9. The field names and the
// meaning of every field are those of LVGL, so that the generated font files
// compile unchanged. Two things differ from LVGL on purpose:
// - The members of lv_font_t are declared in the order lv_font_conv
//   initializes them, so that a generated .c file also compiles as C++ (a
//   C++ compiler rejects designated initializers out of declaration order).
//   The layout therefore differs from LVGL's lv_font_t: a font compiled
//   against the real lvgl.h cannot be passed to ShapoGFX, and vice versa.
// - In C++ everything lives in shapoco::gfx2d, so that this header never
//   collides with LVGL itself in the same translation unit.
//
// LV_FONT_FMT_TXT_LARGE is not supported (bitmap_index is 20 bits, so a
// font holds up to 1 MB of bitmaps, and a glyph is up to 255 pixels wide and
// tall). The bitmaps are read as LVGL stores them: a continuous bit stream,
// MSB first, bpp 1 / 2 / 3 / 4 / 8 (3 only in compressed fonts), rows padded
// to `stride` bytes when it is not 0, compressed with LVGL's RLE when
// bitmap_format is not LV_FONT_FMT_TXT_PLAIN.
//--------------------------------------------------------------------------------

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
namespace shapoco {
namespace gfx2d {
#endif

typedef struct _lv_font_t lv_font_t;
// Opaque here: the two function pointers of lv_font_t take them, and
// ShapoGFX never calls those functions
typedef struct _lv_font_glyph_dsc_t lv_font_glyph_dsc_t;
typedef struct _lv_draw_buf_t lv_draw_buf_t;

/** The bitmaps might be upscaled by 3 to achieve subpixel rendering (not
 * supported by ShapoGFX: such a font draws nothing). */
typedef enum {
  LV_FONT_SUBPX_NONE,
  LV_FONT_SUBPX_HOR,
  LV_FONT_SUBPX_VER,
  LV_FONT_SUBPX_BOTH,
} lv_font_subpx_t;

/** Adjust letter spacing for specific character pairs. */
typedef enum {
  LV_FONT_KERNING_NORMAL,
  LV_FONT_KERNING_NONE,
} lv_font_kerning_t;

/** Describe the properties of a font (declared in initializer order, see
 * above) */
struct _lv_font_t {
  /** Get a glyph's descriptor from a font (unused by ShapoGFX, which reads
   * the data of `dsc` directly) */
  bool (*get_glyph_dsc)(const lv_font_t *, lv_font_glyph_dsc_t *, uint32_t,
                        uint32_t);
  /** Get a glyph's bitmap from a font (unused by ShapoGFX) */
  const void *(*get_glyph_bitmap)(lv_font_glyph_dsc_t *, lv_draw_buf_t *);
  int32_t line_height; /**< The real line height where any text fits */
  int32_t base_line;   /**< Base line measured from the bottom of the line_height */
  int32_t cap_height;  /**< Cap height of the font (0 when the converter did not write it) */
  int32_t x_height;    /**< x-height of the font (0 when the converter did not write it) */
  uint8_t subpx : 2;   /**< An element of lv_font_subpx_t */
  uint8_t kerning : 1; /**< An element of lv_font_kerning_t */
  int8_t underline_position;  /**< Distance between the top of the underline and base line (< 0 means below the base line) */
  int8_t underline_thickness; /**< Thickness of the underline */
  uint8_t static_bitmap : 1;  /**< The bitmaps are stored as const (0 for a compressed font) */
  const void *dsc;            /**< The lv_font_fmt_txt_dsc_t of the font */
  const lv_font_t *fallback;  /**< Fallback font for missing glyphs, resolved recursively */
  void *user_data;            /**< Custom user data for the font */
};

/** This describes a glyph. */
typedef struct {
  uint32_t bitmap_index : 20; /**< Start index of the bitmap. A font can be max 1 MB. */
  uint32_t adv_w : 12;        /**< Draw the next glyph after this width. 8.4 format (real_value * 16 is stored). */
  uint8_t box_w;              /**< Width of the glyph's bounding box */
  uint8_t box_h;              /**< Height of the glyph's bounding box */
  int8_t ofs_x;               /**< x offset of the bounding box */
  int8_t ofs_y;               /**< y offset of the bounding box. Measured from the baseline, upwards */
} lv_font_fmt_txt_glyph_dsc_t;

/** Format of font character map. */
typedef enum {
  LV_FONT_FMT_TXT_CMAP_FORMAT0_FULL,
  LV_FONT_FMT_TXT_CMAP_SPARSE_FULL,
  LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY,
  LV_FONT_FMT_TXT_CMAP_SPARSE_TINY,
} lv_font_fmt_txt_cmap_type_t;

/**
 * Map codepoints to glyph descriptors (rcp = codepoint - range_start):
 *   FORMAT0_TINY: glyph_id = glyph_id_start + rcp
 *   FORMAT0_FULL: glyph_id = glyph_id_start + glyph_id_ofs_list[rcp]  (uint8_t list)
 *   SPARSE_TINY:  glyph_id = glyph_id_start + index of rcp in unicode_list
 *   SPARSE_FULL:  glyph_id = glyph_id_start + glyph_id_ofs_list[that index]  (uint16_t list)
 */
typedef struct {
  uint32_t range_start;         /**< First Unicode character of this range */
  uint16_t range_length;        /**< Number of Unicode characters of this range */
  uint16_t glyph_id_start;      /**< First glyph ID (array index of glyph_dsc) of this range */
  const uint16_t *unicode_list; /**< Sorted relative code points (the SPARSE formats) */
  const void *glyph_id_ofs_list; /**< uint8_t * (FORMAT0_FULL) or uint16_t * (SPARSE_FULL) */
  uint16_t list_length;         /**< Length of unicode_list and/or glyph_id_ofs_list */
  lv_font_fmt_txt_cmap_type_t type; /**< Type of this character map */
} lv_font_fmt_txt_cmap_t;

/** A simple mapping of kern values from pairs, sorted by left then right id */
typedef struct {
  const void *glyph_ids; /**< Pairs (left, right) of uint8_t or uint16_t ids */
  const int8_t *values;  /**< One value per pair */
  uint32_t pair_cnt : 30;
  uint32_t glyph_ids_size : 2; /**< 0: glyph_ids are uint8_t; 1: uint16_t */
} lv_font_fmt_txt_kern_pair_t;

/** Class based kern value storage:
 *   value = class_pair_values[(left_class_mapping[left] - 1) * right_class_cnt
 *                             + (right_class_mapping[right] - 1)]
 *   (a class of 0 has no kerning) */
typedef struct {
  const int8_t *class_pair_values;    /**< left_class_cnt * right_class_cnt values */
  const uint8_t *left_class_mapping;  /**< glyph_id -> class_id */
  const uint8_t *right_class_mapping; /**< glyph_id -> class_id */
  uint8_t left_class_cnt;
  uint8_t right_class_cnt;
} lv_font_fmt_txt_kern_classes_t;

/** Bitmap formats */
typedef enum {
  LV_FONT_FMT_TXT_PLAIN = 0,
  LV_FONT_FMT_TXT_COMPRESSED = 1,              /**< RLE, rows XORed with the previous one */
  LV_FONT_FMT_TXT_COMPRESSED_NO_PREFILTER = 2, /**< RLE only */
} lv_font_fmt_txt_bitmap_format_t;

/** The data of a font */
typedef struct {
  const uint8_t *glyph_bitmap;                   /**< The bitmaps of all glyphs */
  const lv_font_fmt_txt_glyph_dsc_t *glyph_dsc; /**< The glyphs (id 0 is reserved) */
  const lv_font_fmt_txt_cmap_t *cmaps;           /**< cmap_num character maps */
  const void *kern_dsc;    /**< lv_font_fmt_txt_kern_pair_t * or lv_font_fmt_txt_kern_classes_t * by kern_classes, or NULL */
  uint16_t kern_scale;     /**< Scale of the kern values, 12.4 */
  uint16_t cmap_num;       /**< Number of cmap tables */
  uint8_t bpp : 4;         /**< Bits per pixel: 1, 2, 3, 4, 8 */
  uint8_t kern_classes : 1; /**< Type of kern_dsc */
  uint8_t bitmap_format : 2; /**< lv_font_fmt_txt_bitmap_format_t */
  uint8_t stride;          /**< Bytes to which each bitmap row is padded (0: none, the rows are a continuous bit stream) */
} lv_font_fmt_txt_dsc_t;

#ifdef __cplusplus
}  // namespace gfx2d
}  // namespace shapoco
#endif

#endif  // SHAPOGFX2D_LVFONT_H
