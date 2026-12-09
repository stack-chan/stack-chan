#include "xsmc.h"
#include "xsHost.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "cJSON.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { YawIdle, YawVelocity, YawStop, PitchStep, PitchHold };
typedef struct {
  unsigned session, seq, receivedAt;
  int kind, velocity;
} PhoneYawCommand;

static struct {
  const void *owner;
  char call[37];
  PhoneYawCommand command;
  unsigned ackSequence;
  int ackResult;
  int fault;
} phoneYaw;
static portMUX_TYPE phoneYawLock = portMUX_INITIALIZER_UNLOCKED;

static void bindPhoneYaw(void *owner, const char *call)
{
  portENTER_CRITICAL(&phoneYawLock);
  unsigned next = phoneYaw.command.session + 1;
  memset(&phoneYaw, 0, sizeof(phoneYaw));
  phoneYaw.owner = owner;
  memcpy(phoneYaw.call, call, sizeof(phoneYaw.call));
  phoneYaw.command.session = next;
  portEXIT_CRITICAL(&phoneYawLock);
}

static void closePhoneYaw(void *owner)
{
  portENTER_CRITICAL(&phoneYawLock);
  if (phoneYaw.owner == owner) {
    phoneYaw.owner = NULL;
    phoneYaw.command.session++;
    phoneYaw.command.kind = YawIdle;
  }
  portEXIT_CRITICAL(&phoneYawLock);
}

static bool receivePhoneYaw(void *owner, const unsigned char *data, int size, char *ack, size_t max)
{
  if (size < 1 || size > 256) return false;
  portENTER_CRITICAL(&phoneYawLock);
  bool active = phoneYaw.owner == owner;
  portEXIT_CRITICAL(&phoneYawLock);
  if (!active) return false;
  const char *end = NULL;
  cJSON *json = cJSON_ParseWithLengthOpts((const char *)data, size, &end, false);
  const cJSON *type = cJSON_GetObjectItemCaseSensitive(json, "type");
  const cJSON *call = cJSON_GetObjectItemCaseSensitive(json, "callId");
  const cJSON *seq = cJSON_GetObjectItemCaseSensitive(json, "seq");
  const cJSON *velocity = cJSON_GetObjectItemCaseSensitive(json, "velocity");
  bool yaw = cJSON_IsString(type) && !strcmp(type->valuestring, "yaw");
  bool stop = cJSON_IsString(type) && !strcmp(type->valuestring, "stop");
  bool step = cJSON_IsString(type) && !strcmp(type->valuestring, "step");
  bool hold = cJSON_IsString(type) && !strcmp(type->valuestring, "neck");
  const cJSON *pan = cJSON_GetObjectItemCaseSensitive(json, "pan");
  const cJSON *tilt = cJSON_GetObjectItemCaseSensitive(json, "tilt");
  bool pitch = (step || hold) && cJSON_IsNumber(pan) && pan->valuedouble == 0 &&
    cJSON_IsNumber(tilt) && (tilt->valuedouble == 1 || tilt->valuedouble == -1);
  bool handled = yaw || stop || pitch;
  if (cJSON_IsString(type) && !strcmp(type->valuestring, "end") && cJSON_IsString(call)) {
    portENTER_CRITICAL(&phoneYawLock);
    if (phoneYaw.owner == owner && !strcmp(phoneYaw.call, call->valuestring)) {
      phoneYaw.owner = NULL;
      phoneYaw.command.session++;
      phoneYaw.command.kind = YawIdle;
    }
    portEXIT_CRITICAL(&phoneYawLock);
  }
  unsigned now = modMilliseconds();
  if (handled && end == (const char *)data + size && cJSON_IsString(call) && cJSON_IsNumber(seq)
      && seq->valuedouble > 0 && seq->valuedouble <= INT32_MAX && seq->valueint == seq->valuedouble
      && (stop || pitch || (cJSON_IsNumber(velocity) && isfinite(velocity->valuedouble) && fabs(velocity->valuedouble) <= 1))) {
    int value = pitch ? tilt->valueint : stop ? 0 : (int)round(velocity->valuedouble * 1000);
    int kind = pitch ? (step ? PitchStep : PitchHold) : value ? YawVelocity : YawStop;
    bool reply = false, accepted = false;
    portENTER_CRITICAL(&phoneYawLock);
    if (phoneYaw.owner == owner && !strcmp(phoneYaw.call, call->valuestring)
        && (unsigned)seq->valueint > phoneYaw.command.seq) {
      reply = kind != YawStop;
      int current = phoneYaw.command.kind;
      if (current != YawStop &&
          (kind == YawStop || (!phoneYaw.fault &&
           (current == YawIdle || (kind == YawVelocity && current == YawVelocity))))) {
        phoneYaw.command.seq = seq->valueint;
        phoneYaw.command.receivedAt = now;
        phoneYaw.command.kind = kind;
        phoneYaw.command.velocity = value;
        accepted = true;
      }
    }
    portEXIT_CRITICAL(&phoneYawLock);
    if (reply && accepted && pitch)
      snprintf(ack, max, "{\"type\":\"receipt\",\"callId\":\"%s\",\"seq\":%d,\"deviceTicks\":%u}",
        call->valuestring, seq->valueint, now);
    else if (reply)
      snprintf(ack, max, "{\"type\":\"ack\",\"callId\":\"%s\",\"seq\":%d,\"applied\":%s,\"deviceTicks\":%u%s}",
        call->valuestring, seq->valueint, accepted ? "true" : "false", now, accepted ? "" : ",\"reason\":\"busy\"");
  }
  cJSON_Delete(json);
  return handled;
}

