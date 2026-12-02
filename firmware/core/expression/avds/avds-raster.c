#include "avds-raster.h"
#include "avds-outline.h"

extern const FT_Raster_Funcs ft_grays_raster;

FT_Raster avds_raster_open(void* memory) {
    FT_Raster raster = NULL;
    if (ft_grays_raster.raster_new(memory, &raster))
        return NULL;
    return raster;
}
void avds_raster_close(FT_Raster raster) {
    if (raster)
        ft_grays_raster.raster_done(raster);
}
void avds_shape_prepare(AvdsShape* shape, const int32_t* command) {
    int32_t coordinates[26];
    shape->count = (unsigned short)avds_outline_points(command, coordinates, shape->tags);
    for (unsigned i = 0; i < shape->count; ++i) {
        shape->points[i].x = coordinates[2 * i];
        shape->points[i].y = coordinates[2 * i + 1];
    }
}

typedef struct {
    AvdsRgb565Band band;
    uint16_t color;
} SpanTarget;

static uint16_t blend565(uint16_t background, uint16_t foreground, unsigned coverage) {
    const uint32_t mask = 0x07e0f81fu;
    uint32_t dst = ((uint32_t)background << 16 | background) & mask;
    uint32_t src = ((uint32_t)foreground << 16 | foreground) & mask;
    uint32_t mixed = (coverage >> 3) * (src - dst) + 31 * dst + 0x02008010u;
    mixed += (mixed >> 5) & mask;
    mixed = (mixed >> 5) & mask;
    return (uint16_t)(mixed | (mixed >> 16));
}

static void paint(int y, int count, const FT_Span* spans, void* context) {
    const SpanTarget* target = context;
    const AvdsRgb565Band band = target->band;
    uint16_t* row = band.pixels + (y - band.y) * band.stride;
    for (int i = 0; i < count; ++i) {
        const FT_Span span = spans[i];
        uint16_t* p = row + ((int)(int16_t)span.x - band.x);
        if (span.coverage == 255) {
            for (unsigned k = 0; k < span.len; ++k)
                p[k] = target->color;
        } else {
            for (unsigned k = 0; k < span.len; ++k)
                p[k] = blend565(p[k], target->color, span.coverage);
        }
    }
}

int avds_raster_shape(FT_Raster raster, AvdsRgb565Band band, const FT_Vector* points,
                      const unsigned char* tags, unsigned short count, uint16_t color) {
    if (!band.width || !band.height)
        return 0;
    unsigned short end = count - 1;
    FT_Outline outline = {.n_contours = 1,
                          .n_points = count,
                          .points = (FT_Vector*)points,
                          .tags = (unsigned char*)tags,
                          .contours = &end};
    SpanTarget target = {band, color};
    FT_Raster_Params params = {.source = &outline,
                               .flags = FT_RASTER_FLAG_DIRECT | FT_RASTER_FLAG_AA | FT_RASTER_FLAG_CLIP,
                               .gray_spans = paint,
                               .user = &target,
                               .clip_box = {band.x, band.y, band.x + band.width, band.y + band.height}};
    // The cell pool must hold a complete scanline even for a nearly horizontal edge.
    // FreeType splits tall bands itself. Limit wide bands before it starts blending.
    const int right = band.x + band.width;
    for (int x = band.x; x < right; x += 96) {
        params.clip_box.xMin = x;
        params.clip_box.xMax = right - x > 96 ? x + 96 : right;
        int error = ft_grays_raster.raster_render(raster, &params);
        if (error)
            return error;
    }
    return 0;
}
