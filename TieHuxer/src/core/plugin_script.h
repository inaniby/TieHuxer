#pragma once

// Script plugin execution layer (THP-P1, DESIGN §6): .t subset ->
// fixed 8-byte bytecode, interpreted in a bounded sandbox.
//
// Geometry (THP-7, copied from Tiny C): instruction 8 bytes, code
// region 4096 instructions = 32 KiB, data region 32 KiB (16 B NULL
// guard + 24 KiB globals/strings/heap + 8 KiB call frames), at most
// 500,000 steps per callback, call depth 64, evaluation depth 512,
// at most 16 plugin slots. Over-limit code is a compile error, never
// truncated. The only way out of the sandbox is host_call(fn_id,...)
// against a compile-time whitelist; an unlisted dotted call is a
// compile error and a forged fn_id at run time is a fault.
//
// Hot reload: a new source compiles into a shadow program first;
// only on success is the slot's active pointer atomically swapped.
// A callback already running keeps the old program (shared_ptr) and
// finishes on the old version; the next call enters the new one.
// Data does not survive a version swap (globals reset), per DESIGN
// §6.3 -- persistence goes through host services.
//
// .t subset (v1, 2026-12-27 数组/闭包): one or more 类 with 方法
// (optional @静态), 变量 declarations (class-level = globals,
// method-level = locals), assignment, 如果/否则/结束 如果,
// 循环/结束 循环, 跳出, 继续, 返回, expression statements;
// integer/text/logic/array/closure values; operators
// + - * / % == != < <= > >= 并且 或者 非 and parentheses; text
// literals [[...]] and "..."; method calls within the plugin and
// whitelisted host calls (诊断.上报信息 etc., see HostCallTable()).
//
// Arrays (结绳 form): 变量 表 : 整数型[长度] sized creation,
// [a, b, c] literal, 表[i] read/write (bounds-checked, Fault::Index),
// 表.长度, 表.添加(v) grows and returns the new length. Arrays are
// reference values: assignment/argument passing shares the object.
// Closures: anonymous 方法(params) : 类型 ... 结束 方法 as an
// expression, called like a value f(args). Capture is a by-value
// snapshot at creation (Aster 中文 design: 按值快照 env, no
// by-reference capture): scalar captures are copied into the
// closure's env, later outer writes are not seen, writes inside the
// closure persist in its own env across calls; array/closure
// captures share the referenced object. Globals are not captured --
// they are read/written directly, so a closure stored in a global
// survives across callbacks within one version and can recurse
// through that global. Arrays/closures never cross the host-call
// boundary (named type fault); entry return values are deep-copied.
// No inheritance (separate evaluation), no JNI, no pointers --
// anything outside the subset is a named compile error with a line.

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace tiehuxer::core::plugin::script {

inline constexpr std::size_t kInstrBytes = 8;
inline constexpr std::size_t kMaxInstructions = 4096;  // 32 KiB code
inline constexpr std::size_t kDataBytes = 32 * 1024;
inline constexpr std::size_t kDataGuardBytes = 16;
// 24 KiB global region minus the 16 B guard inside it, so
// guard + globals + frames = exactly 32 KiB.
inline constexpr std::size_t kDataGlobalBytes = 24 * 1024 - kDataGuardBytes;
inline constexpr std::size_t kDataFrameBytes = 8 * 1024;
inline constexpr std::uint64_t kMaxStepsPerCallback = 500000;
inline constexpr int kMaxCallDepth = 64;
inline constexpr int kMaxEvalDepth = 512;
inline constexpr std::size_t kMaxSlots = 16;
inline constexpr int kDefaultCallbackDeadlineMs = 5000;
// Array/closure geometry (v1): every heap object is charged against
// the same 24 KiB global/heap region as text (16 B header + 16 B per
// element/capture), so the caps below are named rejections on top of
// -- never instead of -- the data-region budget.
inline constexpr std::size_t kMaxArrayLength = 1024;
inline constexpr std::size_t kMaxHeapObjects = 1024;
inline constexpr std::size_t kMaxCaptures = 16;  // env <= 256 B
inline constexpr int kMaxCallArgs = 32;

// One bytecode instruction: exactly 8 bytes, all offsets relative
// (slot relocation needs no fixups).
struct Instr {
  std::uint8_t op = 0;
  std::uint8_t a = 0;  // arg count / slot index low bits
  std::uint8_t b = 0;
  std::uint8_t pad = 0;
  std::int32_t imm = 0;  // constant / jump target / fn_id / offset
};
static_assert(sizeof(Instr) == kInstrBytes, "instruction must be 8 bytes");

enum class Fault {
  None,
  Steps,     // step budget exhausted (dead loop)
  DivZero,
  OutOfBounds,  // data region / heap / stack value budget
  Stack,        // call depth / evaluation depth
  BadPc,        // pc or jump target outside code
  HostCall,     // forged or ungranted host_call
  Deadline,
  Type,         // operand type mismatch
  NoEntry,      // class/method not found
  Index,        // array index out of bounds
};
const char* FaultName(Fault fault);

struct Value {
  enum class Kind { Int, Text, Logic, Array, Closure } kind = Kind::Int;
  std::int64_t integer = 0;
  std::string text;  // host-side copy; in-sandbox it lives in data
  bool logic = false;
  // Array: shared elements (reference semantics; cycles possible via
  // 表.添加(表), converters memoize on this pointer). Closure: index
  // into Program::closures plus the captured env snapshot. A closure
  // Value is only meaningful for the program version that created
  // it; hot swap resets globals, so it never outlives its version.
  std::shared_ptr<std::vector<Value>> array;
  struct ClosureData {
    int closure_index = -1;
    std::vector<Value> env;
  };
  std::shared_ptr<ClosureData> closure;
  static Value Int(std::int64_t v) {
    Value x; x.kind = Kind::Int; x.integer = v; return x;
  }
  static Value Text(std::string v) {
    Value x; x.kind = Kind::Text; x.text = std::move(v); return x;
  }
  static Value Logic(bool v) {
    Value x; x.kind = Kind::Logic; x.logic = v; return x;
  }
  static Value ArrayOf(std::vector<Value> elems) {
    Value x; x.kind = Kind::Array;
    x.array = std::make_shared<std::vector<Value>>(std::move(elems));
    return x;
  }
  bool Truthy() const {
    switch (kind) {
      case Kind::Logic: return logic;
      case Kind::Int: return integer != 0;
      case Kind::Text: return !text.empty();
      case Kind::Array: return array && !array->empty();
      case Kind::Closure: return true;
    }
    return false;
  }
  std::string Describe() const;
};

// Host call whitelist. fn_id is stable; service is the manifest
// service that must be granted ("" = always available: own settings
// and pure text helpers). Anything not in this table cannot be
// called from a script, at compile time or run time.
struct HostCallInfo {
  int fn_id;
  const char* dotted_name;  // as written in .t source
  const char* service;      // required granted service, "" = none
  int min_args;
  int max_args;
};
const std::vector<HostCallInfo>& HostCallTable();
const HostCallInfo* FindHostCall(const std::string& dotted_name);
const HostCallInfo* FindHostCallById(int fn_id);

// Host side of host_call. Return false + fault message to fault the
// callback (hostcall fault). Args/results cross as Values; text is
// copied into the sandbox data region (bounded, oob faults).
using HostCallHandler = std::function<bool(
    int fn_id, const std::vector<Value>& args, Value* result,
    std::string* error)>;

struct MethodInfo {
  std::string class_name;
  std::string name;
  int entry_pc = 0;
  int param_count = 0;
  int local_count = 0;  // params + locals
};

struct ClosureInfo {
  int entry_pc = 0;
  int param_count = 0;
  int local_count = 0;    // params + locals
  int capture_count = 0;  // env size, <= kMaxCaptures
};

struct Program {
  std::vector<Instr> code;
  std::string string_pool;  // copied into data global region
  int global_count = 0;
  std::vector<MethodInfo> methods;
  std::vector<ClosureInfo> closures;
  std::vector<Value> global_inits;  // literal initializers, by index
  std::string source_digest;  // filled by caller (approval binding)
  const MethodInfo* FindMethod(const std::string& class_name,
                               const std::string& name) const;
};

struct CompileResult {
  bool ok = false;
  std::shared_ptr<const Program> program;
  std::vector<std::string> errors;  // "行 N: ..." each
};

// Compiles .t subset source. Pure; never touches a live slot.
CompileResult CompileScript(const std::string& source);

// Independent bytecode verification (DESIGN §12): re-derives limits
// from the geometry constants, does not share the compiler's tables
// beyond the opcode numbering. Returns all problems, empty = valid.
std::vector<std::string> VerifyBytecode(const Program& program);

struct InvokeResult {
  bool ok = false;
  Value value;
  Fault fault = Fault::None;
  std::string message;  // named, human-readable
  std::uint64_t steps = 0;
};

// Persistent globals of one slot version. A version swap installs a
// fresh state (globals reset, DESIGN §6.3); a callback still running
// on the old version writes back into the state it captured.
struct GlobalState {
  std::vector<Value> values;
};

// Runs one callback on a program snapshot. step_limit is clamped to
// kMaxStepsPerCallback (hosts may lower, never raise: THP-7).
// globals, when given, is read at entry and written back at exit
// (also on fault: partial writes stand, like a real data region).
InvokeResult InvokeProgram(const Program& program,
                           const std::string& class_name,
                           const std::string& method,
                           const std::vector<Value>& args,
                           const std::vector<std::string>& granted_services,
                           const HostCallHandler& host_call,
                           std::uint64_t step_limit = kMaxStepsPerCallback,
                           int deadline_ms = kDefaultCallbackDeadlineMs,
                           GlobalState* globals = nullptr);

// Slot table with shadow-compile + atomic swap hot reload.
class ScriptRuntime {
 public:
  // Compiles source into a shadow program; on success atomically
  // swaps it into the plugin's slot (allocating one of kMaxSlots).
  // On compile error the running version is untouched.
  CompileResult LoadOrReplace(const std::string& plugin_id,
                              const std::string& source,
                              const std::vector<std::string>& granted_services);
  bool Unload(const std::string& plugin_id);
  bool HasSlot(const std::string& plugin_id) const;
  std::size_t slot_count() const;
  // Current program snapshot (for tests / diagnostics).
  std::shared_ptr<const Program> Snapshot(
      const std::string& plugin_id) const;
  InvokeResult Invoke(const std::string& plugin_id,
                      const std::string& class_name,
                      const std::string& method,
                      const std::vector<Value>& args,
                      const HostCallHandler& host_call,
                      std::uint64_t step_limit = kMaxStepsPerCallback,
                      int deadline_ms = kDefaultCallbackDeadlineMs) const;

 private:
  struct Slot {
    std::string plugin_id;
    std::shared_ptr<const Program> active;  // swapped atomically
    std::shared_ptr<GlobalState> globals;   // reset on swap
    std::vector<std::string> granted_services;
  };
  mutable std::mutex mutex_;
  std::vector<std::shared_ptr<Slot>> slots_;
  std::shared_ptr<Slot> FindSlot(const std::string& plugin_id) const;
};

}  // namespace tiehuxer::core::plugin::script
