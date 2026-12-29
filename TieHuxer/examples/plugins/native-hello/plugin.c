/* Example native plugin (P5 stage 1 acceptance artifact).
 * Menu action reads the greeting setting from params.settings and
 * returns it as the result message; the crash menu item aborts so
 * host crash isolation can be verified end to end. Pure C ABI:
 * build with the NDK, no STL/SDK coupling (see ../README.md). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../../plugin-sdk/native/tiehuxer_native.h"

static const TiehuxerNativeInfo kInfo = {TIEHUXER_NATIVE_ABI_VERSION,
                                         "example.native-hello"};

__attribute__((visibility("default")))
const TiehuxerNativeInfo* tiehuxer_native_query_v1(void) {
  return &kInfo;
}

/* Extracts a JSON string field value (no unescaping beyond \"
 * and \\; settings text in this example is plain). */
static int json_string(const char* json, const char* key, char* out,
                       int cap) {
  char pat[64];
  snprintf(pat, sizeof pat, "\"%s\"", key);
  const char* p = strstr(json, pat);
  if (!p) return 0;
  p += strlen(pat);
  while (*p == ' ' || *p == ':') p++;
  if (*p != '"') return 0;
  p++;
  int o = 0;
  while (*p && *p != '"' && o + 1 < cap) {
    if (*p == '\\' && p[1]) p++;
    out[o++] = *p++;
  }
  out[o] = 0;
  return 1;
}

__attribute__((visibility("default"))) int tiehuxer_native_call_v1(
    const char* op, const char* params_json, char* out, int out_cap) {
  if (strcmp(op, "menu_action") != 0) {
    snprintf(out, (size_t)out_cap, "unknown op: %s", op);
    return -1;
  }
  char qualified[256] = {0};
  json_string(params_json, "qualified_id", qualified,
              (int)sizeof qualified);
  if (strstr(qualified, "/crash") != NULL) {
    abort(); /* crash-isolation acceptance item */
  }
  char greeting[256] = "你好，原生插件！";
  json_string(params_json, "greeting", greeting, (int)sizeof greeting);
  char selected[256] = {0};
  json_string(params_json, "selected_text", selected,
              (int)sizeof selected);
  if (selected[0]) {
    snprintf(out, (size_t)out_cap,
             "{\"message\":\"%s（选中：%s）\"}", greeting, selected);
  } else {
    snprintf(out, (size_t)out_cap, "{\"message\":\"%s\"}", greeting);
  }
  return 0;
}
