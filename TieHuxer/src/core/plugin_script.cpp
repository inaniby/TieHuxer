// Script sandbox implementation. See plugin_script.h.
#include "plugin_script.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <set>
#include <utility>

namespace tiehuxer::core::plugin::script {
namespace {

enum Op : std::uint8_t {
  OpNop = 0,
  OpConstInt,    // imm = int32 value
  OpConstText,   // imm = string-pool offset (u32 length prefix)
  OpConstLogic,  // a = 0/1
  OpLoadLocal,   // imm = local index
  OpStoreLocal,
  OpLoadGlobal,  // imm = global index
  OpStoreGlobal,
  OpPop,
  OpAdd, OpSub, OpMul, OpDiv, OpMod,
  OpEq, OpNe, OpLt, OpLe, OpGt, OpGe,
  OpAnd, OpOr, OpNot, OpNeg,
  OpJump,         // imm = target pc
  OpJumpIfFalse,  // imm = target pc, pops condition
  OpCall,         // imm = method index, a = nargs
  OpHostCall,     // imm = fn_id, a = nargs
  OpReturn,
  // v1 数组/闭包 (appended: existing numbering is a compatibility
  // surface for forged-bytecode probes).
  OpArrayNew,      // pop length, push array of zeros
  OpArrayLiteral,  // imm = element count, pop elems, push array
  OpLoadElem,      // pop index, pop array, push element
  OpStoreElem,     // pop value, pop index, pop array; a: 0=,1+=,2-=
  OpArrayLen,      // pop array/text, push length
  OpArrayPush,     // pop value, pop array, push new length
  OpMakeClosure,   // imm = closure index, a = capture count
  OpLoadCapture,   // imm = env index of the running closure
  OpStoreCapture,  // imm = env index
  OpCallClosure,   // stack: closure, args...; a = nargs
  OpMax = OpCallClosure,
};

bool IsIdentStart(unsigned char c) {
  return c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         c == '_';
}
bool IsIdentChar(unsigned char c) {
  return IsIdentStart(c) || (c >= '0' && c <= '9');
}

struct Token {
  enum Kind { Ident, Number, Str, Sym, End } kind = End;
  std::string text;
  std::int64_t number = 0;
  int line = 1;
};

struct LexResult {
  std::vector<Token> tokens;
  std::string error;
};

LexResult Lex(const std::string& src) {
  LexResult out;
  std::size_t i = 0;
  int line = 1;
  auto fail = [&](const std::string& msg) {
    out.error = "行 " + std::to_string(line) + ": " + msg;
  };
  while (i < src.size()) {
    const unsigned char c = static_cast<unsigned char>(src[i]);
    if (c == '\n') { ++line; ++i; continue; }
    if (c == ' ' || c == '\t' || c == '\r') { ++i; continue; }
    if (c == '/' && i + 1 < src.size() && src[i + 1] == '/') {
      while (i < src.size() && src[i] != '\n') ++i;
      continue;
    }
    if (c == '[' && i + 1 < src.size() && src[i + 1] == '[') {
      const std::size_t close = src.find("]]", i + 2);
      if (close == std::string::npos) { fail("长文本 [[...]] 未闭合"); return out; }
      Token t; t.kind = Token::Str; t.line = line;
      t.text = src.substr(i + 2, close - (i + 2));
      line += static_cast<int>(std::count(t.text.begin(), t.text.end(), '\n'));
      i = close + 2;
      out.tokens.push_back(std::move(t));
      continue;
    }
    if (c == '"') {
      Token t; t.kind = Token::Str; t.line = line;
      ++i;
      bool closed = false;
      while (i < src.size()) {
        if (src[i] == '"') { closed = true; ++i; break; }
        if (src[i] == '\n') break;
        if (src[i] == '\\' && i + 1 < src.size()) {
          const char e = src[i + 1];
          t.text += e == 'n' ? '\n' : e == 't' ? '\t' : e;
          i += 2;
        } else {
          t.text += src[i++];
        }
      }
      if (!closed) { fail("文本字面量未闭合（多行文本请用 [[...]]）"); return out; }
      out.tokens.push_back(std::move(t));
      continue;
    }
    if (c >= '0' && c <= '9') {
      Token t; t.kind = Token::Number; t.line = line;
      std::int64_t v = 0;
      while (i < src.size() && src[i] >= '0' && src[i] <= '9') {
        v = v * 10 + (src[i] - '0');
        if (v > 2147483647LL) { fail("整数字面量超出子集范围（32 位）"); return out; }
        ++i;
      }
      t.number = v;
      out.tokens.push_back(t);
      continue;
    }
    if (IsIdentStart(c)) {
      Token t; t.kind = Token::Ident; t.line = line;
      while (i < src.size() &&
             IsIdentChar(static_cast<unsigned char>(src[i]))) {
        t.text += src[i++];
      }
      out.tokens.push_back(std::move(t));
      continue;
    }
    // Two-character symbols first.
    if (i + 1 < src.size()) {
      const std::string two = src.substr(i, 2);
      if (two == "==" || two == "!=" || two == "<=" || two == ">=" ||
          two == "+=" || two == "-=") {
        Token t; t.kind = Token::Sym; t.text = two; t.line = line;
        out.tokens.push_back(t);
        i += 2;
        continue;
      }
    }
    if (std::string("(),.:=<>+-*/%@[]").find(static_cast<char>(c)) !=
        std::string::npos) {
      Token t; t.kind = Token::Sym; t.text = std::string(1, static_cast<char>(c));
      t.line = line;
      out.tokens.push_back(t);
      ++i;
      continue;
    }
    fail(std::string("子集不支持的字符：") + src.substr(i, 1));
    return out;
  }
  Token end; end.kind = Token::End; end.line = line;
  out.tokens.push_back(end);
  return out;
}

struct Compiler {
  std::vector<Token> toks;
  std::size_t pos = 0;
  Program program;
  std::string error;
  // name -> global index; method key "类.方法" -> method index
  std::map<std::string, int> globals;
  std::map<std::string, int> methods;
  std::string current_class;
  // Function contexts: one per method, plus one per nested anonymous
  // 方法 (closure) being parsed. Locals: scope stack of name -> slot;
  // slots never reused within a function (bounded by frame budget).
  // A closure's captures are resolved against enclosing contexts at
  // parse time; the source descriptor tells the make-closure site
  // (in the parent, emitted after the body) what to load.
  struct Capture {
    std::string name;
    bool from_parent_capture = false;  // else parent local slot
    int source_index = 0;
  };
  struct LoopCtx { std::vector<int> breaks; std::vector<int> continues; };
  struct FuncCtx {
    bool is_closure = false;
    std::vector<std::map<std::string, int>> scopes;
    int next_local = 0;
    int max_local = 0;
    std::vector<LoopCtx> loops;
    std::vector<Capture> captures;  // closures only, env order
  };
  std::vector<FuncCtx> funcs;
  FuncCtx& Cur() { return funcs.back(); }
  // Forward calls patched after all methods are known.
  struct PendingCall { int pc; std::string key; int line; };
  std::vector<PendingCall> pending_calls;

  const Token& Peek(std::size_t ahead = 0) const {
    return toks[std::min(pos + ahead, toks.size() - 1)];
  }
  Token Next() { return toks[std::min(pos++, toks.size() - 1)]; }
  bool AtIdent(const char* text) const {
    return Peek().kind == Token::Ident && Peek().text == text;
  }
  bool AtSym(const char* text) const {
    return Peek().kind == Token::Sym && Peek().text == text;
  }
  bool EatIdent(const char* text) {
    if (!AtIdent(text)) return false;
    Next(); return true;
  }
  bool EatSym(const char* text) {
    if (!AtSym(text)) return false;
    Next(); return true;
  }
  bool Fail(const Token& at, const std::string& msg) {
    if (error.empty())
      error = "行 " + std::to_string(at.line) + ": " + msg;
    return false;
  }
  int Emit(Op op, std::int32_t imm = 0, std::uint8_t a = 0) {
    Instr in; in.op = op; in.a = a; in.imm = imm;
    program.code.push_back(in);
    return static_cast<int>(program.code.size()) - 1;
  }
  void Patch(int pc, std::int32_t target) { program.code[pc].imm = target; }
  int Here() const { return static_cast<int>(program.code.size()); }

  int AddString(const std::string& text) {
    const int offset = static_cast<int>(program.string_pool.size());
    const std::uint32_t len = static_cast<std::uint32_t>(text.size());
    program.string_pool.append(reinterpret_cast<const char*>(&len), 4);
    program.string_pool += text;
    return offset;
  }

  // Consumes a type annotation: Ident ('.' Ident)* ('[]')? — types
  // are documentation in the subset; values carry their own kind.
  // The sized form 类型[长度] is a creation, handled by declarations,
  // so only the empty [] suffix is consumed here.
  bool ParseType() {
    if (Peek().kind != Token::Ident)
      return Fail(Peek(), "类型名缺失");
    Next();
    while (EatSym(".")) {
      if (Peek().kind != Token::Ident) return Fail(Peek(), "类型名不完整");
      Next();
    }
    if (AtSym("[") && Peek(1).kind == Token::Sym && Peek(1).text == "]") {
      Next();
      Next();
    }
    return true;
  }

  bool ParseProgram() {
    while (Peek().kind != Token::End) {
      if (AtIdent("包名") || AtIdent("导入")) {
        Next();
        if (!ParseType()) return false;
        continue;
      }
      if (AtSym("@")) {  // class-level annotation, skipped
        Next();
        if (Peek().kind == Token::Ident) Next();
        continue;
      }
      if (!AtIdent("类"))
        return Fail(Peek(), "子集顶层只允许 类 定义（收到「" +
                                Peek().text + "」）");
      if (!ParseClass()) return false;
    }
    if (program.methods.empty())
      return Fail(Peek(), "没有可执行的方法");
    for (const PendingCall& call : pending_calls) {
      const auto it = methods.find(call.key);
      if (it == methods.end()) {
        Token at; at.line = call.line;
        return Fail(at, "未知方法「" + call.key +
                            "」（不在本插件内，也不在宿主调用白名单）");
      }
      Patch(call.pc, it->second);
    }
    return true;
  }

