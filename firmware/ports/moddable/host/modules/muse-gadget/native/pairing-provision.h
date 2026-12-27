#pragma once
#include <stdbool.h>
#include <string.h>
#include "cJSON.h"

static bool validProvision(cJSON *root) {
  const char *names[] = {"action", "ssid", "password", "access_token", "refresh_token", "token_type", "username", "api_url", "api_url_v2", "noise_host"};
  const size_t caps[] = {12, 32, 63, 2048, 2048, 6, 128, 1024, 1024, 512};
  unsigned seen = 0;
  if (!cJSON_IsObject(root)) return false;
  for (cJSON *p = root->child; p; p = p->next) {
    unsigned i;
    for (i = 0; i < 10; i++) if (p->string && !strcmp(p->string, names[i])) break;
    if (i == 10 || (seen & (1u << i)) || !cJSON_IsString(p) || !p->valuestring) return false;
    size_t n = strlen(p->valuestring);
    if ((!n && i != 1 && i != 2 && i != 6) || n > caps[i]) return false;
    seen |= 1u << i;
  }
  // Legacy phones may send Wi-Fi credentials. Only the host manages Wi-Fi.
  const unsigned required = (1u << 0) | (1u << 3) | (1u << 4) | (1u << 5);
  return (seen & required) == required && !strcmp(cJSON_GetObjectItemCaseSensitive(root, "action")->valuestring, "provision_v2") &&
    !strcmp(cJSON_GetObjectItemCaseSensitive(root, "token_type")->valuestring, "device");
}
static bool stripProvisionWiFi(cJSON *root, void (*wipe)(cJSON *)) {
  const char *keys[] = {"ssid", "password"};
  bool changed = false;
  for (unsigned i = 0; i < 2; i++) {
    cJSON *item = cJSON_DetachItemFromObjectCaseSensitive(root, keys[i]);
    if (!item) continue;
    wipe(item);
    cJSON_Delete(item);
    changed = true;
  }
  return changed;
}
