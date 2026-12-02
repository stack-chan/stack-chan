#ifndef STACKCHAN_AVDS_RASTER_H
#define STACKCHAN_AVDS_RASTER_H
#include <stdint.h>
#ifndef FTIMAGE_H_
#define FT_BEGIN_HEADER
#define FT_END_HEADER
#define FT_STATIC_BYTE_CAST(type, value) ((type)(unsigned char)(value))
#include "vendor/freetype/ftimage.h"
#undef FT_STATIC_BYTE_CAST
#undef FT_BEGIN_HEADER
#undef FT_END_HEADER
#endif

#define AVDS_RASTER_POOL_BYTES 4096
typedef struct {
    uint16_t* pixels;
    int x, y, width, height, stride;
} AvdsRgb565Band;
typedef struct {
    FT_Vector points[13];
    unsigned char tags[13];
    unsigned short count;
} AvdsShape;

void avds_shape_prepare(AvdsShape* shape, const int32_t* command);
int avds_raster_shape(FT_Raster raster, AvdsRgb565Band band, const FT_Vector* points,
                      const unsigned char* tags, unsigned short count, uint16_t color);
FT_Raster avds_raster_open(void* memory);
void avds_raster_close(FT_Raster raster);
#endif
