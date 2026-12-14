#include <algorithm>
#include <sstream>

#include "../backend/target_blocks.hpp"
namespace pl0::backend::target {
namespace {
struct LLVM {
  std::ostream& out;
  int seq = 0;
  std::vector<std::string> stack;
  std::string value(const std::string& expr) {
    auto x = "%v" + std::to_string(seq++);
    out << "  " << x << " = " << expr << '\n';
    return x;
  }
  std::string pop() {
    require(!stack.empty(), "LLVM 基本块操作数缺失");
    auto x = stack.back();
    stack.pop_back();
    return x;
  }
  void op(const Op& o, const Module& m) {
    const auto& n = o.name;
    int a = o.arg;
    if (n == "i32.const") {
      stack.push_back(std::to_string(a));
      return;
    }
    if (n == "local.get" || n == "global.get" || n == "local.set" || n == "global.set") {
      std::string addr =
          n[0] == 'g' ? std::string("@") + globals.at(a) : "%slot" + std::to_string(a);
      if (n.ends_with("get"))
        stack.push_back(value("load i32, ptr " + addr));
      else
        out << "  store i32 " << pop() << ", ptr " << addr << '\n';
      return;
    }
    if (n == "call") {
      const char* names[] = {"rt_read", "rt_write", "rt_fail", "check", "getword", "putword"};
      int counts[] = {1, 1, 2, 3, 2, 3};
      std::string name = a < FIRST_FN ? names[a] : "p" + std::to_string(a - FIRST_FN);
      int count = a < FIRST_FN ? counts[a] : m.funcs.at(a - FIRST_FN).params();
      std::vector<std::string> args(count);
      for (int i = count; i > 0; --i) args[i - 1] = pop();
      bool result = a == READ || a == LOAD;
      std::string expr = std::string("call ") + (result ? "i32" : "void") + " @" + name + "(";
      for (int i = 0; i < count; ++i) expr += (i ? ", i32 " : "i32 ") + args[i];
      expr += ")";
      if (result)
        stack.push_back(value(expr));
      else
        out << "  " << expr << '\n';
      return;
    }
    if (n == "select") {
      auto cond = pop(), b = pop(), aValue = pop();
      cond = value("icmp ne i32 " + cond + ", 0");
      stack.push_back(value("select i1 " + cond + ", i32 " + aValue + ", i32 " + b));
      return;
    }
    if (n == "i32.eqz") {
      auto x = value("icmp eq i32 " + pop() + ", 0");
      stack.push_back(value("zext i1 " + x + " to i32"));
      return;
    }
    static const std::map<std::string, std::string> ops = {
        {"add", "add"},       {"sub", "sub"},       {"mul", "mul"},       {"div_s", "sdiv"},
        {"rem_s", "srem"},    {"and", "and"},       {"or", "or"},         {"eq", "icmp eq"},
        {"ne", "icmp ne"},    {"lt_s", "icmp slt"}, {"gt_s", "icmp sgt"}, {"gt_u", "icmp ugt"},
        {"le_s", "icmp sle"}, {"ge_s", "icmp sge"}};
    std::string name = ops.at(n.substr(4)), b = pop(), aValue = pop();
    auto result = value(name + " i32 " + aValue + ", " + b);
    if (name.starts_with("icmp")) result = value("zext i1 " + result + " to i32");
    stack.push_back(result);
  }
  void emit(const Module& m) {
    out << "; PL/0 -> LLVM IR. Link tools/targets_runtime.c for console I/O.\n";
    out << "@mem = internal global [65536 x i32] zeroinitializer\n";
    for (int i = SP; i <= PC; ++i)
      out << '@' << globals[i] << " = global i32 " << (i == SP ? -1 : 0) << '\n';
    out << R"(declare i32 @rt_read(i32)
declare void @rt_write(i32)
declare void @rt_fail(i32, i32) noreturn
define internal void @check(i32 %cond, i32 %code, i32 %line) {
  %bad = icmp ne i32 %cond, 0
  br i1 %bad, label %error, label %done
error:
  call void @rt_fail(i32 %code, i32 %line)
  unreachable
done:
  ret void
}
define internal ptr @address(i32 %index, i32 %line) {
  %bad = icmp uge i32 %index, 65536
  %c = zext i1 %bad to i32
  call void @check(i32 %c, i32 2, i32 %line)
  %p = getelementptr [65536 x i32], ptr @mem, i32 0, i32 %index
  ret ptr %p
}
define internal i32 @getword(i32 %addr, i32 %line) {
  %p = call ptr @address(i32 %addr, i32 %line)
  %v = load i32, ptr %p
  ret i32 %v
}
define internal void @putword(i32 %addr, i32 %v, i32 %line) {
  %p = call ptr @address(i32 %addr, i32 %line)
  store i32 %v, ptr %p
  ret void
}
)";
    int idx = 0;
    for (auto& f : m.funcs) {
      out << "define internal void @p" << idx++ << '(';
      for (int i = 0; i < f.params(); ++i) out << (i ? ", i32 " : "i32 ") << "%arg" << i;
      out << ") {\n";
      for (int i = 0; i < f.params() + 3; ++i) {
        out << "  %slot" << i << " = alloca i32\n";
        if (i < f.params()) out << "  store i32 %arg" << i << ", ptr %slot" << i << '\n';
      }
      out << "  br label %pc" << f.proc.entry << '\n';
      for (auto& b : f.blocks) {
        out << "pc" << b.pc << ":\n";
        for (auto& instr : b.ops) op(instr, m);
        if (b.yes < 0)
          out << "  ret void\n";
        else if (b.no < 0)
          out << "  br label %pc" << b.yes << '\n';
        else {
          auto cond = value("icmp ne i32 " + pop() + ", 0");
          out << "  br i1 " << cond << ", label %pc" << b.yes << ", label %pc" << b.no << '\n';
        }
        require(stack.empty(), "基本块退出时操作数不平衡");
      }
      out << "}\n";
    }
    out << "define i32 @main() {\n  store i32 " << (m.initialJump ? 1 : 0)
        << ", ptr @steps\n  call void @putword(i32 2, i32 -1, i32 0)\n  call void @p" << m.main
        << "(i32 0)\n  ret i32 0\n}\n";
  }
};
}  // namespace
void emit_llvm(const Module& m, std::ostream& out) {
  LLVM{out, 0, {}}.emit(m);
}
}  // namespace pl0::backend::target
