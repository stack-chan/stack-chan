#pragma once
#include <stdint.h>
namespace stackchan::unit {
bool coreS3Base();
void configure(bool coreS3Base);
int32_t sampleTemperature(void* data,uint32_t size);
}
