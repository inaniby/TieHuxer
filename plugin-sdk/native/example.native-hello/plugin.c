/* Example native plugin (P5 stage 1+2+3 acceptance artifact).
 * hello: greeting setting -> result message. crash: abort() for
 * host crash isolation. host: stage 2 host-service demo
 * (project.info + progress + diagnostics + workspace write/read
 * effects landed by the host). replace: result effect
 * replace_selection (document-version checked by the host).
 * delete: workspace.request_delete effect (host confirmation).
 * Pure C ABI: build with the NDK, no STL/SDK coupling. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../tiehuxer_native.h"

static const TiehuxerNativeInfo kInfo = {TIEHUXER_NATIVE_ABI_VERSION,
                                         "example.native-hello"};

__attribute__((visibility("default")))
const TiehuxerNativeInfo* tiehuxer_native_query_v1(void) {
  return &kInfo;
}

static const TiehuxerNativeHost* g_host = NULL;
__attribute__((visibility("default"))) void
tiehuxer_native_set_host_v1(const TiehuxerNativeHost* host) {
  g_host = host;
}

static int host_call(const char* op, const char* params, char* out,
                     int cap) {
  if (!g_host || !g_host->call) {
    snprintf(out, (size_t)cap, "no host table");
    return -1;
  }
  return g_host->call(op, params, out, cap);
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
  if (strcmp(op, "completion") == 0) {
    /* Stage 3 native completion source: read the live query via
     * complete.context (only valid in this callback), answer
     * candidates the host merges after builtin/static. */
    char ctx[1024] = {0};
    char prefix[128] = {0};
    char file_path[256] = {0};
    if (host_call("complete.context", "{}", ctx, (int)sizeof ctx) == 0) {
      json_string(ctx, "prefix", prefix, (int)sizeof prefix);
      json_string(ctx, "file_path", file_path, (int)sizeof file_path);
    } else {
      json_string(params_json, "prefix", prefix, (int)sizeof prefix);
      json_string(params_json, "file_path", file_path,
                  (int)sizeof file_path);
    }
    snprintf(out, (size_t)out_cap,
             "{\"items\":[{\"label\":\"原生动态补全\",\"detail\":"
             "\"原生补全源 · 前缀 %s\",\"insert_text\":\"原生动态补全\","
             "\"kind\":\"function\"},{\"label\":\"原生补全上下文\","
             "\"detail\":\"complete.context · %s\","
             "\"insert_text\":\"原生补全上下文\",\"kind\":\"snippet\"}]}",
             prefix[0] ? prefix : "(空)",
             file_path[0] ? file_path : "(无文件)");
    return 0;
  }
  if (strcmp(op, "toolchain_build") == 0) {
    /* Stage 3 toolchain contract: progress/diagnostics stream to
     * the build page, product lands via workspace.write_text,
     * result reports ok + project-relative output_path. */
    char tmp[512] = {0};
    host_call("progress.report",
              "{\"message\":\"原生工具链构建中\",\"percent\":50}",
              tmp, (int)sizeof tmp);
    host_call("diagnostics.report",
              "{\"level\":\"信息\",\"message\":\"原生工具链诊断演示\"}",
              tmp, (int)sizeof tmp);
    if (host_call("workspace.write_text",
                  "{\"path\":\"build/toolchain-native-hello/"
                  "native-hello-output.txt\",\"content\":"
                  "\"built by native-hello toolchain\\n\"}",
                  tmp, (int)sizeof tmp) != 0) {
      snprintf(out, (size_t)out_cap, "write_text 被拒：%s", tmp);
      return -1;
    }
    snprintf(out, (size_t)out_cap,
             "{\"ok\":true,\"message\":\"原生工具链构建完成\","
             "\"output_path\":\"build/toolchain-native-hello/"
             "native-hello-output.txt\",\"diagnostics\":[{\"file\":"
             "\"源代码/初始代码.t\",\"line\":1,\"column\":1,"
             "\"severity\":\"信息\",\"message\":"
             "\"原生工具链诊断演示\"}],\"log\":["
             "\"native-hello toolchain: output written\"]}");
    return 0;
  }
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
  if (strstr(qualified, "/host") != NULL) {
    char host_out[1024] = {0};
    if (host_call("project.info", "{}", host_out,
                  (int)sizeof host_out) != 0) {
      snprintf(out, (size_t)out_cap, "project.info 被拒：%s", host_out);
      return -1;
    }
    char name[256] = {0};
    json_string(host_out, "name", name, (int)sizeof name);
    char tmp[512] = {0};
    host_call("progress.report",
              "{\"message\":\"原生插件工作中\",\"percent\":50}",
              tmp, (int)sizeof tmp);
    if (host_call("workspace.write_text",
                  "{\"path\":\"native-hello.txt\","
                  "\"content\":\"hello from native plugin\\n\"}",
                  tmp, (int)sizeof tmp) != 0) {
      snprintf(out, (size_t)out_cap, "write_text 被拒：%s", tmp);
      return -1;
    }
    char read_out[1024] = {0};
    if (host_call("workspace.read_text",
                  "{\"path\":\"native-hello.txt\"}", read_out,
                  (int)sizeof read_out) != 0 ||
        strstr(read_out, "hello from native") == NULL) {
      snprintf(out, (size_t)out_cap, "read_text 回读不符：%s", read_out);
      return -1;
    }
    host_call("diagnostics.report",
              "{\"level\":\"信息\",\"message\":\"原生 host 演示完成\"}",
              tmp, (int)sizeof tmp);
    snprintf(out, (size_t)out_cap,
             "{\"message\":\"host 服务演示完成（项目：%s，"
             "已写 native-hello.txt 并回读）\"}",
             name[0] ? name : "?");
    return 0;
  }
  if (strstr(qualified, "/replace") != NULL) {
    snprintf(out, (size_t)out_cap,
             "{\"message\":\"已替换选中文本\",\"effects\":[{\"type\":"
             "\"replace_selection\",\"text\":\"原生插件替换\"}]}");
    return 0;
  }
  if (strstr(qualified, "/delete") != NULL) {
    char tmp[512] = {0};
    if (host_call("workspace.request_delete",
                  "{\"path\":\"native-hello.txt\"}", tmp,
                  (int)sizeof tmp) != 0) {
      snprintf(out, (size_t)out_cap, "request_delete 被拒：%s", tmp);
      return -1;
    }
    snprintf(out, (size_t)out_cap,
             "{\"message\":\"已请求删除 native-hello.txt（等宿主确认）\"}");
    return 0;
  }
  if (strstr(qualified, "/designer") != NULL) {
    char snap[1024] = {0};
    if (host_call("designer.snapshot", "{}", snap,
                  (int)sizeof snap) != 0) {
      snprintf(out, (size_t)out_cap, "designer.snapshot 被拒：%s", snap);
      return -1;
    }
    const int loaded = strstr(snap, "\"loaded\":true") != NULL;
    char file_name[256] = {0};
    json_string(snap, "file_name", file_name, (int)sizeof file_name);
    snprintf(out, (size_t)out_cap,
             "{\"message\":\"设计器快照：loaded=%d file=%s\"}",
             loaded, file_name[0] ? file_name : "(无)");
    return 0;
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