  bool ParseClass() {
    Next();  // 类
    if (Peek().kind != Token::Ident) return Fail(Peek(), "类名缺失");
    current_class = Next().text;
    if (AtSym(":"))
      return Fail(Peek(), "脚本子集不支持类继承");
    while (!AtIdent("结束")) {
      if (Peek().kind == Token::End)
        return Fail(Peek(), "类「" + current_class + "」未以 结束 类 关闭");
      if (AtSym("@")) {
        Next();
        if (Peek().kind == Token::Ident) Next();
        if (EatSym("(")) {  // annotation args: skip balanced
          int depth = 1;
          while (depth > 0 && Peek().kind != Token::End) {
            if (AtSym("(")) ++depth;
            if (AtSym(")")) --depth;
            Next();
          }
        }
        continue;
      }
      if (EatIdent("公开") || EatIdent("私有") || EatIdent("受保护") ||
          EatIdent("静态"))
        continue;
      if (AtIdent("变量")) {
        if (!ParseGlobal()) return false;
        continue;
      }
      if (AtIdent("方法")) {
        if (!ParseMethod()) return false;
        continue;
      }
      return Fail(Peek(), "类成员只支持 变量/方法（收到「" +
                              Peek().text + "」）");
    }
    Next();  // 结束
    if (!EatIdent("类")) return Fail(Peek(), "应为 结束 类");
    return true;
  }

  bool ParseGlobal() {
    Next();  // 变量
    if (Peek().kind != Token::Ident) return Fail(Peek(), "变量名缺失");
    const std::string name = Next().text;
    if (globals.count(name))
      return Fail(Peek(), "全局变量重名：" + name);
    bool sized_array = false;
    std::int64_t sized_len = 0;
    if (EatSym(":")) {
      if (!ParseType()) return false;
      // 结绳 sized creation at class level: 类型[字面量长度].
      if (AtSym("[")) {
        Next();
        const Token len = Next();
        if (len.kind != Token::Number)
          return Fail(len, "全局数组长度只支持整数字面量");
        sized_len = len.number;
        if (!EatSym("]")) return Fail(Peek(), "全局数组声明缺 ]");
        sized_array = true;
      }
    }
    Value init = Value::Int(0);
    if (sized_array) {
      if (AtSym("="))
        return Fail(Peek(), "定长数组声明不能再带初值（用 [..] 字面量）");
      if (sized_len < 0 ||
          sized_len > static_cast<std::int64_t>(kMaxArrayLength))
        return Fail(Peek(), "数组长度超限（上限 " +
                                std::to_string(kMaxArrayLength) + "）");
      init = Value::ArrayOf(std::vector<Value>(
          static_cast<std::size_t>(sized_len), Value::Int(0)));
    } else if (EatSym("=")) {
      if (AtSym("[")) {  // array literal of scalar literals
        Next();
        std::vector<Value> elems;
        if (!AtSym("]")) {
          while (true) {
            bool neg = EatSym("-");
            const Token t = Next();
            if (t.kind == Token::Number)
              elems.push_back(Value::Int(neg ? -t.number : t.number));
            else if (t.kind == Token::Str && !neg)
              elems.push_back(Value::Text(t.text));
            else if (t.kind == Token::Ident &&
                     (t.text == "真" || t.text == "假") && !neg)
              elems.push_back(Value::Logic(t.text == "真"));
            else
              return Fail(t, "全局数组字面量只支持标量字面量元素");
            if (elems.size() > kMaxArrayLength)
              return Fail(t, "数组长度超限（上限 " +
                                 std::to_string(kMaxArrayLength) + "）");
            if (!EatSym(",")) break;
          }
        }
        if (!EatSym("]")) return Fail(Peek(), "数组字面量缺 ]");
        init = Value::ArrayOf(std::move(elems));
      } else {
        bool neg = EatSym("-");
        const Token t = Next();
        if (t.kind == Token::Number) init = Value::Int(neg ? -t.number : t.number);
        else if (t.kind == Token::Str && !neg) init = Value::Text(t.text);
        else if (t.kind == Token::Ident && (t.text == "真" || t.text == "假"))
          init = Value::Logic(t.text == "真");
        else return Fail(t, "全局变量初值只支持字面量");
      }
    }
    globals[name] = program.global_count++;
    program.global_inits.push_back(init);
    return true;
  }

  bool ParseMethod() {
    Next();  // 方法
    if (Peek().kind != Token::Ident) return Fail(Peek(), "方法名缺失");
    const std::string name = Next().text;
    const std::string key = current_class + "." + name;
    if (methods.count(key)) return Fail(Peek(), "方法重名：" + key);
    if (!EatSym("(")) return Fail(Peek(), "方法「" + name + "」缺 (");
    funcs.push_back(FuncCtx{});
    Cur().scopes.push_back({});
    int params = 0;
    if (!AtSym(")")) {
      while (true) {
        if (Peek().kind != Token::Ident) return Fail(Peek(), "参数名缺失");
        const std::string param = Next().text;
        if (EatSym(":") && !ParseType()) return false;
        Cur().scopes.back()[param] = Cur().next_local++;
        if (++params > kMaxCallArgs)
          return Fail(Peek(), "参数个数超限（上限 " +
                                  std::to_string(kMaxCallArgs) + "）");
        if (!EatSym(",")) break;
      }
    }
    if (!EatSym(")")) return Fail(Peek(), "方法「" + name + "」缺 )");
    if (EatSym(":") && !ParseType()) return false;
    MethodInfo info;
    info.class_name = current_class;
    info.name = name;
    info.entry_pc = Here();
    info.param_count = params;
    methods[key] = static_cast<int>(program.methods.size());
    program.methods.push_back(info);
    Cur().max_local = Cur().next_local;
    if (!ParseStatements()) return false;
    Emit(OpConstInt, 0);
    Emit(OpReturn);
    if (!EatIdent("结束")) return Fail(Peek(), "方法「" + name + "」缺 结束 方法");
    if (!EatIdent("方法")) return Fail(Peek(), "应为 结束 方法");
    program.methods.back().local_count = Cur().max_local;
    funcs.pop_back();
    return true;
  }

  int LookupLocalIn(const FuncCtx& ctx, const std::string& name) const {
    for (auto it = ctx.scopes.rbegin(); it != ctx.scopes.rend(); ++it) {
      const auto found = it->find(name);
      if (found != it->end()) return found->second;
    }
    return -1;
  }
  int LookupLocal(const std::string& name) const {
    return funcs.empty() ? -1 : LookupLocalIn(funcs.back(), name);
  }
  bool IsVariable(const std::string& name) {
    return LookupLocal(name) >= 0 || globals.count(name) ||
           (funcs.size() > 1 && ResolveCapture(funcs.size() - 1, name,
                                              /*create=*/false) >= 0);
  }

  // Ensures funcs[ctx] (a closure) captures `name` from its parent
  // context, recursively making the parent capture it first when the
  // name lives further out. Returns the env index, or -1 when the
  // name is a global / unknown (globals are never captured). With
  // create=false this is a pure probe (no env growth).
  int ResolveCapture(std::size_t ctx, const std::string& name,
                     bool create) {
    FuncCtx& fn = funcs[ctx];
    if (!fn.is_closure) return -1;
    for (std::size_t i = 0; i < fn.captures.size(); ++i)
      if (fn.captures[i].name == name) return static_cast<int>(i);
    if (ctx == 0) return -1;
    const int parent_local = LookupLocalIn(funcs[ctx - 1], name);
    bool from_capture = false;
    int source = parent_local;
    if (parent_local < 0) {
      if (!funcs[ctx - 1].is_closure) return -1;
      source = ResolveCapture(ctx - 1, name, create);
      if (source < 0) return -1;
      from_capture = true;
    }
    if (!create) return static_cast<int>(fn.captures.size());
    if (fn.captures.size() >= kMaxCaptures) return -2;
    fn.captures.push_back(Capture{name, from_capture, source});
    return static_cast<int>(fn.captures.size()) - 1;
  }

  // Emits a load of variable `name` in the current function:
  // local, else capture (created on demand), else global.
  bool EmitLoadVariable(const Token& at, const std::string& name) {
    const int local = LookupLocal(name);
    if (local >= 0) { Emit(OpLoadLocal, local); return true; }
    if (funcs.size() > 1) {
      const int cap = ResolveCapture(funcs.size() - 1, name, true);
      if (cap == -2)
        return Fail(at, "闭包捕获超限（上限 " +
                            std::to_string(kMaxCaptures) + " 个）");
      if (cap >= 0) { Emit(OpLoadCapture, cap); return true; }
    }
    const auto git = globals.find(name);
    if (git != globals.end()) { Emit(OpLoadGlobal, git->second); return true; }
    return Fail(at, "未声明的变量：" + name);
  }
  // Emits a store to variable `name` (value already on stack).
  bool EmitStoreVariable(const Token& at, const std::string& name) {
    const int local = LookupLocal(name);
    if (local >= 0) { Emit(OpStoreLocal, local); return true; }
    if (funcs.size() > 1) {
      const int cap = ResolveCapture(funcs.size() - 1, name, true);
      if (cap == -2)
        return Fail(at, "闭包捕获超限（上限 " +
                            std::to_string(kMaxCaptures) + " 个）");
      if (cap >= 0) { Emit(OpStoreCapture, cap); return true; }
    }
    const auto git = globals.find(name);
    if (git != globals.end()) { Emit(OpStoreGlobal, git->second); return true; }
    return Fail(at, "未声明的变量：" + name);
  }

  bool ParseStatements() {
    while (!AtIdent("结束") && !AtIdent("否则") &&
           Peek().kind != Token::End) {
      if (!ParseStatement()) return false;
    }
    return true;
  }

  bool ParseBlock() {  // scoped statements
    Cur().scopes.push_back({});
    const bool ok = ParseStatements();
    Cur().scopes.pop_back();
    return ok;
  }

