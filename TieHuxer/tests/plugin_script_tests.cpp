// Script sandbox probes (DESIGN §12 fixed set): dead loop steps,
// out-of-bounds, div0, call depth, forged host_call, compile error
// keeps old version, hot swap lets a running callback finish on the
// old version. Plus geometry: 8-byte instructions, code/data caps.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "../src/core/plugin_script.h"

namespace script = tiehuxer::core::plugin::script;

static int checks = 0;
static int failures = 0;
#define CHECK(cond, name)                                       \
  do {                                                          \
    ++checks;                                                   \
    if (!(cond)) {                                              \
      ++failures;                                               \
      std::printf("FAIL %s (line %d)\n", name, __LINE__);       \
    }                                                           \
  } while (0)

static script::InvokeResult Run(
    const std::string& source, const std::string& cls = "插件",
    const std::string& method = "菜单动作",
    const std::vector<std::string>& granted = {},
    const script::HostCallHandler& handler = nullptr,
    std::uint64_t step_limit = script::kMaxStepsPerCallback) {
  const auto compiled = script::CompileScript(source);
  if (!compiled.ok) {
    script::InvokeResult r;
    r.fault = script::Fault::NoEntry;
    r.message = compiled.errors.empty() ? "compile" : compiled.errors[0];
    return r;
  }
  return script::InvokeProgram(*compiled.program, cls, method, {}, granted,
                               handler, step_limit);
}

static std::string ReadFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

