#pragma once

#ifdef __cplusplus
#define SC_ZERO_INIT                                                                                         \
    {                                                                                                        \
    }
#else
#define SC_ZERO_INIT {0}
#endif