  bool ParseStatement() {
    if (EatIdent("变量")) {
      if (Peek().kind != Token::Ident) return Fail(Peek(), "变量名缺失");
      const std::string name = Next().text;
      bool sized_array = false;
      if (EatSym(":")) {
        if (!ParseType()) return false;
        sized_array = AtSym("[");  // 类型[长度] creation (结绳 form)
      }
      const int slot = Cur().next_local++;
      Cur().max_local = std::max(Cur().max_local, Cur().next_local);
      Cur().scopes.back()[name] = slot;
      if (sized_array) {
        Next();  // [
        if (!ParseExpr()) return false;
        if (!EatSym("]")) return Fail(Peek(), "定长数组声明缺 ]");
        if (AtSym("="))
          return Fail(Peek(), "定长数组声明不能再带初值（用 [..] 字面量）");
        Emit(OpArrayNew);
      } else if (EatSym("=")) {
        if (!ParseExpr()) return false;
      } else {
        Emit(OpConstInt, 0);
      }
      Emit(OpStoreLocal, slot);
      return true;
    }
    if (EatIdent("如果")) {
      if (!ParseExpr()) return false;
      const int jump_false = Emit(OpJumpIfFalse, 0);
      if (!ParseBlock()) return false;
      if (EatIdent("否则")) {
        const int jump_end = Emit(OpJump, 0);
        Patch(jump_false, Here());
        if (!ParseBlock()) return false;
        Patch(jump_end, Here());
      } else {
        Patch(jump_false, Here());
      }
      if (!EatIdent("结束")) return Fail(Peek(), "如果 缺 结束 如果");
      if (!EatIdent("如果")) return Fail(Peek(), "应为 结束 如果");
      return true;
    }
    if (EatIdent("循环")) {
      const int loop_start = Here();
      if (!ParseExpr()) return false;
      const int jump_false = Emit(OpJumpIfFalse, 0);
      Cur().loops.push_back({});
      if (!ParseBlock()) return false;
      const LoopCtx ctx = Cur().loops.back();
      Cur().loops.pop_back();
      for (int pc : ctx.continues) Patch(pc, loop_start);
      Emit(OpJump, loop_start);
      Patch(jump_false, Here());
      for (int pc : ctx.breaks) Patch(pc, Here());
      if (!EatIdent("结束")) return Fail(Peek(), "循环 缺 结束 循环");
      if (!EatIdent("循环")) return Fail(Peek(), "应为 结束 循环");
      return true;
    }
    if (AtIdent("跳出") || AtIdent("继续")) {
      const bool is_break = AtIdent("跳出");
      const Token at = Next();
      if (Cur().loops.empty()) return Fail(at, "跳出/继续 不在循环内");
      const int pc = Emit(OpJump, 0);
      (is_break ? Cur().loops.back().breaks : Cur().loops.back().continues)
          .push_back(pc);
      return true;
    }
    if (AtIdent("返回")) {
      const Token kw = Next();
      if (Peek().line == kw.line && !AtIdent("结束") &&
          !AtIdent("否则")) {
        if (!ParseExpr()) return false;
      } else {
        Emit(OpConstInt, 0);
      }
      Emit(OpReturn);
      return true;
    }
    // Assignment: Ident (=|+=|-=) expr  (local / capture / global)
    if (Peek().kind == Token::Ident && Peek(1).kind == Token::Sym &&
        (Peek(1).text == "=" || Peek(1).text == "+=" ||
         Peek(1).text == "-=")) {
      const Token name_tok = Next();
      const std::string op = Next().text;
      if (!IsVariable(name_tok.text))
        return Fail(name_tok, "未声明的变量：" + name_tok.text);
      if (op != "=" && !EmitLoadVariable(name_tok, name_tok.text))
        return false;
      if (!ParseExpr()) return false;
      if (op == "+=") Emit(OpAdd);
      if (op == "-=") Emit(OpSub);
      return EmitStoreVariable(name_tok, name_tok.text);
    }
    // Element assignment: Ident[expr] (=|+=|-=) expr. Token scan
    // first so 表[0] / 表[0](args) expression statements fall through.
    if (Peek().kind == Token::Ident && Peek(1).kind == Token::Sym &&
        Peek(1).text == "[" && IsVariable(Peek().text)) {
      std::size_t scan = pos + 1;
      int depth = 0;
      bool is_assign = false;
      while (scan < toks.size() && toks[scan].kind != Token::End) {
        if (toks[scan].kind == Token::Sym && toks[scan].text == "[")
          ++depth;
        if (toks[scan].kind == Token::Sym && toks[scan].text == "]" &&
            --depth == 0) {
          const Token& after = toks[std::min(scan + 1, toks.size() - 1)];
          is_assign = after.kind == Token::Sym &&
                      (after.text == "=" || after.text == "+=" ||
                       after.text == "-=");
          break;
        }
        ++scan;
      }
      if (is_assign) {
        const Token name_tok = Next();
        Next();  // [
        if (!EmitLoadVariable(name_tok, name_tok.text)) return false;
        if (!ParseExpr()) return false;
        if (!EatSym("]")) return Fail(Peek(), "数组下标缺 ]");
        const std::string op = Next().text;
        if (!ParseExpr()) return false;
        Emit(OpStoreElem, 0,
             static_cast<std::uint8_t>(op == "=" ? 0 : op == "+=" ? 1 : 2));
        return true;
      }
    }
    if (!ParseExpr()) return false;
    Emit(OpPop);
    return true;
  }

  bool ParseExpr() { return ParseOr(); }
  bool ParseOr() {
    if (!ParseAnd()) return false;
    while (EatIdent("或者")) {
      if (!ParseAnd()) return false;
      Emit(OpOr);
    }
    return true;
  }
  bool ParseAnd() {
    if (!ParseEquality()) return false;
    while (EatIdent("并且")) {
      if (!ParseEquality()) return false;
      Emit(OpAnd);
    }
    return true;
  }
  bool ParseEquality() {
    if (!ParseComparison()) return false;
    while (AtSym("==") || AtSym("!=")) {
      const bool eq = AtSym("==");
      Next();
      if (!ParseComparison()) return false;
      Emit(eq ? OpEq : OpNe);
    }
    return true;
  }
  bool ParseComparison() {
    if (!ParseAdd()) return false;
    while (AtSym("<") || AtSym("<=") || AtSym(">") || AtSym(">=")) {
      const std::string op = Next().text;
      if (!ParseAdd()) return false;
      Emit(op == "<" ? OpLt : op == "<=" ? OpLe : op == ">" ? OpGt : OpGe);
    }
    return true;
  }
  bool ParseAdd() {
    if (!ParseMul()) return false;
    while (AtSym("+") || AtSym("-")) {
      const bool add = AtSym("+");
      Next();
      if (!ParseMul()) return false;
      Emit(add ? OpAdd : OpSub);
    }
    return true;
  }
  bool ParseMul() {
    if (!ParseUnary()) return false;
    while (AtSym("*") || AtSym("/") || AtSym("%")) {
      const std::string op = Next().text;
      if (!ParseUnary()) return false;
      Emit(op == "*" ? OpMul : op == "/" ? OpDiv : OpMod);
    }
    return true;
  }
  bool ParseUnary() {
    if (EatIdent("非")) {
      if (!ParseUnary()) return false;
      Emit(OpNot);
      return true;
    }
    if (EatSym("-")) {
      if (!ParseUnary()) return false;
      Emit(OpNeg);
      return true;
    }
    return ParsePrimary();
  }

  bool ParseArgs(int* nargs) {
    *nargs = 0;
    if (!EatSym("(")) return Fail(Peek(), "调用缺 (");
    if (!AtSym(")")) {
      while (true) {
        if (!ParseExpr()) return false;
        if (++*nargs > kMaxCallArgs)
          return Fail(Peek(), "调用参数个数超限（上限 " +
                                  std::to_string(kMaxCallArgs) + "）");
        if (!EatSym(",")) break;
      }
    }
    if (!EatSym(")")) return Fail(Peek(), "调用缺 )");
    return true;
  }

  // Postfix chain on a value: [index], (args) closure call,
  // .长度, .添加(v). Anything else dotted stays a named error.
  bool ParsePostfix() {
    while (true) {
      if (AtSym("[")) {
        Next();
        if (!ParseExpr()) return false;
        if (!EatSym("]")) return Fail(Peek(), "数组下标缺 ]");
        Emit(OpLoadElem);
        continue;
      }
      if (AtSym("(")) {
        int nargs = 0;
        if (!ParseArgs(&nargs)) return false;
        Emit(OpCallClosure, 0, static_cast<std::uint8_t>(nargs));
        continue;
      }
      if (AtSym(".") && Peek(1).kind == Token::Ident &&
          (Peek(1).text == "长度" || Peek(1).text == "添加")) {
        Next();  // .
        const std::string member = Next().text;
        if (member == "长度") {
          if (AtSym("("))
            return Fail(Peek(), "长度是属性，不带括号：表.长度");
          Emit(OpArrayLen);
        } else {
          int nargs = 0;
          if (!ParseArgs(&nargs)) return false;
          if (nargs != 1)
            return Fail(Peek(), "添加 只接受一个参数：表.添加(值)");
          Emit(OpArrayPush);
        }
        continue;
      }
      return true;
    }
  }