int main(int argc, char** argv) {
  // Geometry constants (THP-7).
  CHECK(sizeof(script::Instr) == 8, "instruction is 8 bytes");
  CHECK(script::kMaxInstructions * 8 == 32 * 1024, "code region 32 KiB");
  CHECK(script::kDataGuardBytes + script::kDataGlobalBytes +
                script::kDataFrameBytes ==
            script::kDataBytes,
        "data region 16B+24KiB+8KiB=32KiB");
  CHECK(script::kMaxStepsPerCallback == 500000, "500k steps");
  CHECK(script::kMaxSlots == 16, "16 slots");

  // Basic arithmetic / control flow / text.
  {
    const auto r = Run(
        "类 插件\n"
        " 方法 菜单动作()\n"
        "  变量 总和 : 整数型 = 0\n"
        "  变量 i : 整数型 = 1\n"
        "  循环 i <= 10\n"
        "   总和 += i\n"
        "   i += 1\n"
        "  结束 循环\n"
        "  如果 总和 == 55\n"
        "   返回 [[ok]] + 文本.转文本(总和)\n"
        "  否则\n"
        "   返回 [[bad]]\n"
        "  结束 如果\n"
        " 结束 方法\n"
        "结束 类\n");
    CHECK(r.ok && r.value.text == "ok55", "loop+if+concat");
  }
  // Method calls + recursion within depth.
  {
    const auto r = Run(
        "类 插件\n"
        " 方法 阶乘(n : 整数型) : 整数型\n"
        "  如果 n <= 1\n   返回 1\n  结束 如果\n"
        "  返回 n * 阶乘(n - 1)\n"
        " 结束 方法\n"
        " 方法 菜单动作()\n  返回 阶乘(6)\n 结束 方法\n"
        "结束 类\n");
    CHECK(r.ok && r.value.integer == 720, "recursion factorial");
  }
  // Dead loop terminated by step budget, host not stuck.
  {
    const auto r = Run(
        "类 插件\n 方法 菜单动作()\n  循环 真\n  结束 循环\n"
        " 结束 方法\n结束 类\n",
        "插件", "菜单动作", {}, nullptr, 10000);
    CHECK(!r.ok && r.fault == script::Fault::Steps, "dead loop steps fault");
    CHECK(r.steps > 10000 && r.steps <= 10001, "steps counted");
  }
  // Div zero.
  {
    const auto r = Run(
        "类 插件\n 方法 菜单动作()\n  变量 x : 整数型 = 0\n"
        "  返回 1 / x\n 结束 方法\n结束 类\n");
    CHECK(!r.ok && r.fault == script::Fault::DivZero, "div0 fault");
  }
  // Call depth bomb.
  {
    const auto r = Run(
        "类 插件\n 方法 深()\n  返回 深()\n 结束 方法\n"
        " 方法 菜单动作()\n  返回 深()\n 结束 方法\n结束 类\n");
    CHECK(!r.ok && r.fault == script::Fault::Stack, "call depth fault");
  }
  // Out of bounds: heap growth past the 24 KiB global region.
  {
    const auto r = Run(
        "类 插件\n 方法 菜单动作()\n"
        "  变量 s : 文本型 = [[0123456789abcdef]]\n"
        "  变量 i : 整数型 = 0\n"
        "  循环 i < 20\n   s = s + s\n   i += 1\n  结束 循环\n"
        "  返回 文本.长度(s)\n 结束 方法\n结束 类\n");
    CHECK(!r.ok && r.fault == script::Fault::OutOfBounds, "heap oob fault");
  }
  // Host call whitelist: unlisted dotted call is a compile error.
  {
    const auto c = script::CompileScript(
        "类 插件\n 方法 菜单动作()\n  系统.执行([[rm]])\n"
        " 结束 方法\n结束 类\n");
    CHECK(!c.ok, "unlisted host call rejected at compile");
    CHECK(!c.errors.empty() &&
              c.errors[0].find("白名单") != std::string::npos,
          "rejection names whitelist");
  }
  // Ungranted service faults at run time; granted runs.
  {
    const std::string src =
        "类 插件\n 方法 菜单动作()\n"
        "  诊断.上报信息([[你好]])\n  返回 7\n 结束 方法\n结束 类\n";
    std::string seen;
    script::HostCallHandler handler =
        [&](int fn_id, const std::vector<script::Value>& args,
            script::Value* result, std::string*) {
          seen = std::to_string(fn_id) + ":" + args[0].text;
          *result = script::Value::Int(0);
          return true;
        };
    const auto denied = Run(src, "插件", "菜单动作", {}, handler);
    CHECK(!denied.ok && denied.fault == script::Fault::HostCall,
          "ungranted host call fault");
    const auto allowed = Run(src, "插件", "菜单动作",
                             {"tiehuxer.host.diagnostics"}, handler);
    CHECK(allowed.ok && allowed.value.integer == 7 && seen == "1:你好",
          "granted host call runs");
  }
  // Settings read through host handler (no service needed).
  {
    const std::string src =
        "类 插件\n 方法 菜单动作()\n"
        "  返回 设置.取文本([[greeting]])\n 结束 方法\n结束 类\n";
    script::HostCallHandler handler =
        [](int, const std::vector<script::Value>&,
           script::Value* result, std::string*) {
          *result = script::Value::Text("你好，插件！");
          return true;
        };
    const auto r = Run(src, "插件", "菜单动作", {}, handler);
    CHECK(r.ok && r.value.text == "你好，插件！", "settings host call");
  }
  // Forged bytecode: verifier rejects bad host id / jump / opcode,
  // VM faults instead of executing.
  {
    const auto c = script::CompileScript(
        "类 插件\n 方法 菜单动作()\n  返回 1\n 结束 方法\n结束 类\n");
    CHECK(c.ok, "forge base compiles");
    script::Program forged = *c.program;
    forged.code[0].op = 200;
    CHECK(!script::VerifyBytecode(forged).empty(),
          "verifier rejects bad opcode");
    forged = *c.program;
    forged.code[0].op = 27;  // OpHostCall
    forged.code[0].imm = 999;
    forged.code[0].a = 0;
    CHECK(!script::VerifyBytecode(forged).empty(),
          "verifier rejects forged host_call id");
    const auto r = script::InvokeProgram(forged, "插件", "菜单动作", {},
                                         {}, nullptr);
    CHECK(!r.ok && r.fault == script::Fault::HostCall,
          "VM faults on forged host_call");
    forged = *c.program;
    forged.code[0].op = 24;  // OpJump
    forged.code[0].imm = 99999;
    CHECK(!script::VerifyBytecode(forged).empty(),
          "verifier rejects bad jump");
    const auto r2 = script::InvokeProgram(forged, "插件", "菜单动作", {},
                                          {}, nullptr);
    CHECK(!r2.ok && r2.fault == script::Fault::BadPc, "VM badpc fault");
  }
  // Code cap: >4096 instructions is a compile error, not truncation.
  {
    std::string src = "类 插件\n 方法 菜单动作()\n  变量 x : 整数型 = 0\n";
    for (int i = 0; i < 3000; ++i) src += "  x += 1\n";
    src += "  返回 x\n 结束 方法\n结束 类\n";
    const auto c = script::CompileScript(src);
    CHECK(!c.ok && !c.errors.empty() &&
              c.errors[0].find("代码区超限") != std::string::npos,
          "code cap compile error");
  }
  // Compile error keeps the old version; hot swap replaces atomically;
  // globals persist within a version and reset on swap.
  {
    script::ScriptRuntime runtime;
    const std::string v1 =
        "类 插件\n 变量 计数 : 整数型 = 0\n"
        " 方法 菜单动作()\n  计数 += 1\n  返回 计数\n 结束 方法\n"
        "结束 类\n";
    CHECK(runtime.LoadOrReplace("example.x", v1, {}).ok, "load v1");
    CHECK(runtime.Invoke("example.x", "插件", "菜单动作", {}, nullptr)
                  .value.integer == 1,
          "globals first call");
    CHECK(runtime.Invoke("example.x", "插件", "菜单动作", {}, nullptr)
                  .value.integer == 2,
          "globals persist in version");
    const auto bad = runtime.LoadOrReplace(
        "example.x", "类 插件\n 方法 菜单动作(\n结束 类\n", {});
    CHECK(!bad.ok, "broken source rejected");
    CHECK(runtime.Invoke("example.x", "插件", "菜单动作", {}, nullptr)
                  .value.integer == 3,
          "compile error keeps old version running");
    const std::string v2 =
        "类 插件\n 变量 计数 : 整数型 = 100\n"
        " 方法 菜单动作()\n  计数 += 1\n  返回 计数\n 结束 方法\n"
        "结束 类\n";
    CHECK(runtime.LoadOrReplace("example.x", v2, {}).ok, "hot swap v2");
    CHECK(runtime.Invoke("example.x", "插件", "菜单动作", {}, nullptr)
                  .value.integer == 101,
          "swap resets globals, new code runs");
    CHECK(runtime.Unload("example.x") && !runtime.HasSlot("example.x"),
          "unload frees slot");
  }
  // Running callback finishes on old version: host handler swaps the
  // plugin mid-callback; the outer call still returns the old
  // version's result, the next call runs the new one.
  {
    script::ScriptRuntime runtime;
    const std::string v1 =
        "类 插件\n 方法 菜单动作()\n"
        "  诊断.上报信息([[swap]])\n  返回 1\n 结束 方法\n结束 类\n";
    const std::string v2 =
        "类 插件\n 方法 菜单动作()\n  返回 2\n 结束 方法\n结束 类\n";
    CHECK(runtime.LoadOrReplace("example.y", v1,
                                {"tiehuxer.host.diagnostics"})
              .ok,
          "load swap v1");
    bool swapped = false;
    script::HostCallHandler handler =
        [&](int, const std::vector<script::Value>&, script::Value* result,
            std::string*) {
          if (!swapped) {
            swapped = true;
            runtime.LoadOrReplace("example.y", v2,
                                  {"tiehuxer.host.diagnostics"});
          }
          *result = script::Value::Int(0);
          return true;
        };
    const auto outer =
        runtime.Invoke("example.y", "插件", "菜单动作", {}, handler);
    CHECK(outer.ok && outer.value.integer == 1,
          "running callback finishes old version");
    const auto next =
        runtime.Invoke("example.y", "插件", "菜单动作", {}, handler);
    CHECK(next.ok && next.value.integer == 2,
          "next call enters new version");
  }
  // Slot cap 16.
  {
    script::ScriptRuntime runtime;
    const std::string src =
        "类 插件\n 方法 菜单动作()\n  返回 0\n 结束 方法\n结束 类\n";
    bool all_ok = true;
    for (int i = 0; i < 16; ++i)
      all_ok &= runtime.LoadOrReplace("example.s" + std::to_string(i), src,
                                      {})
                    .ok;
    CHECK(all_ok && runtime.slot_count() == 16, "16 slots load");
    CHECK(!runtime.LoadOrReplace("example.s16", src, {}).ok,
          "17th slot refused");
  }
  // Entry missing / type fault named.
  {
    const auto r = Run(
        "类 插件\n 方法 菜单动作()\n  返回 [[x]] + 1\n 结束 方法\n"
        "结束 类\n");
    CHECK(!r.ok && r.fault == script::Fault::Type, "text+int type fault");
    const auto missing = Run(
        "类 插件\n 方法 菜单动作()\n  返回 0\n 结束 方法\n结束 类\n",
        "插件", "不存在");
    CHECK(!missing.ok && missing.fault == script::Fault::NoEntry,
          "missing entry fault");
  }

  // ---- v1 数组 (2026-12-27) ----
  {
    const auto r = Run(
        "类 插件\n 方法 菜单动作()\n"
        "  变量 表 : 整数型[] = [10, 20, 30]\n"
        "  表[1] += 5\n"
        "  表.添加(40)\n"
        "  变量 总和 : 整数型 = 0\n"
        "  变量 i : 整数型 = 0\n"
        "  循环 i < 表.长度\n   总和 += 表[i]\n   i += 1\n  结束 循环\n"
        "  返回 总和\n 结束 方法\n结束 类\n");
    CHECK(r.ok && r.value.integer == 105, "array literal/index/push/len");
  }
  {
    // Sized creation (结绳 form), reference semantics, text elems.
    const auto r = Run(
        "类 插件\n 方法 菜单动作()\n"
        "  变量 表 : 文本型[2]\n"
        "  表[0] = [[甲]]\n  表[1] = [[乙]]\n"
        "  变量 别名 : 文本型[] = 表\n"
        "  别名[0] = [[丙]]\n"
        "  返回 表[0] + 表[1] + 文本.转文本(表.长度)\n"
        " 结束 方法\n结束 类\n");
    CHECK(r.ok && r.value.text == "丙乙2", "sized array + aliasing");
  }
  {
    // Index faults named; negative, ==length, non-array, bad length.
    const auto oob = Run(
        "类 插件\n 方法 菜单动作()\n  变量 表 = [1]\n  返回 表[1]\n"
        " 结束 方法\n结束 类\n");
    CHECK(!oob.ok && oob.fault == script::Fault::Index &&
              oob.message.find("下标越界") != std::string::npos,
          "index oob named fault");
    const auto neg = Run(
        "类 插件\n 方法 菜单动作()\n  变量 表 = [1]\n  表[0 - 1] = 2\n"
        "  返回 0\n 结束 方法\n结束 类\n");
    CHECK(!neg.ok && neg.fault == script::Fault::Index, "negative index");
    const auto notarr = Run(
        "类 插件\n 方法 菜单动作()\n  变量 x : 整数型 = 3\n  返回 x[0]\n"
        " 结束 方法\n结束 类\n");
    CHECK(!notarr.ok && notarr.fault == script::Fault::Type,
          "index non-array type fault");
    const auto toolong = Run(
        "类 插件\n 方法 菜单动作()\n  变量 表 : 整数型[2000]\n"
        "  返回 表.长度\n 结束 方法\n结束 类\n");
    CHECK(!toolong.ok && toolong.fault == script::Fault::OutOfBounds &&
              toolong.message.find("长度超限") != std::string::npos,
          "array length cap named fault");
  }
  {
    // Data budget: many arrays exhaust the 24 KiB region, named oob,
    // not a crash; identity equality; ordering is a type fault.
    const auto budget = Run(
        "类 插件\n 方法 菜单动作()\n"
        "  变量 池 : 整数型[] = []\n"
        "  变量 i : 整数型 = 0\n"
        "  循环 i < 100\n"
        "   变量 块 : 整数型[256]\n   池.添加(块)\n   i += 1\n"
        "  结束 循环\n  返回 池.长度\n 结束 方法\n结束 类\n");
    CHECK(!budget.ok && budget.fault == script::Fault::OutOfBounds,
          "array heap budget oob");
    const auto ident = Run(
        "类 插件\n 方法 菜单动作()\n"
        "  变量 a = [1]\n  变量 b = a\n  变量 c = [1]\n"
        "  如果 a == b 并且 a != c\n   返回 1\n  结束 如果\n  返回 0\n"
        " 结束 方法\n结束 类\n");
    CHECK(ident.ok && ident.value.integer == 1, "array identity equality");
    const auto ord = Run(
        "类 插件\n 方法 菜单动作()\n  变量 a = [1]\n  变量 b = [2]\n"
        "  如果 a < b\n   返回 1\n  结束 如果\n  返回 0\n"
        " 结束 方法\n结束 类\n");
    CHECK(!ord.ok && ord.fault == script::Fault::Type,
          "array ordering type fault");
  }
  {
    // Global array persists across callbacks in one version,
    // resets on hot swap; array cannot cross host boundary.
    script::ScriptRuntime runtime;
    const std::string v1 =
        "类 插件\n 变量 记录 : 整数型[] = []\n"
        " 方法 菜单动作()\n  记录.添加(记录.长度 + 1)\n"
        "  返回 记录.长度 * 10 + 记录[记录.长度 - 1]\n 结束 方法\n"
        "结束 类\n";
    CHECK(runtime.LoadOrReplace("example.arr", v1, {}).ok, "load arr v1");
    CHECK(runtime.Invoke("example.arr", "插件", "菜单动作", {}, nullptr)
                  .value.integer == 11,
          "global array first call");
    CHECK(runtime.Invoke("example.arr", "插件", "菜单动作", {}, nullptr)
                  .value.integer == 22,
          "global array persists in version");
    CHECK(runtime.LoadOrReplace("example.arr", v1, {}).ok, "swap arr");
    CHECK(runtime.Invoke("example.arr", "插件", "菜单动作", {}, nullptr)
                  .value.integer == 11,
          "swap resets global array");
    const auto cross = Run(
        "类 插件\n 方法 菜单动作()\n  变量 表 = [1]\n"
        "  诊断.上报信息(表)\n  返回 0\n 结束 方法\n结束 类\n",
        "插件", "菜单动作", {"tiehuxer.host.diagnostics"},
        [](int, const std::vector<script::Value>&, script::Value* result,
           std::string*) { *result = script::Value::Int(0); return true; });
    CHECK(!cross.ok && cross.fault == script::Fault::Type &&
              cross.message.find("不能传给宿主") != std::string::npos,
          "array host-boundary named fault");
  }

  // ---- v1 闭包 (2026-12-27) ----
  {
    // Snapshot capture: outer writes after creation are not seen.
    const auto r = Run(
        "类 插件\n 方法 菜单动作()\n"
        "  变量 基数 : 整数型 = 10\n"
        "  变量 加 : 函数型 = 方法(x : 整数型) : 整数型\n"
        "   返回 x + 基数\n  结束 方法\n"
        "  基数 = 99\n"
        "  返回 加(5)\n 结束 方法\n结束 类\n");
    CHECK(r.ok && r.value.integer == 15, "closure snapshot capture");
  }
  {
    // Env writes persist across calls (counter); two instances are
    // independent; loop-variable snapshot per iteration.
    const auto r = Run(
        "类 插件\n"
        " 方法 造计数器(起 : 整数型) : 函数型\n"
        "  变量 n : 整数型 = 起\n"
        "  返回 方法() : 整数型\n   n += 1\n   返回 n\n  结束 方法\n"
        " 结束 方法\n"
        " 方法 菜单动作()\n"
        "  变量 a = 造计数器(0)\n  变量 b = 造计数器(100)\n"
        "  a()\n  a()\n"
        "  变量 表 : 函数型[] = []\n"
        "  变量 i : 整数型 = 0\n"
        "  循环 i < 3\n"
        "   变量 副本 : 整数型 = i\n"
        "   表.添加(方法() : 整数型\n    返回 副本\n   结束 方法)\n"
        "   i += 1\n  结束 循环\n"
        "  变量 f0 = 表[0]\n  变量 f2 = 表[2]\n"
        "  返回 a() * 1000 + b() * 10 + f0() * 3 + f2()\n"
        " 结束 方法\n结束 类\n");
    // a()=3, b()=101, f0()=0, f2()=2 -> 3000+1010+0+2
    CHECK(r.ok && r.value.integer == 4012,
          "closure env persist + independent + loop snapshot");
  }
  {
    // Nested closure capture chain; closure over array shares object;
    // closure as argument; immediate call.
    const auto r = Run(
        "类 插件\n"
        " 方法 应用(f : 函数型, x : 整数型) : 整数型\n  返回 f(x)\n 结束 方法\n"
        " 方法 菜单动作()\n"
        "  变量 表 : 整数型[] = [1]\n"
        "  变量 外 : 函数型 = 方法() : 函数型\n"
        "   变量 倍 : 整数型 = 3\n"
        "   返回 方法(x : 整数型) : 整数型\n"
        "    表.添加(x)\n    返回 x * 倍 + 表.长度\n   结束 方法\n"
        "  结束 方法\n"
        "  变量 内 = 外()\n"
        "  变量 直接 : 整数型 = 方法(x : 整数型) : 整数型\n"
        "   返回 x + 1\n  结束 方法(41)\n"
        "  返回 应用(内, 10) * 100 + 直接\n"
        " 结束 方法\n结束 类\n");
    // 内(10): 表=[1,10] len2, 30+2=32; 直接=42 -> 3242
    CHECK(r.ok && r.value.integer == 3242,
          "nested closure + array share + arg + immediate");
  }
  {
    // Global closure persists across callbacks, recurses via global,
    // resets on swap. Compile error keeps old closure version.
    script::ScriptRuntime runtime;
    const std::string v1 =
        "类 插件\n 变量 阶乘 : 函数型 = 0\n 变量 已装 : 逻辑型 = 假\n"
        " 方法 菜单动作()\n"
        "  如果 非 已装\n"
        "   阶乘 = 方法(n : 整数型) : 整数型\n"
        "    如果 n <= 1\n     返回 1\n    结束 如果\n"
        "    返回 n * 阶乘(n - 1)\n   结束 方法\n"
        "   已装 = 真\n  结束 如果\n"
        "  返回 阶乘(5)\n 结束 方法\n结束 类\n";
    CHECK(runtime.LoadOrReplace("example.clo", v1, {}).ok, "load clo v1");
    CHECK(runtime.Invoke("example.clo", "插件", "菜单动作", {}, nullptr)
                  .value.integer == 120,
          "global closure recursion");
    CHECK(runtime.Invoke("example.clo", "插件", "菜单动作", {}, nullptr)
                  .value.integer == 120,
          "global closure persists in version");
    const auto bad = runtime.LoadOrReplace(
        "example.clo",
        "类 插件\n 方法 菜单动作()\n  变量 f = 方法(\n 结束 方法\n"
        "结束 类\n", {});
    CHECK(!bad.ok, "broken closure source rejected");
    CHECK(runtime.Invoke("example.clo", "插件", "菜单动作", {}, nullptr)
                  .value.integer == 120,
          "compile error keeps old closure version");
    CHECK(runtime.LoadOrReplace("example.clo", v1, {}).ok, "swap clo");
    CHECK(runtime.Invoke("example.clo", "插件", "菜单动作", {}, nullptr)
                  .value.integer == 120,
          "swap reinstalls closure, no stale env");
  }
  {
    // Closure faults: call non-closure, arity, capture cap, break
    // escaping a closure, step budget inside closure.
    const auto notclo = Run(
        "类 插件\n 方法 菜单动作()\n  变量 x : 整数型 = 1\n  返回 x()\n"
        " 结束 方法\n结束 类\n");
    CHECK(!notclo.ok && notclo.fault == script::Fault::Type,
          "call non-closure type fault");
    const auto arity = Run(
        "类 插件\n 方法 菜单动作()\n"
        "  变量 f = 方法(x : 整数型) : 整数型\n   返回 x\n  结束 方法\n"
        "  返回 f(1, 2)\n 结束 方法\n结束 类\n");
    CHECK(!arity.ok && arity.fault == script::Fault::Type &&
              arity.message.find("参数个数不符") != std::string::npos,
          "closure arity named fault");
    std::string cap_src = "类 插件\n 方法 菜单动作()\n";
    for (int i = 0; i < 17; ++i)
      cap_src += "  变量 v" + std::to_string(i) + " : 整数型 = " +
                 std::to_string(i) + "\n";
    cap_src += "  变量 f = 方法() : 整数型\n   返回 ";
    for (int i = 0; i < 17; ++i)
      cap_src += (i ? " + v" : "v") + std::to_string(i);
    cap_src += "\n  结束 方法\n  返回 f()\n 结束 方法\n结束 类\n";
    const auto cap = script::CompileScript(cap_src);
    CHECK(!cap.ok && !cap.errors.empty() &&
              cap.errors[0].find("捕获超限") != std::string::npos,
          "capture cap compile error");
    const auto brk = script::CompileScript(
        "类 插件\n 方法 菜单动作()\n"
        "  变量 i : 整数型 = 0\n  循环 i < 3\n"
        "   变量 f = 方法()\n    跳出\n   结束 方法\n"
        "   i += 1\n  结束 循环\n  返回 i\n 结束 方法\n结束 类\n");
    CHECK(!brk.ok, "break cannot escape closure");
    const auto steps = Run(
        "类 插件\n 方法 菜单动作()\n"
        "  变量 f = 方法()\n   循环 真\n   结束 循环\n  结束 方法\n"
        "  f()\n  返回 0\n 结束 方法\n结束 类\n",
        "插件", "菜单动作", {}, nullptr, 10000);
    CHECK(!steps.ok && steps.fault == script::Fault::Steps,
          "step budget inside closure");
  }
  {
    // Forged closure/array bytecode: verifier + VM named rejection.
    const auto c = script::CompileScript(
        "类 插件\n 方法 菜单动作()\n"
        "  变量 f = 方法() : 整数型\n   返回 1\n  结束 方法\n"
        "  返回 f()\n 结束 方法\n结束 类\n");
    CHECK(c.ok && c.program->closures.size() == 1, "closure compiles");
    script::Program forged = *c.program;
    for (auto& in : forged.code)
      if (in.op == 35) in.imm = 99;  // OpMakeClosure
    CHECK(!script::VerifyBytecode(forged).empty(),
          "verifier rejects forged closure index");
    const auto r = script::InvokeProgram(forged, "插件", "菜单动作", {},
                                         {}, nullptr);
    CHECK(!r.ok && r.fault == script::Fault::BadPc,
          "VM faults on forged closure index");
    forged = *c.program;
    forged.closures[0].capture_count = 99;
    CHECK(!script::VerifyBytecode(forged).empty(),
          "verifier rejects capture overflow");
  }

  // Shipped examples / SDK template / interface library compile in
  // the subset and the hello action really runs (argv[1] = TieHuxer
  // root, passed by tools/run-tests.sh).
  if (argc > 1) {
    const std::string root = argv[1];
    const std::string hello =
        ReadFile(root + "/examples/plugins/hello-menu/main.t");
    CHECK(!hello.empty() && script::CompileScript(hello).ok,
          "hello-menu example compiles");
    const std::string lint =
        ReadFile(root + "/examples/plugins/todo-lint/main.t");
    CHECK(!lint.empty() && script::CompileScript(lint).ok,
          "todo-lint example compiles");
    const std::string arrclo =
        ReadFile(root + "/examples/plugins/array-closure/main.t");
    CHECK(!arrclo.empty() && script::CompileScript(arrclo).ok,
          "array-closure example compiles");
    {
      script::ScriptRuntime runtime;
      std::vector<std::string> reports;
      script::HostCallHandler handler =
          [&](int fn_id, const std::vector<script::Value>& args,
              script::Value* result, std::string*) {
            if (fn_id == 8) *result = script::Value::Text("// TODO 与 FIXME");
            else {
              if (fn_id == 2) reports.push_back(args[0].text);
              *result = script::Value::Int(0);
            }
            return true;
          };
      CHECK(runtime.LoadOrReplace(
                "example.array-closure", arrclo,
                {"tiehuxer.host.diagnostics", "tiehuxer.host.editor"})
                .ok,
            "array-closure example loads");
      const auto first = runtime.Invoke("example.array-closure",
                                        "数组闭包插件", "菜单动作", {},
                                        handler);
      const auto second = runtime.Invoke("example.array-closure",
                                         "数组闭包插件", "菜单动作", {},
                                         handler);
      CHECK(first.ok && second.ok && reports.size() == 2 &&
                reports[0].find("命中 2 类") != std::string::npos &&
                reports[0].find("累计运行=1") != std::string::npos &&
                reports[1].find("累计运行=2") != std::string::npos,
            "array-closure example runs, history persists");
    }
    const std::string tmpl =
        ReadFile(root + "/../plugin-sdk/template/源代码/初始代码.t");
    CHECK(!tmpl.empty() && script::CompileScript(tmpl).ok,
          "SDK template compiles");
    const std::string iface =
        ReadFile(root + "/../plugin-sdk/宿主接口.t");
    CHECK(!iface.empty() && script::CompileScript(iface).ok,
          "SDK interface library compiles");
    // SDK v2 structured diagnostics are in the host-call table
    // with the right arity; v1 calls stay (old plugins compatible).
    const auto* loc_call = script::FindHostCall("诊断.上报位置");
    const auto* link_call = script::FindHostCall("诊断.上报链接");
    const auto* event_call = script::FindHostCall("诊断.上报事件");
    CHECK(loc_call && loc_call->min_args == 5 &&
              link_call && link_call->min_args == 3 &&
              event_call && event_call->min_args == 3 &&
              script::FindHostCall("诊断.上报信息") != nullptr,
          "SDK v2 diagnostic calls registered, v1 retained");
    std::vector<std::string> reported;
    script::HostCallHandler handler =
        [&](int fn_id, const std::vector<script::Value>& args,
            script::Value* result, std::string*) {
          if (fn_id == 1) reported.push_back(args[0].text);
          if (fn_id == 18)
            reported.push_back("loc:" + args[0].text + ":" +
                               args[2].text + ":" +
                               std::to_string(args[3].integer));
          if (fn_id == 4) *result = script::Value::Text("你好，插件！");
          else if (fn_id == 5) *result = script::Value::Int(2);
          else if (fn_id == 6) *result = script::Value::Logic(false);
          else *result = script::Value::Int(0);
          return true;
        };
    const auto compiled = script::CompileScript(hello);
    const auto r = script::InvokeProgram(
        *compiled.program, "你好菜单插件", "菜单动作", {},
        {"tiehuxer.host.diagnostics", "tiehuxer.host.project"}, handler);
    CHECK(r.ok && reported.size() == 3 &&
              reported[0] == "你好，插件！" &&
              reported[2] == "loc:信息:源代码/初始代码.t:1",
          "hello action reports greeting x repeat + SDK v2 location");
  }

  std::printf("plugin_script tests: %d checks, %d failures\n", checks,
              failures);
  return failures == 0 ? 0 : 1;
}