typedef struct {
  unsigned session, sequence;
} PhoneYawReplyKey;

static int phoneYawReply(void *owner, char *out, size_t size, PhoneYawReplyKey *key)
{
  char call[37];
  unsigned seq;
  int result;
  portENTER_CRITICAL(&phoneYawLock);
  seq = phoneYaw.owner == owner ? phoneYaw.ackSequence : 0;
  if (seq) {
    *key = (PhoneYawReplyKey){ phoneYaw.command.session, seq };
    memcpy(call, phoneYaw.call, sizeof(call));
    result = phoneYaw.ackResult;
  }
  portEXIT_CRITICAL(&phoneYawLock);
  if (!seq) return 0;
  if (result > 1) {
    const char *reason = result == 2 ? "feedback" : result == 3 ? "speed" : result == 4 ? "no-progress" : "write";
    return snprintf(out, size, "{\"type\":\"yaw-fault\",\"callId\":\"%s\",\"seq\":%u,\"reason\":\"%s\"}", call, seq, reason);
  }
  const char *reason = result == -1 ? "feedback" : result == -2 ? "deadline" :
    result == -3 ? "write" : "release-unconfirmed";
  if (result == 1)
    return snprintf(out, size, "{\"type\":\"ack\",\"callId\":\"%s\",\"seq\":%u,\"applied\":true,\"deviceTicks\":%u}",
      call, seq, modMilliseconds());
  return snprintf(out, size, "{\"type\":\"ack\",\"callId\":\"%s\",\"seq\":%u,\"applied\":false,\"deviceTicks\":%u,\"reason\":\"%s\"}",
    call, seq, modMilliseconds(), reason);
}

static void phoneYawReplySent(void *owner, PhoneYawReplyKey key)
{
  portENTER_CRITICAL(&phoneYawLock);
  if (phoneYaw.owner == owner && phoneYaw.command.session == key.session &&
      phoneYaw.ackSequence == key.sequence)
    phoneYaw.ackSequence = 0;
  portEXIT_CRITICAL(&phoneYawLock);
}

void xs_phone_yaw_read(xsMachine *the)
{
  PhoneYawCommand *out;
  xsUnsignedValue length;
  xsmcGetBufferWritable(xsArg(0), (void **)&out, &length);
  if (length != sizeof(*out)) xsRangeError("Invalid yaw command buffer");
  portENTER_CRITICAL(&phoneYawLock);
  memcpy(out, &phoneYaw.command, sizeof(*out));
  portEXIT_CRITICAL(&phoneYawLock);
}

void xs_phone_pitch_complete(xsMachine *the)
{
  unsigned session = xsmcToInteger(xsArg(0)), seq = xsmcToInteger(xsArg(1));
  int result = xsmcToInteger(xsArg(2));
  portENTER_CRITICAL(&phoneYawLock);
  if (phoneYaw.owner && phoneYaw.command.session == session && phoneYaw.command.seq == seq &&
      (phoneYaw.command.kind == PitchStep || phoneYaw.command.kind == PitchHold)) {
    phoneYaw.command.kind = YawIdle;
    phoneYaw.ackSequence = seq;
    phoneYaw.ackResult = result;
  }
  portEXIT_CRITICAL(&phoneYawLock);
}

void xs_phone_yaw_complete(xsMachine *the)
{
  unsigned session = xsmcToInteger(xsArg(0)), seq = xsmcToInteger(xsArg(1));
  int result = xsmcToInteger(xsArg(2));
  portENTER_CRITICAL(&phoneYawLock);
  if (phoneYaw.owner && seq && phoneYaw.command.session == session) {
    phoneYaw.ackSequence = seq;
    phoneYaw.ackResult = result;
    if (result > 1) {
      phoneYaw.fault = result;
      if (phoneYaw.command.kind != YawStop) phoneYaw.command.kind = YawIdle;
    } else if (phoneYaw.command.kind == YawStop && phoneYaw.command.seq == seq) {
      phoneYaw.command.kind = YawIdle;
      phoneYaw.fault = !result;
    }
  }
  portEXIT_CRITICAL(&phoneYawLock);
}