  // Anonymous 方法 closure literal. Body code is emitted inline
  // behind a jump; captures (resolved while parsing the body) are
  // loaded in the parent and snapshot-copied by OpMakeClosure.
  bool ParseClosureLiteral() {
    const Token kw = Next();  // 方法
    if (!EatSym("("))
      return Fail(Peek(), "匿名方法缺参数表：方法(参数) ... 结束 方法");
    const int jump_over = Emit(OpJump, 0);
    ClosureInfo info;
    info.entry_pc = Here();
    funcs.push_back(FuncCtx{});
    Cur().is_closure = true;
    Cur().scopes.push_back({});
    int params = 0;
    if (!AtSym(")")) {
      while (true) {
        if (Peek().kind != Token::Ident) return Fail(Peek(), "参数名缺失");
        const std::string param = Next().text;
        if (EatSym(":") && !ParseType()) return false;
        Cur().scopes.back()[param] = Cur().next_local++;
        if (++params > kMaxCallArgs)
          return Fail(Peek(), "参数个数超限（上限 " +
                                  std::to_string(kMaxCallArgs) + "）");
        if (!EatSym(",")) break;
      }
    }
    if (!EatSym(")")) return Fail(Peek(), "匿名方法缺 )");
    if (EatSym(":") && !ParseType()) return false;
    info.param_count = params;
    Cur().max_local = Cur().next_local;
    if (!ParseStatements()) return false;
    Emit(OpConstInt, 0);
    Emit(OpReturn);
    if (!EatIdent("结束")) return Fail(Peek(), "匿名方法缺 结束 方法");
    if (!EatIdent("方法")) return Fail(Peek(), "应为 结束 方法");
    info.local_count = Cur().max_local;
    const std::vector<Capture> captures = Cur().captures;
    info.capture_count = static_cast<int>(captures.size());
    funcs.pop_back();
    Patch(jump_over, Here());
    // Snapshot loads in the parent context, in env order.
    for (const Capture& cap : captures) {
      if (cap.from_parent_capture)
        Emit(OpLoadCapture, cap.source_index);
      else
        Emit(OpLoadLocal, cap.source_index);
    }
    const int index = static_cast<int>(program.closures.size());
    program.closures.push_back(info);
    Emit(OpMakeClosure, index,
         static_cast<std::uint8_t>(captures.size()));
    (void)kw;
    return true;
  }

