#pragma once
#include "xs.h"
#include <stdbool.h>
#include <stdint.h>
void muse_transport_initialize(xsMachine *, const char *, const char *, const char *, const char *);
void muse_transport_send_voice(xsMachine *, xsSlot, const char *, size_t);
void xs_muse_close(xsMachine *);
typedef enum {
  MUSE_TRANSPORT_NONE, MUSE_TRANSPORT_CONFIGURATION, MUSE_TRANSPORT_RECORD,
  MUSE_TRANSPORT_NOISE, MUSE_TRANSPORT_WEBSOCKET, MUSE_TRANSPORT_EVENTS,
  MUSE_TRANSPORT_START
} MuseTransportStage;
void muse_transport_initialize_diagnostic(xsMachine *,const char *,const char *,const char *,const char *,MuseTransportStage *, bool);
void muse_ptt_receive(xsMachine *, xsSlot, int, const uint8_t *, size_t, bool, bool);
