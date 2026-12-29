/* Host-test native plugin: menu_action echo + crash + sleep ops.
 * THN_ID overrides the reported id so run-tests can build two
 * distinct plugins for worker-cap tests. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef THN_ID
#define THN_ID "example.native-hello"
#endif

typedef struct {
  int abi_version;
  const char* id;
} ThnInfo;
static const ThnInfo kInfo = {1, THN_ID};

__attribute__((visibility("default"))) const ThnInfo*
tiehuxer_native_query_v1(void) {
  return &kInfo;
}

typedef struct {
  int abi_version;
  int (*call)(const char*, const char*, char*, int);
} ThnHost;
static const ThnHost* g_host = NULL;
__attribute__((visibility("default"))) void
tiehuxer_native_set_host_v1(const ThnHost* host) {
  g_host = host;
}

__attribute__((visibility("default"))) int tiehuxer_native_call_v1(
    const char* op, const char* params_json, char* out, int out_cap) {
  if (strcmp(op, "crash") == 0) abort();
  if (strcmp(op, "host_demo") == 0) {
    if (!g_host || !g_host->call) {
      snprintf(out, (size_t)out_cap, "no host table");
      return -1;
    }
    char host_out[1024] = {0};
    if (g_host->call("project.info", "{}", host_out,
                     (int)sizeof host_out) != 0) {
      snprintf(out, (size_t)out_cap, "project.info refused: %s",
               host_out);
      return -1;
    }
    char diag_out[256] = {0};
    if (g_host->call("diagnostics.report",
                     "{\"level\":\"info\",\"message\":\"hi\"}",
                     diag_out, (int)sizeof diag_out) != 0) {
      snprintf(out, (size_t)out_cap, "diagnostics refused: %s",
               diag_out);
      return -1;
    }
    /* Echo whether the host answer carried the project name. */
    snprintf(out, (size_t)out_cap, "{\"message\":\"%s\"}",
             strstr(host_out, "JudgeProj") ? "host-ok" : "host-bad");
    return 0;
  }
  if (strcmp(op, "host_unknown") == 0) {
    char host_out[512] = {0};
    int rc = g_host ? g_host->call("nope.op", "{}", host_out,
                                   (int)sizeof host_out)
                    : -2;
    snprintf(out, (size_t)out_cap,
             "{\"message\":\"%s\"}",
             rc != 0 && strstr(host_out, "未知") ? "refused-named"
                                                 : "bad");
    return 0;
  }
  if (strcmp(op, "effects_demo") == 0) {
    snprintf(out, (size_t)out_cap,
             "{\"message\":\"fx\",\"effects\":["
             "{\"type\":\"notify\",\"text\":\"fx-notify\"},"
             "{\"type\":\"write_text\",\"path\":\"a.txt\","
             "\"content\":\"hello\"}]}");
    return 0;
  }
  if (strcmp(op, "completion") == 0) {
    char ctx[512] = {0};
    int rc = g_host ? g_host->call("complete.context", "{}", ctx,
                                   (int)sizeof ctx)
                    : -2;
    snprintf(out, (size_t)out_cap,
             "{\"items\":[{\"label\":\"%s\",\"detail\":\"d\","
             "\"insert_text\":\"%s\",\"kind\":\"function\"}]}",
             rc == 0 && strstr(ctx, "yuansheng") ? "原生动态补全"
                                                 : "bad-context",
             rc == 0 && strstr(ctx, "yuansheng") ? "原生动态补全"
                                                 : "bad-context");
    return 0;
  }
  if (strcmp(op, "toolchain_build") == 0) {
    char tmp[256] = {0};
    if (g_host) {
      g_host->call("progress.report",
                   "{\"message\":\"building\",\"percent\":50}", tmp,
                   (int)sizeof tmp);
    }
    snprintf(out, (size_t)out_cap,
             "{\"ok\":true,\"message\":\"built\",\"output_path\":"
             "\"build/toolchain-x/out.txt\",\"diagnostics\":[{"
             "\"file\":\"a.t\",\"line\":2,\"column\":3,\"severity\":"
             "\"警告\",\"message\":\"careful\"}],\"log\":[\"line1\"]}");
    return 0;
  }
  if (strcmp(op, "sleep") == 0) {
    sleep(3);
    snprintf(out, (size_t)out_cap, "{\"message\":\"slept\"}");
    return 0;
  }
  if (strcmp(op, "menu_action") == 0) {
    if (strstr(params_json, "/crash") != NULL) abort();
    const char* g = strstr(params_json, "\"greeting\"");
    char greeting[128] = "hello-native";
    if (g) {
      g = strchr(g, ':');
      if (g) {
        g++;
        while (*g == ' ' || *g == '"') g++;
        int o = 0;
        while (*g && *g != '"' && o + 1 < (int)sizeof greeting) {
          greeting[o++] = *g++;
        }
        greeting[o] = 0;
      }
    }
    snprintf(out, (size_t)out_cap, "{\"message\":\"%s\"}", greeting);
    return 0;
  }
  snprintf(out, (size_t)out_cap, "unknown op: %s", op);
  return -1;
}
