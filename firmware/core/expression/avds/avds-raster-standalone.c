#define STANDALONE_
#include "avds-raster.h"
#define FT_RENDER_POOL_SIZE AVDS_RASTER_POOL_BYTES
#define FALL_THROUGH __attribute__((fallthrough))
#include "vendor/freetype/ftgrays.c"