  bool ParsePrimary() {
    const Token t = Peek();
    if (t.kind == Token::Number) {
      Next();
      Emit(OpConstInt, static_cast<std::int32_t>(t.number));
      return ParsePostfix();
    }
    if (t.kind == Token::Str) {
      Next();
      Emit(OpConstText, AddString(t.text));
      return ParsePostfix();
    }
    if (EatSym("(")) {
      if (!ParseExpr()) return false;
      if (!EatSym(")")) return Fail(Peek(), "缺 )");
      return ParsePostfix();
    }
    if (AtSym("[")) {  // array literal [a, b, c]
      Next();
      int count = 0;
      if (!AtSym("]")) {
        while (true) {
          if (!ParseExpr()) return false;
          if (++count > static_cast<int>(kMaxArrayLength))
            return Fail(t, "数组长度超限（上限 " +
                               std::to_string(kMaxArrayLength) + "）");
          if (!EatSym(",")) break;
        }
      }
      if (!EatSym("]")) return Fail(Peek(), "数组字面量缺 ]");
      Emit(OpArrayLiteral, count);
      return ParsePostfix();
    }
    if (t.kind != Token::Ident)
      return Fail(t, "表达式不完整（收到「" + t.text + "」）");
    if (t.text == "真" || t.text == "假") {
      Next();
      Emit(OpConstLogic, 0, t.text == "真" ? 1 : 0);
      return ParsePostfix();
    }
    if (t.text == "方法") {
      if (!ParseClosureLiteral()) return false;
      return ParsePostfix();
    }
    Next();  // identifier
    if (AtSym(".")) {
      // Variable receiver: 表.长度 / 表.添加(v) go through postfix.
      if (IsVariable(t.text) && Peek(1).kind == Token::Ident &&
          (Peek(1).text == "长度" || Peek(1).text == "添加")) {
        if (!EmitLoadVariable(t, t.text)) return false;
        return ParsePostfix();
      }
      Next();  // .
      if (Peek().kind != Token::Ident)
        return Fail(Peek(), "成员名缺失");
      const std::string member = Next().text;
      const std::string dotted = t.text + "." + member;
      if (!AtSym("("))
        return Fail(Peek(), "子集不支持属性访问：" + dotted +
                                "（数组长度写 表.长度）");
      const HostCallInfo* host = FindHostCall(dotted);
      if (!host) {
        // Method of another class in this plugin, or a class defined
        // later in the file: defer, resolved (or rejected naming
        // the whitelist) at end of program.
        int nargs = 0;
        if (!ParseArgs(&nargs)) return false;
        const int pc = Emit(OpCall, 0, static_cast<std::uint8_t>(nargs));
        pending_calls.push_back({pc, dotted, t.line});
        return ParsePostfix();
      }
      int nargs = 0;
      if (!ParseArgs(&nargs)) return false;
      if (nargs < host->min_args || nargs > host->max_args)
        return Fail(t, "宿主调用 " + dotted + " 参数个数应为 " +
                           std::to_string(host->min_args) + ".." +
                           std::to_string(host->max_args));
      Emit(OpHostCall, host->fn_id, static_cast<std::uint8_t>(nargs));
      return ParsePostfix();
    }
    if (AtSym("(") && !IsVariable(t.text)) {
      // Bare call of a non-variable: method of the current class.
      // A variable in call position is a closure call (postfix).
      int nargs = 0;
      if (!ParseArgs(&nargs)) return false;
      const int pc = Emit(OpCall, 0, static_cast<std::uint8_t>(nargs));
      pending_calls.push_back({pc, current_class + "." + t.text, t.line});
      return ParsePostfix();
    }
    if (!EmitLoadVariable(t, t.text)) return false;
    return ParsePostfix();
  }

};

}  // namespace

const char* FaultName(Fault fault) {
  switch (fault) {
    case Fault::None: return "none";
    case Fault::Steps: return "steps";
    case Fault::DivZero: return "div0";
    case Fault::OutOfBounds: return "oob";
    case Fault::Stack: return "stack";
    case Fault::BadPc: return "badpc";
    case Fault::HostCall: return "hostcall";
    case Fault::Deadline: return "deadline";
    case Fault::Type: return "type";
    case Fault::NoEntry: return "noentry";
    case Fault::Index: return "index";
  }
  return "?";
}

std::string Value::Describe() const {
  switch (kind) {
    case Kind::Int: return std::to_string(integer);
    case Kind::Text: return text;
    case Kind::Logic: return logic ? "真" : "假";
    case Kind::Closure: return "<闭包>";
    case Kind::Array: {
      // Bounded, cycle-safe rendering for logs/notifications.
      std::string out = "[";
      if (array) {
        const std::size_t shown = std::min<std::size_t>(array->size(), 16);
        for (std::size_t i = 0; i < shown; ++i) {
          if (i) out += ", ";
          const Value& e = (*array)[i];
          out += e.kind == Kind::Array ? "[...]" : e.Describe();
        }
        if (array->size() > shown)
          out += ", ...共" + std::to_string(array->size()) + "项";
      }
      return out + "]";
    }
  }
  return "";
}

const std::vector<HostCallInfo>& HostCallTable() {
  static const std::vector<HostCallInfo> table = {
      {1, "诊断.上报信息", "tiehuxer.host.diagnostics", 1, 1},
      {2, "诊断.上报警告", "tiehuxer.host.diagnostics", 1, 1},
      {3, "诊断.上报错误", "tiehuxer.host.diagnostics", 1, 1},
      {4, "设置.取文本", "", 1, 1},
      {5, "设置.取整数", "", 1, 1},
      {6, "设置.取逻辑", "", 1, 1},
      {7, "编辑器.取选中文本", "tiehuxer.host.editor", 0, 0},
      {8, "编辑器.取文档文本", "tiehuxer.host.editor", 0, 0},
      {9, "编辑器.替换选中文本", "tiehuxer.host.editor", 1, 1},
      {10, "项目.取名称", "tiehuxer.host.project", 0, 0},
      {11, "项目.取类型", "tiehuxer.host.project", 0, 0},
      {12, "文本.长度", "", 1, 1},
      {13, "文本.转文本", "", 1, 1},
      {14, "宿主.通知", "tiehuxer.host.diagnostics", 1, 1},
      {15, "工作区.读取文本", "tiehuxer.host.workspace", 1, 1},
      {16, "工作区.写入文本", "tiehuxer.host.workspace", 2, 2},
      {17, "文本.查找", "", 2, 2},
      {18, "诊断.上报位置", "tiehuxer.host.diagnostics", 5, 5},
      {19, "诊断.上报链接", "tiehuxer.host.diagnostics", 3, 3},
      {20, "诊断.上报事件", "tiehuxer.host.diagnostics", 3, 3},
      // SDK v3 执行闭环三件套 (2026-12-21): file-tree menu context
      // + host-confirmed delete effect, dynamic completion
      // collection, and the clicked contribution's qualified id
      // (one class serving several menu items dispatches on it).
      {21, "文件树.取目标路径", "tiehuxer.host.workspace", 0, 0},
      {22, "文件树.取目标类型", "tiehuxer.host.workspace", 0, 0},
      {23, "工作区.请求删除", "tiehuxer.host.workspace", 1, 1},
      {24, "补全.取前缀", "tiehuxer.host.complete", 0, 0},
      {25, "补全.添加候选", "tiehuxer.host.complete", 2, 4},
      {26, "宿主.取动作标识", "", 0, 0},
      {27, "补全.取文件路径", "tiehuxer.host.complete", 0, 0},
  };
  return table;
}

const HostCallInfo* FindHostCall(const std::string& dotted_name) {
  for (const HostCallInfo& info : HostCallTable())
    if (dotted_name == info.dotted_name) return &info;
  return nullptr;
}
const HostCallInfo* FindHostCallById(int fn_id) {
  for (const HostCallInfo& info : HostCallTable())
    if (fn_id == info.fn_id) return &info;
  return nullptr;
}

const MethodInfo* Program::FindMethod(const std::string& class_name,
                                      const std::string& name) const {
  for (const MethodInfo& m : methods)
    if (m.class_name == class_name && m.name == name) return &m;
  return nullptr;
}

CompileResult CompileScript(const std::string& source) {
  CompileResult result;
  const LexResult lexed = Lex(source);
  if (!lexed.error.empty()) {
    result.errors.push_back(lexed.error);
    return result;
  }
  Compiler compiler;
  compiler.toks = lexed.tokens;
  if (!compiler.ParseProgram()) {
    result.errors.push_back(compiler.error);
    return result;
  }
  Program program = std::move(compiler.program);
  if (program.code.size() > kMaxInstructions) {
    result.errors.push_back(
        "代码区超限：" + std::to_string(program.code.size()) +
        " 条指令 > 上限 " + std::to_string(kMaxInstructions) +
        " 条（32 KiB），请拆分插件");
    return result;
  }
  const std::size_t global_bytes =
      static_cast<std::size_t>(program.global_count) * 16 +
      program.string_pool.size();
  if (global_bytes > kDataGlobalBytes) {
    result.errors.push_back("数据区超限：全局+字符串 " +
                            std::to_string(global_bytes) + " B > 上限 " +
                            std::to_string(kDataGlobalBytes) + " B");
    return result;
  }
  const std::vector<std::string> problems = VerifyBytecode(program);
  if (!problems.empty()) {
    result.errors = problems;
    return result;
  }
  result.ok = true;
  result.program = std::make_shared<const Program>(std::move(program));
  return result;
}

std::vector<std::string> VerifyBytecode(const Program& program) {
  std::vector<std::string> problems;
  if (program.code.empty()) problems.push_back("代码区为空");
  if (program.code.size() > kMaxInstructions)
    problems.push_back("代码区超限");
  if (static_cast<std::size_t>(program.global_count) * 16 +
          program.string_pool.size() >
      kDataGlobalBytes)
    problems.push_back("数据区（全局+字符串）超限");
  if (static_cast<int>(program.global_inits.size()) != program.global_count)
    problems.push_back("全局初值个数与全局个数不一致");
  for (const MethodInfo& m : program.methods) {
    if (m.entry_pc < 0 ||
        m.entry_pc >= static_cast<int>(program.code.size()))
      problems.push_back("方法 " + m.class_name + "." + m.name +
                         " 入口 PC 越界");
    if (m.local_count < m.param_count)
      problems.push_back("方法 " + m.class_name + "." + m.name +
                         " 局部槽位少于参数");
  }
  for (std::size_t i = 0; i < program.closures.size(); ++i) {
    const ClosureInfo& c = program.closures[i];
    const std::string at = "闭包 " + std::to_string(i) + ": ";
    if (c.entry_pc < 0 ||
        c.entry_pc >= static_cast<int>(program.code.size()))
      problems.push_back(at + "入口 PC 越界");
    if (c.local_count < c.param_count)
      problems.push_back(at + "局部槽位少于参数");
    if (c.param_count < 0 || c.param_count > kMaxCallArgs)
      problems.push_back(at + "参数个数超限");
    if (c.capture_count < 0 ||
        c.capture_count > static_cast<int>(kMaxCaptures))
      problems.push_back(at + "捕获个数超限");
  }
  for (std::size_t pc = 0; pc < program.code.size(); ++pc) {
    const Instr& in = program.code[pc];
    const std::string at = "pc=" + std::to_string(pc) + ": ";
    if (in.op > OpMax) {
      problems.push_back(at + "未知 opcode " + std::to_string(in.op));
      continue;
    }
    switch (in.op) {
      case OpJump:
      case OpJumpIfFalse:
        if (in.imm < 0 ||
            in.imm >= static_cast<std::int32_t>(program.code.size()))
          problems.push_back(at + "跳转目标越界");
        break;
      case OpCall:
        if (in.imm < 0 ||
            in.imm >= static_cast<std::int32_t>(program.methods.size()))
          problems.push_back(at + "调用方法索引越界");
        else if (in.a != program.methods[in.imm].param_count)
          problems.push_back(at + "调用参数个数与方法签名不一致");
        break;
      case OpHostCall: {
        const HostCallInfo* info = FindHostCallById(in.imm);
        if (!info)
          problems.push_back(at + "host_call 编号不在白名单：" +
                             std::to_string(in.imm));
        else if (in.a < info->min_args || in.a > info->max_args)
          problems.push_back(at + "host_call 参数个数不符");
        break;
      }
      case OpConstText: {
        if (in.imm < 0 ||
            static_cast<std::size_t>(in.imm) + 4 >
                program.string_pool.size()) {
          problems.push_back(at + "文本常量偏移越界");
        } else {
          std::uint32_t len = 0;
          std::memcpy(&len, program.string_pool.data() + in.imm, 4);
          if (static_cast<std::size_t>(in.imm) + 4 + len >
              program.string_pool.size())
            problems.push_back(at + "文本常量长度越界");
        }
        break;
      }
      case OpLoadGlobal:
      case OpStoreGlobal:
        if (in.imm < 0 || in.imm >= program.global_count)
          problems.push_back(at + "全局变量索引越界");
        break;
      case OpLoadLocal:
      case OpStoreLocal:
        if (in.imm < 0 || in.imm >= kMaxEvalDepth)
          problems.push_back(at + "局部变量索引越界");
        break;
      case OpMakeClosure:
        if (in.imm < 0 ||
            in.imm >= static_cast<std::int32_t>(program.closures.size()))
          problems.push_back(at + "闭包索引越界");
        else if (in.a != program.closures[in.imm].capture_count)
          problems.push_back(at + "闭包捕获个数与声明不一致");
        break;
      case OpLoadCapture:
      case OpStoreCapture:
        if (in.imm < 0 || in.imm >= static_cast<int>(kMaxCaptures))
          problems.push_back(at + "捕获索引越界");
        break;
      case OpArrayLiteral:
        if (in.imm < 0 ||
            in.imm > static_cast<std::int32_t>(kMaxArrayLength))
          problems.push_back(at + "数组字面量长度超限");
        break;
      case OpStoreElem:
        if (in.a > 2) problems.push_back(at + "元素赋值模式非法");
        break;
      case OpCallClosure:
        if (in.a > kMaxCallArgs)
          problems.push_back(at + "闭包调用参数个数超限");
        break;
      default:
        break;
    }
  }
  return problems;
}

namespace {

// In-sandbox value: text is (offset,length) into the data region;
// array/closure are indices into the invocation's heap object table
// (reference semantics, charged against the data region).
struct SValue {
  Value::Kind kind = Value::Kind::Int;
  std::int64_t integer = 0;
  std::uint32_t str_off = 0;
  std::uint32_t str_len = 0;
  bool logic = false;
  int obj = -1;
  static SValue Int(std::int64_t v) { SValue x; x.integer = v; return x; }
  static SValue Logic(bool v) {
    SValue x; x.kind = Value::Kind::Logic; x.logic = v; return x;
  }
  static SValue Text(std::uint32_t off, std::uint32_t len) {
    SValue x; x.kind = Value::Kind::Text; x.str_off = off; x.str_len = len;
    return x;
  }
  static SValue Array(int id) {
    SValue x; x.kind = Value::Kind::Array; x.obj = id; return x;
  }
  static SValue Closure(int id) {
    SValue x; x.kind = Value::Kind::Closure; x.obj = id; return x;
  }
};

struct HeapObject {
  bool is_closure = false;
  std::vector<SValue> elems;  // array elements
  int closure_index = -1;     // closure: Program::closures index
  std::vector<SValue> env;    // closure: captured snapshot
};

struct Frame {
  int return_pc = -1;
  std::vector<SValue> locals;
  std::size_t stack_base = 0;
  int env_obj = -1;  // running closure's heap object, -1 in methods
};

}  // namespace

InvokeResult InvokeProgram(const Program& program,
                           const std::string& class_name,
                           const std::string& method,
                           const std::vector<Value>& args,
                           const std::vector<std::string>& granted_services,
                           const HostCallHandler& host_call,
                           std::uint64_t step_limit, int deadline_ms,
                           GlobalState* globals) {
  InvokeResult result;
  const MethodInfo* entry = program.FindMethod(class_name, method);
  if (!entry) {
    result.fault = Fault::NoEntry;
    result.message = "入口不存在：" + class_name + "." + method;
    return result;
  }
  if (static_cast<int>(args.size()) != entry->param_count) {
    result.fault = Fault::Type;
    result.message = "入口参数个数不符：" + class_name + "." + method;
    return result;
  }
  step_limit = std::min(step_limit, kMaxStepsPerCallback);
  const auto started = std::chrono::steady_clock::now();

  // Data region: guard | globals (16 B each) | string pool | heap |
  // (frame budget accounted separately against the last 8 KiB).
  std::vector<std::uint8_t> data(kDataBytes, 0);
  const std::size_t globals_off = kDataGuardBytes;
  const std::size_t pool_off =
      globals_off + static_cast<std::size_t>(program.global_count) * 16;
  const std::size_t heap_begin = pool_off + program.string_pool.size();
  const std::size_t heap_limit = kDataGuardBytes + kDataGlobalBytes;
  if (heap_begin > heap_limit) {
    result.fault = Fault::OutOfBounds;
    result.message = "数据区超限（全局+字符串）";
    return result;
  }
  std::memcpy(data.data() + pool_off, program.string_pool.data(),
              program.string_pool.size());
  std::size_t heap_ptr = heap_begin;
  // Heap objects (arrays/closures) share the text heap's budget:
  // 16 B header + 16 B per element/capture, charged on creation and
  // on growth, never refunded within a callback (arena discipline,
  // same as text concatenation).
  std::vector<HeapObject> objects;
  std::size_t object_bytes = 0;
  auto charge = [&](std::size_t bytes) -> bool {
    if (heap_ptr + object_bytes + bytes > heap_limit) return false;
    object_bytes += bytes;
    return true;
  };
  auto heap_alloc = [&](const std::string& text, SValue* out) -> bool {
    if (heap_ptr + object_bytes + text.size() > heap_limit) return false;
    std::memcpy(data.data() + heap_ptr, text.data(), text.size());
    *out = SValue::Text(static_cast<std::uint32_t>(heap_ptr),
                        static_cast<std::uint32_t>(text.size()));
    heap_ptr += text.size();
    return true;
  };
  auto new_object = [&](HeapObject obj, SValue* out) -> bool {
    if (objects.size() >= kMaxHeapObjects) return false;
    const std::size_t slots =
        obj.is_closure ? obj.env.size() : obj.elems.size();
    if (!charge(16 + slots * 16)) return false;
    const bool is_closure = obj.is_closure;
    objects.push_back(std::move(obj));
    const int id = static_cast<int>(objects.size()) - 1;
    *out = is_closure ? SValue::Closure(id) : SValue::Array(id);
    return true;
  };
  auto truthy = [&](const SValue& v) -> bool {
    switch (v.kind) {
      case Value::Kind::Logic: return v.logic;
      case Value::Kind::Int: return v.integer != 0;
      case Value::Kind::Text: return v.str_len != 0;
      case Value::Kind::Array:
        return v.obj >= 0 &&
               v.obj < static_cast<int>(objects.size()) &&
               !objects[v.obj].elems.empty();
      case Value::Kind::Closure: return true;
    }
    return false;
  };
  // Sandbox -> host deep copy. Memoized per conversion batch so
  // aliasing and cycles survive a globals round-trip; the memo is
  // shared across all globals of one write-back.
  using ToHostMemo = std::map<int, Value>;
  std::function<Value(const SValue&, ToHostMemo&)> to_host_memo =
      [&](const SValue& v, ToHostMemo& memo) -> Value {
    switch (v.kind) {
      case Value::Kind::Text:
        return Value::Text(std::string(
            reinterpret_cast<const char*>(data.data() + v.str_off),
            v.str_len));
      case Value::Kind::Logic: return Value::Logic(v.logic);
      case Value::Kind::Array: {
        const auto it = memo.find(v.obj);
        if (it != memo.end()) return it->second;
        Value out = Value::ArrayOf({});
        memo[v.obj] = out;  // placeholder first: cycles resolve
        for (const SValue& e : objects[v.obj].elems)
          out.array->push_back(to_host_memo(e, memo));
        return out;
      }
      case Value::Kind::Closure: {
        const auto it = memo.find(v.obj);
        if (it != memo.end()) return it->second;
        Value out;
        out.kind = Value::Kind::Closure;
        out.closure = std::make_shared<Value::ClosureData>();
        out.closure->closure_index = objects[v.obj].closure_index;
        memo[v.obj] = out;
        for (const SValue& e : objects[v.obj].env)
          out.closure->env.push_back(to_host_memo(e, memo));
        return out;
      }
      default: return Value::Int(v.integer);
    }
  };
  auto to_host = [&](const SValue& v) -> Value {
    ToHostMemo memo;
    return to_host_memo(v, memo);
  };
  // Host -> sandbox. Memoized on the shared_ptr identity so two
  // globals aliasing one array (or a cycle) re-enter as one object.
  using FromHostMemo = std::map<const void*, SValue>;
  std::function<bool(const Value&, SValue*, FromHostMemo&)> from_host_memo =
      [&](const Value& v, SValue* out, FromHostMemo& memo) -> bool {
    switch (v.kind) {
      case Value::Kind::Text: return heap_alloc(v.text, out);
      case Value::Kind::Logic: *out = SValue::Logic(v.logic); return true;
      case Value::Kind::Array: {
        if (!v.array) { *out = SValue::Int(0); return true; }
        const auto it = memo.find(v.array.get());
        if (it != memo.end()) { *out = it->second; return true; }
        if (v.array->size() > kMaxArrayLength) return false;
        HeapObject obj;
        obj.elems.assign(v.array->size(), SValue::Int(0));
        if (!new_object(std::move(obj), out)) return false;
        memo[v.array.get()] = *out;
        for (std::size_t i = 0; i < v.array->size(); ++i) {
          SValue elem;
          if (!from_host_memo((*v.array)[i], &elem, memo)) return false;
          objects[out->obj].elems[i] = elem;
        }
        return true;
      }
      case Value::Kind::Closure: {
        if (!v.closure || v.closure->closure_index < 0 ||
            v.closure->closure_index >=
                static_cast<int>(program.closures.size()) ||
            v.closure->env.size() !=
                static_cast<std::size_t>(
                    program.closures[v.closure->closure_index]
                        .capture_count))
          return false;  // foreign-version closure: refuse, named by caller
        const auto it = memo.find(v.closure.get());
        if (it != memo.end()) { *out = it->second; return true; }
        HeapObject obj;
        obj.is_closure = true;
        obj.closure_index = v.closure->closure_index;
        obj.env.assign(v.closure->env.size(), SValue::Int(0));
        if (!new_object(std::move(obj), out)) return false;
        memo[v.closure.get()] = *out;
        for (std::size_t i = 0; i < v.closure->env.size(); ++i) {
          SValue elem;
          if (!from_host_memo(v.closure->env[i], &elem, memo))
            return false;
          objects[out->obj].env[i] = elem;
        }
        return true;
      }
      default: *out = SValue::Int(v.integer); return true;
    }
  };
  FromHostMemo globals_memo;
  auto from_host = [&](const Value& v, SValue* out) -> bool {
    FromHostMemo memo;
    return from_host_memo(v, out, memo);
  };
  // Globals: literal inits, overlaid with persisted state.
  std::vector<SValue> global_values(program.global_count);
  for (int i = 0; i < program.global_count; ++i) {
    const Value& init =
        (globals && i < static_cast<int>(globals->values.size()))
            ? globals->values[i]
            : program.global_inits[i];
    if (!from_host_memo(init, &global_values[i], globals_memo)) {
      result.fault = Fault::OutOfBounds;
      result.message = "全局变量初值超出数据区";
      return result;
    }
  }
  auto write_back_globals = [&]() {
    if (!globals) return;
    globals->values.clear();
    ToHostMemo memo;
    for (const SValue& v : global_values)
      globals->values.push_back(to_host_memo(v, memo));
  };

  std::vector<SValue> stack;
  std::vector<Frame> frames;
  auto frame_value_budget = [&]() -> std::size_t {
    std::size_t total = stack.size();
    for (const Frame& f : frames) total += f.locals.size();
    return total;
  };
  constexpr std::size_t kFrameValueCap = kDataFrameBytes / 16;  // 512

  Frame first;
  first.locals.assign(std::max(entry->local_count, entry->param_count),
                      SValue::Int(0));
  for (int i = 0; i < entry->param_count; ++i) {
    if (!from_host(args[i], &first.locals[i])) {
      result.fault = Fault::OutOfBounds;
      result.message = "入口参数超出数据区";
      return result;
    }
  }
  frames.push_back(std::move(first));
  int pc = entry->entry_pc;

  auto fail = [&](Fault fault, const std::string& message) {
    result.fault = fault;
    result.message = message;
    write_back_globals();
    return result;
  };

  while (true) {
    if (pc < 0 || pc >= static_cast<int>(program.code.size()))
      return fail(Fault::BadPc, "PC 越界：" + std::to_string(pc));
    if (++result.steps > step_limit)
      return fail(Fault::Steps,
                  "步数上限 " + std::to_string(step_limit) +
                      " 已耗尽（疑似死循环），回调已终止");
    if ((result.steps & 0xFFF) == 0 && deadline_ms > 0) {
      const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - started)
                               .count();
      if (elapsed > deadline_ms)
        return fail(Fault::Deadline,
                    "回调超过 deadline " + std::to_string(deadline_ms) + "ms");
    }
    const Instr in = program.code[pc++];
    auto pop = [&]() -> SValue {
      SValue v = stack.back();
      stack.pop_back();
      return v;
    };
    auto push = [&](const SValue& v) -> bool {
      if (stack.size() >= kMaxEvalDepth ||
          frame_value_budget() >= kFrameValueCap)
        return false;
      stack.push_back(v);
      return true;
    };
    switch (in.op) {
      case OpNop: break;
      case OpConstInt:
        if (!push(SValue::Int(in.imm))) goto stack_fault;
        break;
      case OpConstLogic:
        if (!push(SValue::Logic(in.a != 0))) goto stack_fault;
        break;
      case OpConstText: {
        std::uint32_t len = 0;
        if (in.imm < 0 ||
            pool_off + static_cast<std::size_t>(in.imm) + 4 > heap_begin)
          return fail(Fault::OutOfBounds, "文本常量偏移越界");
        std::memcpy(&len, data.data() + pool_off + in.imm, 4);
        if (pool_off + static_cast<std::size_t>(in.imm) + 4 + len >
            heap_begin)
          return fail(Fault::OutOfBounds, "文本常量长度越界");
        if (!push(SValue::Text(
                static_cast<std::uint32_t>(pool_off + in.imm + 4), len)))
          goto stack_fault;
        break;
      }
      case OpLoadLocal: {
        Frame& f = frames.back();
        if (in.imm < 0 || in.imm >= static_cast<int>(f.locals.size()))
          return fail(Fault::OutOfBounds, "局部变量索引越界");
        if (!push(f.locals[in.imm])) goto stack_fault;
        break;
      }
      case OpStoreLocal: {
        Frame& f = frames.back();
        if (in.imm < 0 || in.imm >= static_cast<int>(f.locals.size()))
          return fail(Fault::OutOfBounds, "局部变量索引越界");
        if (stack.empty()) goto stack_fault;
        f.locals[in.imm] = pop();
        break;
      }
      case OpLoadGlobal:
        if (in.imm < 0 || in.imm >= program.global_count)
          return fail(Fault::OutOfBounds, "全局变量索引越界");
        if (!push(global_values[in.imm])) goto stack_fault;
        break;
      case OpStoreGlobal:
        if (in.imm < 0 || in.imm >= program.global_count)
          return fail(Fault::OutOfBounds, "全局变量索引越界");
        if (stack.empty()) goto stack_fault;
        global_values[in.imm] = pop();
        break;
      case OpPop:
        if (stack.empty()) goto stack_fault;
        pop();
        break;
      case OpAdd: case OpSub: case OpMul: case OpDiv: case OpMod: {
        if (stack.size() < 2) goto stack_fault;
        const SValue b = pop();
        const SValue a = pop();
        if (in.op == OpAdd && a.kind == Value::Kind::Text &&
            b.kind == Value::Kind::Text) {
          std::string joined(
              reinterpret_cast<const char*>(data.data() + a.str_off),
              a.str_len);
          joined.append(
              reinterpret_cast<const char*>(data.data() + b.str_off),
              b.str_len);
          SValue out;
          if (!heap_alloc(joined, &out))
            return fail(Fault::OutOfBounds, "文本拼接超出数据区");
          if (!push(out)) goto stack_fault;
          break;
        }
        if (a.kind != Value::Kind::Int || b.kind != Value::Kind::Int)
          return fail(Fault::Type, "算术运算需要整数（文本拼接用 +，"
                                   "整数转文本用 文本.转文本）");
        std::int64_t v = 0;
        switch (in.op) {
          case OpAdd: v = static_cast<std::int64_t>(
              static_cast<std::uint64_t>(a.integer) +
              static_cast<std::uint64_t>(b.integer)); break;
          case OpSub: v = static_cast<std::int64_t>(
              static_cast<std::uint64_t>(a.integer) -
              static_cast<std::uint64_t>(b.integer)); break;
          case OpMul: v = static_cast<std::int64_t>(
              static_cast<std::uint64_t>(a.integer) *
              static_cast<std::uint64_t>(b.integer)); break;
          case OpDiv:
            if (b.integer == 0) return fail(Fault::DivZero, "除以零");
            v = (a.integer == INT64_MIN && b.integer == -1)
                    ? INT64_MIN : a.integer / b.integer;
            break;
          default:
            if (b.integer == 0) return fail(Fault::DivZero, "除以零（取余）");
            v = (a.integer == INT64_MIN && b.integer == -1)
                    ? 0 : a.integer % b.integer;
            break;
        }
        if (!push(SValue::Int(v))) goto stack_fault;
        break;
      }
      case OpEq: case OpNe: case OpLt: case OpLe: case OpGt: case OpGe: {
        if (stack.size() < 2) goto stack_fault;
        const SValue b = pop();
        const SValue a = pop();
        bool v = false;
        if ((a.kind == Value::Kind::Array ||
             a.kind == Value::Kind::Closure) ||
            (b.kind == Value::Kind::Array ||
             b.kind == Value::Kind::Closure)) {
          // Identity equality only; ordering is a named type fault.
          if (in.op != OpEq && in.op != OpNe)
            return fail(Fault::Type, "数组/闭包不支持大小比较");
          const bool same = a.kind == b.kind && a.obj == b.obj;
          v = in.op == OpEq ? same : !same;
        } else if (a.kind == Value::Kind::Text &&
                   b.kind == Value::Kind::Text) {
          const std::string sa(
              reinterpret_cast<const char*>(data.data() + a.str_off),
              a.str_len);
          const std::string sb(
              reinterpret_cast<const char*>(data.data() + b.str_off),
              b.str_len);
          v = in.op == OpEq ? sa == sb : in.op == OpNe ? sa != sb
              : in.op == OpLt ? sa < sb : in.op == OpLe ? sa <= sb
              : in.op == OpGt ? sa > sb : sa >= sb;
        } else if (a.kind == b.kind) {
          const std::int64_t av = a.kind == Value::Kind::Logic
                                      ? (a.logic ? 1 : 0) : a.integer;
          const std::int64_t bv = b.kind == Value::Kind::Logic
                                      ? (b.logic ? 1 : 0) : b.integer;
          v = in.op == OpEq ? av == bv : in.op == OpNe ? av != bv
              : in.op == OpLt ? av < bv : in.op == OpLe ? av <= bv
              : in.op == OpGt ? av > bv : av >= bv;
        } else {
          v = in.op == OpNe;  // different kinds: only != holds
        }
        if (!push(SValue::Logic(v))) goto stack_fault;
        break;
      }
      case OpAnd: case OpOr: {
        if (stack.size() < 2) goto stack_fault;
        const SValue b = pop();
        const SValue a = pop();
        if (!push(SValue::Logic(in.op == OpAnd
                                    ? (truthy(a) && truthy(b))
                                    : (truthy(a) || truthy(b)))))
          goto stack_fault;
        break;
      }
      case OpNot:
        if (stack.empty()) goto stack_fault;
        if (!push(SValue::Logic(!truthy(pop())))) goto stack_fault;
        break;
      case OpNeg: {
        if (stack.empty()) goto stack_fault;
        const SValue a = pop();
        if (a.kind != Value::Kind::Int)
          return fail(Fault::Type, "取负需要整数");
        if (!push(SValue::Int(static_cast<std::int64_t>(
                0 - static_cast<std::uint64_t>(a.integer)))))
          goto stack_fault;
        break;
      }
      case OpJump:
        pc = in.imm;
        break;
      case OpJumpIfFalse:
        if (stack.empty()) goto stack_fault;
        if (!truthy(pop())) pc = in.imm;
        break;
      case OpCall: {
        if (in.imm < 0 ||
            in.imm >= static_cast<int>(program.methods.size()))
          return fail(Fault::BadPc, "调用方法索引越界");
        if (static_cast<int>(frames.size()) >= kMaxCallDepth)
          return fail(Fault::Stack,
                      "调用深度上限 " + std::to_string(kMaxCallDepth));
        const MethodInfo& callee = program.methods[in.imm];
        if (static_cast<int>(stack.size()) < in.a) goto stack_fault;
        Frame frame;
        frame.return_pc = pc;
        frame.stack_base = stack.size() - in.a;
        frame.locals.assign(
            std::max(callee.local_count, callee.param_count),
            SValue::Int(0));
        for (int i = in.a - 1; i >= 0; --i) frame.locals[i] = pop();
        if (frame_value_budget() + frame.locals.size() > kFrameValueCap)
          return fail(Fault::Stack, "帧区（8 KiB）预算耗尽");
        frames.push_back(std::move(frame));
        pc = callee.entry_pc;
        break;
      }
      case OpHostCall: {
        const HostCallInfo* info = FindHostCallById(in.imm);
        if (!info)
          return fail(Fault::HostCall,
                      "伪造的 host_call 编号：" + std::to_string(in.imm));
        if (in.a < info->min_args || in.a > info->max_args)
          return fail(Fault::HostCall,
                      std::string("host_call 参数个数不符：") +
                          info->dotted_name);
        if (info->service[0] != '\0' &&
            std::find(granted_services.begin(), granted_services.end(),
                      info->service) == granted_services.end())
          return fail(Fault::HostCall,
                      std::string("宿主调用未授权：") + info->dotted_name +
                          " 需要服务 " + info->service);
        if (static_cast<int>(stack.size()) < in.a) goto stack_fault;
        std::vector<Value> call_args(in.a);
        for (int i = in.a - 1; i >= 0; --i) {
          const SValue arg = pop();
          if (arg.kind == Value::Kind::Array ||
              arg.kind == Value::Kind::Closure)
            return fail(Fault::Type,
                        std::string("数组/闭包不能传给宿主调用：") +
                            info->dotted_name);
          call_args[i] = to_host(arg);
        }
        Value host_result = Value::Int(0);
        // Pure text helpers run inside the sandbox boundary.
        if (in.imm == 12) {  // 文本.长度 (Unicode code points)
          const std::string& s = call_args[0].text;
          std::int64_t count = 0;
          for (unsigned char ch : s)
            if ((ch & 0xC0) != 0x80) ++count;
          host_result = Value::Int(count);
        } else if (in.imm == 13) {  // 文本.转文本
          host_result = Value::Text(call_args[0].Describe());
        } else if (in.imm == 17) {  // 文本.查找 (byte index or -1)
          const std::size_t at =
              call_args[0].text.find(call_args[1].text);
          host_result = Value::Int(
              at == std::string::npos ? -1
                                      : static_cast<std::int64_t>(at));
        } else {
          if (!host_call)
            return fail(Fault::HostCall,
                        std::string("宿主未提供调用处理：") +
                            info->dotted_name);
          std::string error;
          if (!host_call(in.imm, call_args, &host_result, &error))
            return fail(Fault::HostCall,
                        std::string(info->dotted_name) + "：" + error);
        }
        SValue out;
        if (!from_host(host_result, &out))
          return fail(Fault::OutOfBounds, "宿主返回值超出数据区");
        if (!push(out)) goto stack_fault;
        break;
      }
      case OpReturn: {
        const SValue value = stack.empty() ? SValue::Int(0) : pop();
        const Frame done = frames.back();
        frames.pop_back();
        stack.resize(done.stack_base);
        if (frames.empty()) {
          result.ok = true;
          result.value = to_host(value);
          write_back_globals();
          return result;
        }
        pc = done.return_pc;
        if (!push(value)) goto stack_fault;
        break;
      }
      case OpArrayNew: {
        if (stack.empty()) goto stack_fault;
        const SValue len = pop();
        if (len.kind != Value::Kind::Int)
          return fail(Fault::Type, "数组长度需要整数");
        if (len.integer < 0 ||
            len.integer > static_cast<std::int64_t>(kMaxArrayLength))
          return fail(Fault::OutOfBounds,
                      "数组长度超限：" + std::to_string(len.integer) +
                          "（上限 " + std::to_string(kMaxArrayLength) +
                          "）");
        HeapObject obj;
        obj.elems.assign(static_cast<std::size_t>(len.integer),
                         SValue::Int(0));
        SValue out;
        if (!new_object(std::move(obj), &out))
          return fail(Fault::OutOfBounds, "数组超出数据区预算");
        if (!push(out)) goto stack_fault;
        break;
      }
      case OpArrayLiteral: {
        if (in.imm < 0 ||
            in.imm > static_cast<std::int32_t>(kMaxArrayLength))
          return fail(Fault::OutOfBounds, "数组字面量长度超限");
        if (static_cast<int>(stack.size()) < in.imm) goto stack_fault;
        HeapObject obj;
        obj.elems.resize(static_cast<std::size_t>(in.imm));
        for (int i = in.imm - 1; i >= 0; --i) obj.elems[i] = pop();
        SValue out;
        if (!new_object(std::move(obj), &out))
          return fail(Fault::OutOfBounds, "数组超出数据区预算");
        if (!push(out)) goto stack_fault;
        break;
      }
      case OpLoadElem: {
        if (stack.size() < 2) goto stack_fault;
        const SValue idx = pop();
        const SValue arr = pop();
        if (arr.kind != Value::Kind::Array)
          return fail(Fault::Type, "下标访问需要数组");
        if (idx.kind != Value::Kind::Int)
          return fail(Fault::Type, "数组下标需要整数");
        const auto& elems = objects[arr.obj].elems;
        if (idx.integer < 0 ||
            idx.integer >= static_cast<std::int64_t>(elems.size()))
          return fail(Fault::Index,
                      "数组下标越界：" + std::to_string(idx.integer) +
                          "（长度 " + std::to_string(elems.size()) + "）");
        if (!push(elems[static_cast<std::size_t>(idx.integer)]))
          goto stack_fault;
        break;
      }
      case OpStoreElem: {
        if (stack.size() < 3) goto stack_fault;
        const SValue value = pop();
        const SValue idx = pop();
        const SValue arr = pop();
        if (arr.kind != Value::Kind::Array)
          return fail(Fault::Type, "下标赋值需要数组");
        if (idx.kind != Value::Kind::Int)
          return fail(Fault::Type, "数组下标需要整数");
        auto& elems = objects[arr.obj].elems;
        if (idx.integer < 0 ||
            idx.integer >= static_cast<std::int64_t>(elems.size()))
          return fail(Fault::Index,
                      "数组下标越界：" + std::to_string(idx.integer) +
                          "（长度 " + std::to_string(elems.size()) + "）");
        SValue& slot = elems[static_cast<std::size_t>(idx.integer)];
        if (in.a == 0) {
          slot = value;
        } else {
          // += / -= reuse OpAdd/OpSub semantics via a mini-eval:
          // text concat for +=, integers otherwise.
          if (in.a == 1 && slot.kind == Value::Kind::Text &&
              value.kind == Value::Kind::Text) {
            std::string joined(
                reinterpret_cast<const char*>(data.data() + slot.str_off),
                slot.str_len);
            joined.append(
                reinterpret_cast<const char*>(data.data() + value.str_off),
                value.str_len);
            SValue out;
            if (!heap_alloc(joined, &out))
              return fail(Fault::OutOfBounds, "文本拼接超出数据区");
            slot = out;
          } else if (slot.kind == Value::Kind::Int &&
                     value.kind == Value::Kind::Int) {
            slot = SValue::Int(static_cast<std::int64_t>(
                in.a == 1
                    ? static_cast<std::uint64_t>(slot.integer) +
                          static_cast<std::uint64_t>(value.integer)
                    : static_cast<std::uint64_t>(slot.integer) -
                          static_cast<std::uint64_t>(value.integer)));
          } else {
            return fail(Fault::Type, "元素 +=/-= 需要整数（文本 += 拼接）");
          }
        }
        break;
      }
      case OpArrayLen: {
        if (stack.empty()) goto stack_fault;
        const SValue v = pop();
        if (v.kind == Value::Kind::Array) {
          if (!push(SValue::Int(static_cast<std::int64_t>(
                  objects[v.obj].elems.size()))))
            goto stack_fault;
        } else if (v.kind == Value::Kind::Text) {
          std::int64_t count = 0;
          for (std::uint32_t i = 0; i < v.str_len; ++i)
            if ((data[v.str_off + i] & 0xC0) != 0x80) ++count;
          if (!push(SValue::Int(count))) goto stack_fault;
        } else {
          return fail(Fault::Type, "长度 只适用于数组/文本");
        }
        break;
      }
      case OpArrayPush: {
        if (stack.size() < 2) goto stack_fault;
        const SValue value = pop();
        const SValue arr = pop();
        if (arr.kind != Value::Kind::Array)
          return fail(Fault::Type, "添加 只适用于数组");
        auto& elems = objects[arr.obj].elems;
        if (elems.size() >= kMaxArrayLength)
          return fail(Fault::OutOfBounds,
                      "数组长度超限（上限 " +
                          std::to_string(kMaxArrayLength) + "）");
        if (!charge(16))
          return fail(Fault::OutOfBounds, "数组超出数据区预算");
        elems.push_back(value);
        if (!push(SValue::Int(static_cast<std::int64_t>(elems.size()))))
          goto stack_fault;
        break;
      }
      case OpMakeClosure: {
        if (in.imm < 0 ||
            in.imm >= static_cast<int>(program.closures.size()))
          return fail(Fault::BadPc, "闭包索引越界");
        const ClosureInfo& info = program.closures[in.imm];
        if (in.a != info.capture_count)
          return fail(Fault::BadPc, "闭包捕获个数与声明不一致");
        if (static_cast<int>(stack.size()) < in.a) goto stack_fault;
        HeapObject obj;
        obj.is_closure = true;
        obj.closure_index = in.imm;
        obj.env.resize(in.a);
        for (int i = in.a - 1; i >= 0; --i) obj.env[i] = pop();
        SValue out;
        if (!new_object(std::move(obj), &out))
          return fail(Fault::OutOfBounds, "闭包超出数据区预算");
        if (!push(out)) goto stack_fault;
        break;
      }
      case OpLoadCapture: {
        const Frame& f = frames.back();
        if (f.env_obj < 0 ||
            in.imm < 0 ||
            in.imm >= static_cast<int>(objects[f.env_obj].env.size()))
          return fail(Fault::OutOfBounds, "捕获索引越界");
        if (!push(objects[f.env_obj].env[in.imm])) goto stack_fault;
        break;
      }
      case OpStoreCapture: {
        const Frame& f = frames.back();
        if (f.env_obj < 0 ||
            in.imm < 0 ||
            in.imm >= static_cast<int>(objects[f.env_obj].env.size()))
          return fail(Fault::OutOfBounds, "捕获索引越界");
        if (stack.empty()) goto stack_fault;
        objects[f.env_obj].env[in.imm] = pop();
        break;
      }
      case OpCallClosure: {
        if (static_cast<int>(stack.size()) < in.a + 1) goto stack_fault;
        if (static_cast<int>(frames.size()) >= kMaxCallDepth)
          return fail(Fault::Stack,
                      "调用深度上限 " + std::to_string(kMaxCallDepth));
        const SValue callee = stack[stack.size() - in.a - 1];
        if (callee.kind != Value::Kind::Closure)
          return fail(Fault::Type, "调用的值不是闭包");
        const HeapObject& obj = objects[callee.obj];
        const ClosureInfo& info = program.closures[obj.closure_index];
        if (in.a != info.param_count)
          return fail(Fault::Type,
                      "闭包参数个数不符：应为 " +
                          std::to_string(info.param_count) + "，实得 " +
                          std::to_string(in.a));
        Frame frame;
        frame.return_pc = pc;
        frame.stack_base = stack.size() - in.a - 1;
        frame.env_obj = callee.obj;
        frame.locals.assign(
            std::max(info.local_count, info.param_count),
            SValue::Int(0));
        for (int i = in.a - 1; i >= 0; --i) frame.locals[i] = pop();
        pop();  // the closure value itself
        if (frame_value_budget() + frame.locals.size() > kFrameValueCap)
          return fail(Fault::Stack, "帧区（8 KiB）预算耗尽");
        frames.push_back(std::move(frame));
        pc = info.entry_pc;
        break;
      }
      default:
        return fail(Fault::BadPc,
                    "未知 opcode：" + std::to_string(in.op));
    }
    continue;
  stack_fault:
    return fail(Fault::Stack, "求值/帧栈预算耗尽（8 KiB 帧区）");
  }
}

