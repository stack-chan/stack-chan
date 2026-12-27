#include <assert.h>
#include <stdlib.h>
#include "../native/account-session-core.h"
#include "../native/pairing-provision.h"

#define ACCOUNT "\"action\":\"provision_v2\",\"access_token\":\"access\",\"refresh_token\":\"refresh\",\"token_type\":\"device\""

static bool current(void *ctx, uint32_t generation) {
  return generation == 1;
}

static void wipe(cJSON *item) {
  memset(item->valuestring, 0, strlen(item->valuestring));
}

static bool store(void *ctx, const char *ns, const char *key, const void *data, size_t length) {
  cJSON *record = cJSON_ParseWithLength(data, length);
  assert(record && cJSON_GetArraySize(record) == 3);
  assert(cJSON_GetObjectItem(record, "version")->valueint == 2);
  assert(!strcmp(cJSON_GetObjectItem(record, "access_token")->valuestring, "access"));
  assert(!strcmp(cJSON_GetObjectItem(record, "refresh_token")->valuestring, "refresh"));
  cJSON_Delete(record);
  *(bool *)ctx = true;
  return true;
}

static void check(const char *json, bool legacy) {
  cJSON *root = cJSON_Parse(json);
  assert(validProvision(root));
  assert(stripProvisionWiFi(root, wipe) == legacy);
  char *payload = cJSON_PrintUnformatted(root);
  assert(!strcmp(payload, "{" ACCOUNT "}"));
  MuseAccount *account = muse_account_claim(payload, strlen(payload), 1, current, NULL);
  assert(account);
  bool stored = false;
  assert(muse_account_commit_approved(account, 1, store, &stored) == MA_OK && stored);
  muse_account_close(account);
  cJSON_free(payload);
  cJSON_Delete(root);
}

int main(void) {
  check("{" ACCOUNT "}", false);
  check("{" ACCOUNT ",\"ssid\":\"legacy\",\"password\":\"secret\"}", true);
  check("{" ACCOUNT ",\"ssid\":\"\",\"password\":\"\"}", true);
  const char *invalid[] = {
    "{\"action\":\"provision_v2\",\"token_type\":\"device\"}",
    "{" ACCOUNT ",\"password\":false}",
    "{" ACCOUNT ",\"access_token\":\"duplicate\"}",
    "{" ACCOUNT ",\"unknown\":\"field\"}",
  };
  for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); i++) {
    cJSON *root = cJSON_Parse(invalid[i]);
    assert(root && !validProvision(root));
    cJSON_Delete(root);
  }
}
