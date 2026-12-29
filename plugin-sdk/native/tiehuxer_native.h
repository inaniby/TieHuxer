/* TieHuxer native plugin contract v1 (P5 stage 1+2+3, 2026-12-22).
 *
 * A native plugin is one arm64 .so (plugin.so in the .rmx package,
 * manifest engine:"native", target:"android-arm64-v8a") exporting
 * exactly two C symbols. The host runs it in a dedicated worker
 * process (exec PIE from nativeLibraryDir, one plugin per process,
 * at most 4 workers, further calls queue). The worker dlopens the
 * plugin from an app-private read-only copy (digest-verified at
 * enable/call time); /sdcard paths are refused by the linker
 * namespace and are never used.
 *
 * Trust boundary, stated plainly: the worker runs with the host's
 * UID and SELinux domain. This is fault isolation, NOT a security
 * sandbox -- a native plugin can read/write everything the host
 * can and use the network. Approval in the host UI says so; only
 * install native plugins you fully trust. Script-tier plugins are
 * the sandboxed tier.
 *
 * Payloads are JSON text. Limits (THP-5): params <= 128 KiB,
 * result <= 220 KiB, frame <= 8 MiB, default deadline 5 s. A call
 * that crashes the worker is reported by name and the next call
 * respawns the worker; a call that misses its deadline kills the
 * worker. Host-service callbacks and effects are stage 2.
 * Stage 3 adds two host ops: "completion" (native dynamic
 * completion source, 300 ms deadline, complete.context answers
 * the live query during the call) and "toolchain_build"
 * (project.toolchain provider, 10 min deadline, diagnostics/
 * progress stream to the build page).
 */
#ifndef TIEHUXER_NATIVE_H
#define TIEHUXER_NATIVE_H

#ifdef __cplusplus
extern "C" {
#endif

#define TIEHUXER_NATIVE_ABI_VERSION 1
#define TIEHUXER_NATIVE_MAX_PARAMS_BYTES (128 * 1024)
#define TIEHUXER_NATIVE_MAX_RESULT_BYTES (220 * 1024)

typedef struct TiehuxerNativeInfo {
  int abi_version;   /* must be TIEHUXER_NATIVE_ABI_VERSION */
  const char* id;    /* must equal the manifest id */
} TiehuxerNativeInfo;

/* Called once after dlopen. Returning NULL, a wrong abi_version,
 * or an id that differs from the manifest refuses the load. */
const TiehuxerNativeInfo* tiehuxer_native_query_v1(void);

/* Dispatch one operation.
 *   op:          operation name. Host ops:
 *                "menu_action" (params: qualified_id, class_name,
 *                placement, project_type, file_extension,
 *                selected_text, target_rel_path, target_kind,
 *                settings{}; result {"message"} + optional
 *                effects[]).
 *                "completion" (stage 3; declared via
 *                project.language.engine dynamic+completion;
 *                params: class_name, prefix, file_path,
 *                language_id, line, column, settings{}; result
 *                {"items":[{label,detail?,insert_text?,kind?}]},
 *                kind in keyword/snippet/type/function/property/
 *                member; deadline 300 ms, timeout/fault abstains
 *                silently like the script tier).
 *                "toolchain_build" (stage 3; declared via
 *                project.toolchain tool="<id>", dispatched by run
 *                configs declaring toolchain="<id>"; params: tool,
 *                class_name, build_target, action, kind, release,
 *                config_id, config_title, project{name,type,path,
 *                package_name}, output_dir, output_rel_path,
 *                entry_file, sources[] (bounded, project-relative),
 *                settings{}; result {"ok":bool,"message"?,
 *                "output_path"?,"artifact_path"?,"runnable_path"?,
 *                "package_name"?,"diagnostics":[{file?,line?,
 *                column?,severity?,message}],"log":[...]} with
 *                project-relative paths; deadline 10 min).
 *                Unknown ops must fail.
 *   params_json: NUL-terminated JSON object text.
 *   out/out_cap: result buffer. On success (return 0) write a
 *                NUL-terminated JSON object; menu_action results
 *                may carry {"message": "..."} which the host
 *                shows as the action notification. On failure
 *                (return != 0) write a human-readable error.
 * The call runs on the worker's single thread; blocking calls
 * block later calls to the same plugin until the deadline. */
int tiehuxer_native_call_v1(const char* op, const char* params_json,
                            char* out, int out_cap);

/* Stage 2 host table, handed to the optional set-host export once
 * after dlopen. call() is only valid inside
 * tiehuxer_native_call_v1; it blocks until the host answers. */
typedef struct TiehuxerNativeHost {
  int abi_version; /* TIEHUXER_NATIVE_ABI_VERSION */
  int (*call)(const char* op, const char* params_json, char* out,
              int out_cap);
} TiehuxerNativeHost;

/* Optional export: plugins without it keep stage 1 behavior
 * (params in, result out, no host callbacks). */
void tiehuxer_native_set_host_v1(const TiehuxerNativeHost* host);

#ifdef __cplusplus
}
#endif

#endif /* TIEHUXER_NATIVE_H */