std::shared_ptr<ScriptRuntime::Slot> ScriptRuntime::FindSlot(
    const std::string& plugin_id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& slot : slots_)
    if (slot->plugin_id == plugin_id) return slot;
  return nullptr;
}

CompileResult ScriptRuntime::LoadOrReplace(
    const std::string& plugin_id, const std::string& source,
    const std::vector<std::string>& granted_services) {
  // Shadow compile first: a compile error never touches the slot.
  CompileResult compiled = CompileScript(source);
  if (!compiled.ok) return compiled;
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& slot : slots_) {
    if (slot->plugin_id == plugin_id) {
      // Atomic swap: running callbacks hold the old shared_ptr and
      // the old globals; the next call enters the new version with
      // fresh data (DESIGN §6.3).
      std::atomic_store(&slot->active, compiled.program);
      slot->globals = std::make_shared<GlobalState>();
      slot->granted_services = granted_services;
      return compiled;
    }
  }
  if (slots_.size() >= kMaxSlots) {
    CompileResult full;
    full.errors.push_back("脚本槽位已满（上限 " +
                          std::to_string(kMaxSlots) + "）");
    return full;
  }
  auto slot = std::make_shared<Slot>();
  slot->plugin_id = plugin_id;
  slot->active = compiled.program;
  slot->globals = std::make_shared<GlobalState>();
  slot->granted_services = granted_services;
  slots_.push_back(std::move(slot));
  return compiled;
}

bool ScriptRuntime::Unload(const std::string& plugin_id) {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = std::remove_if(
      slots_.begin(), slots_.end(),
      [&](const std::shared_ptr<Slot>& s) { return s->plugin_id == plugin_id; });
  if (it == slots_.end()) return false;
  slots_.erase(it, slots_.end());
  return true;
}

bool ScriptRuntime::HasSlot(const std::string& plugin_id) const {
  return FindSlot(plugin_id) != nullptr;
}
std::size_t ScriptRuntime::slot_count() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return slots_.size();
}
std::shared_ptr<const Program> ScriptRuntime::Snapshot(
    const std::string& plugin_id) const {
  const auto slot = FindSlot(plugin_id);
  return slot ? std::atomic_load(&slot->active) : nullptr;
}

InvokeResult ScriptRuntime::Invoke(
    const std::string& plugin_id, const std::string& class_name,
    const std::string& method, const std::vector<Value>& args,
    const HostCallHandler& host_call, std::uint64_t step_limit,
    int deadline_ms) const {
  const auto slot = FindSlot(plugin_id);
  if (!slot) {
    InvokeResult result;
    result.fault = Fault::NoEntry;
    result.message = "脚本插件未加载：" + plugin_id;
    return result;
  }
  // Capture the active version + its globals: a hot swap during this
  // callback does not disturb it.
  std::shared_ptr<const Program> program;
  std::shared_ptr<GlobalState> globals;
  std::vector<std::string> granted;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    program = std::atomic_load(&slot->active);
    globals = slot->globals;
    granted = slot->granted_services;
  }
  return InvokeProgram(*program, class_name, method, args, granted,
                       host_call, step_limit, deadline_ms, globals.get());
}

}  // namespace tiehuxer::core::plugin::script
