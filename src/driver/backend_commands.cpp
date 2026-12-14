#include "backend_commands.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "../backend/backend.hpp"
#include "../backend/module.hpp"
#include "../backend/strict_parser.hpp"
#include "../backend/strict_source.hpp"
#include "../backend/targets.hpp"
#include "../explain/json_text.hpp"
#include "../parse/ll1_parser.hpp"
#include "../parse/opg_parser.hpp"
#include "../parse/recursive_descent.hpp"
#include "../parse/slr_parser.hpp"
#include "../pipeline/dump_json.hpp"
#include "../vm/vm.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

using namespace pl0::backend;
namespace {
using std::string;
namespace fs = std::filesystem;
fs::path input_path(const string& path) {
  return fs::path(std::u8string(path.begin(), path.end()));
}
string quote(std::string_view s) {
  auto out = pl0::explain::json_text::stream();
  pl0::explain::json_text::write_string(out, s);
  return out.str();
}
string numbers(const std::vector<int>& ns) {
  std::ostringstream s;
  s << '[';
  for (size_t i = 0; i < ns.size(); ++i) {
    if (i) s << ',';
    s << ns[i];
  }
  s << ']';
  return s.str();
}
const Proc* procAt(const Program& p, int entry) {
  for (const auto& f : p.procs)
    if (f.entry == entry) return &f;
  return nullptr;
}
void write_instructions(std::ostream& o, const Program& p) {
  o << '[';
  for (size_t i = 0; i < p.code.size(); ++i) {
    if (i) o << ',';
    const auto& s = p.code[i];
    o << "{\"op\":" << quote(s.name()) << ",\"l\":" << s.l << ",\"a\":" << s.a
      << ",\"line\":" << s.line << ",\"quad\":" << s.quad << ",\"prov\":" << s.prov << '}';
  }
  o << ']';
}
string state(const Program& p, const VM& vm, const string& error) {
  std::ostringstream o;
  o << "{\"pc\":" << vm.p << ",\"b\":" << vm.b << ",\"t\":" << vm.t << ",\"step\":" << vm.steps
    << ",\"halted\":" << (vm.halted() ? "true" : "false") << ",\"output\":" << numbers(vm.output)
    << ",\"writes\":" << numbers(vm.writes) << ",\"error\":" << quote(error) << ",\"frames\":[";
  for (auto it = vm.frames.rbegin(); it != vm.frames.rend(); ++it) {
    if (it != vm.frames.rbegin()) o << ',';
    auto f = procAt(p, it->entry);
    int b = it->base;
    o << "{\"name\":" << quote(f ? f->name : "frame") << ",\"base\":" << b
      << ",\"level\":" << it->level << ",\"sl\":" << vm.cell(b) << ",\"dl\":" << vm.cell(b + 1)
      << ",\"ra\":" << vm.cell(b + 2) << ",\"vars\":[";
    bool first = true;
    if (f)
      for (const auto& v : f->slots) {
        if (v.offset >= it->size || b + v.offset > vm.t) continue;
        if (!first) o << ',';
        first = false;
        o << "{\"name\":" << quote(v.name) << ",\"address\":" << b + v.offset
          << ",\"value\":" << vm.cell(b + v.offset) << '}';
      }
    o << "]}";
  }
  o << "],\"code\":";
  write_instructions(o, p);
  o << '}';
  return o.str();
}
int asInt(const string& arg) {
  int n;
  auto [end, e] = std::from_chars(arg.data(), arg.data() + arg.size(), n);
  if (e != std::errc{} || end != arg.data() + arg.size())
    throw std::runtime_error("invalid integer " + arg);
  return n;
}
void session(const Program& p, VM& vm, bool interactive) {
  if (interactive)
    std::cout << "step / back / seek N / set ADDRESS VALUE / continue / state / quit\n";
  for (string line; std::getline(std::cin, line);) {
    std::istringstream cmd(line);
    string op, a, b;
    cmd >> op;
    string error;
    try {
      if (op == "quit") return;
      if (op == "step")
        vm.step();
      else if (op == "back")
        vm.back();
      else if (op == "seek" && cmd >> a)
        vm.seek(asInt(a));
      else if (op == "set" && cmd >> a >> b)
        vm.edit(asInt(a), asInt(b));
      else if (op == "continue" && interactive) {
        while (!vm.halted()) vm.step();
      } else if (op != "state")
        throw std::runtime_error("unknown debug command");
    } catch (const std::exception& e) {
      error = e.what();
    }
    if (interactive) {
      std::cout << "step=" << vm.steps << " PC=" << vm.p << " B=" << vm.b << " T=" << vm.t
                << " output=" << numbers(vm.output);
      if (vm.p >= 0) std::cout << " next=" << p.code[vm.p].name() << " line=" << p.code[vm.p].line;
      if (!error.empty()) std::cout << "  " << error;
      std::cout << std::endl;
    } else
      std::cout << state(p, vm, error) << std::endl;
  }
}
struct Options {
  string input, file, what = "pcode", target = "pcode", output, rules;
  std::optional<pl0::Profile> profile;
  bool rd = false;
  // A 的递归下降引擎（src/parse）。默认仍走公共的严格解析器，
  // 加这个开关是为了让同一个程序可以换引擎跑一遍，用来对拍事件流。
  bool rdA = false;
  // A 的表驱动 LL(1) 引擎（src/parse）。
  bool ll1A = false;
  // A 的 SLR(1) 引擎（src/parse）。
  bool slrA = false;
  // A 的算符优先引擎（src/parse）。
  bool opgA = false;
  bool json = false, trace = false, opt = false, lift = false, haveInput = false, delegated = false;
  VMOptions vm;
};
Options options(const std::vector<string>& args) {
  Options o;
  for (size_t i = 0; i < args.size(); ++i) {
    const string& s = args[i];
    if (s == "-o" && i + 1 < args.size())
      o.output = args[++i];
    else if (s == "--json")
      o.json = true;
    else if (s == "--trace-vm")
      o.trace = true;
    else if (s == "-O0")
      o.opt = false;
    else if (s == "-O1" || s == "-O2")
      o.opt = true;
    else if (s == "--nonlocal=chain" || s == "--nonlocal=static")
      o.vm.display = false;
    else if (s == "--nonlocal=display")
      o.vm.display = true;
    else if (s == "--nonlocal=lift" || s == "--nonlocal=lambda")
      o.lift = true;
    else if (s.starts_with("--target="))
      o.target = s.substr(9);
    else if (s.starts_with("--what="))
      o.what = s.substr(7);
    else if (s.starts_with("--profile=")) {
      o.profile = pl0::parse_profile(s.substr(10));
      if (!o.profile) throw std::runtime_error("--profile 取 basic 或 advanced");
    } else if (s.starts_with("--rules="))
      o.rules = s.substr(8);
    else if (s.starts_with("--input=")) {
      o.input = s.substr(8);
      o.haveInput = true;
      std::replace(o.input.begin(), o.input.end(), ',', ' ');
    } else if (s.starts_with("--max-steps="))
      o.vm.maxSteps = asInt(s.substr(12));
    else if (s.starts_with("--max-stack="))
      o.vm.maxStack = asInt(s.substr(12));
    else if (s.starts_with("--max-inputs="))
      o.vm.maxInputs = asInt(s.substr(13));
    else if (s == "--parser=rd") {
      o.rd = true;
    } else if (s == "--parser=rd-a") {
      o.rdA = true;
    } else if (s == "--parser=ll1-a") {
      o.ll1A = true;
    } else if (s == "--parser=slr-a") {
      o.slrA = true;
    } else if (s == "--parser=opg-a") {
      o.opgA = true;
    } else if (s.starts_with("--parser=") || s.starts_with("--ext") || s == "--compat")
      o.delegated = true;
    else if (!s.empty() && s[0] != '-' && o.file.empty())
      o.file = s;
    else
      throw std::runtime_error("unknown or incomplete option " + s);
  }
  return o;
}
bool interactiveError() {
#ifdef _WIN32
  return _isatty(_fileno(stderr));
#else
  return isatty(fileno(stderr));
#endif
}
bool enableColor() {
  if (!interactiveError()) return false;
#ifdef _WIN32
  if (GetEnvironmentVariableW(L"NO_COLOR", nullptr, 0)) return false;
  DWORD mode = 0;
  auto handle = GetStdHandle(STD_ERROR_HANDLE);
  return GetConsoleMode(handle, &mode) &&
         SetConsoleMode(handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#else
  return std::getenv("NO_COLOR") == nullptr;
#endif
}
void write_output(const Options& o, const string& contents) {
  if (o.output.empty()) {
    std::cout << contents;
    return;
  }
  const auto path = input_path(o.output);
  if (fs::exists(path) && fs::equivalent(path, input_path(o.file)))
    throw std::runtime_error("output would overwrite input");
  std::ofstream out(path, std::ios::binary);
  out << contents;
  out.close();
  if (!out) throw std::runtime_error("output write failed");
}

void report_diags(const std::vector<pl0::Diag>& diags, bool json) {
  if (diags.empty()) return;
  if (json) std::cerr << "{\"diagnostics\":[";
  for (size_t i = 0; i < diags.size(); ++i) {
    const auto& d = diags[i];
    constexpr std::array names{"note", "warning", "error", "fatal"};
    const auto severity = names.at(static_cast<size_t>(d.severity));
    if (json) {
      if (i) std::cerr << ',';
      std::cerr << "{\"code\":" << d.code << ",\"severity\":" << quote(severity)
                << ",\"message\":" << quote(d.message) << ",\"range\":";
      pl0::explain::json_text::write_range(std::cerr, d.range);
      std::cerr << '}';
    } else
      std::cerr << "source " << d.range.begin.line << ':' << d.range.begin.col << ' ' << severity
                << " E" << d.code << "  " << d.message << '\n';
  }
  if (json) std::cerr << "]}\n";
}

void write_tokens(std::ostream& out, const std::vector<pl0::Token>& tokens) {
  out << '[';
  for (size_t i = 0; i < tokens.size(); ++i) {
    const auto& t = tokens[i];
    if (i) out << ',';
    out << "{\"kind\":" << static_cast<int>(t.kind)
        << ",\"name\":" << quote(pl0::token_kind_name(t.kind)) << ",\"lexeme\":" << quote(t.lexeme)
        << ",\"value\":" << t.value << ",\"range\":";
    pl0::explain::json_text::write_range(out, t.range);
    out << ",\"prov\":" << t.prov << '}';
  }
  out << ']';
}

// 词法、事件和 P-code 在同一次编译中取号，工作台可以按编号跨视图跳转。
int compile_pl0(std::istream& in, const Options& o, bool json_dump, std::istream* rules,
                Program& p) {
  using namespace pl0;
  std::vector<std::string_view> middle;
  bool tokens = false, pcode = false, events = false, compare = false;
  if (json_dump) {
    std::string_view list(o.what);
    for (;;) {
      const auto cut = list.find(',');
      const auto view = list.substr(0, cut);
      if (view.empty()) throw std::invalid_argument("--what 缺少视图名");
      if (view == "tokens")
        tokens = true;
      else if (view == "pcode")
        pcode = true;
      else if (view == "bottom_up_equal") {
        if (o.profile != Profile::Advanced)
          throw std::invalid_argument("bottom_up_equal 需要 advanced 档位");
        compare = true;
      } else {
        middle.push_back(view);
        if (view == "events" || view == "parse_tree" || view == "ast" || view == "annotated_tree" ||
            view == "attribute_graph")
          events = true;
      }
      if (cut == list.npos) break;
      list.remove_prefix(cut + 1);
    }
  }
  std::vector<Token> scanned;
  StrictParser strict(tokens ? &scanned : nullptr);
  pl0::parse::RecursiveDescentParser recursive(tokens ? &scanned : nullptr);
  pl0::parse::LL1Parser ll1(tokens ? &scanned : nullptr);
  pl0::parse::SLRParser slr(tokens ? &scanned : nullptr);
  pl0::parse::OPGParser opg(tokens ? &scanned : nullptr);
  // 四个引擎都实现 ParserEngine 接口，这里只换一个实现，流水线的其余部分完全不变。
  pl0::ParserEngine& parser =
      o.rdA   ? static_cast<pl0::ParserEngine&>(recursive)
      : o.ll1A ? static_cast<pl0::ParserEngine&>(ll1)
      : o.slrA ? static_cast<pl0::ParserEngine&>(slr)
      : o.opgA ? static_cast<pl0::ParserEngine&>(opg)
               : static_cast<pl0::ParserEngine&>(strict);
  const string source{std::istreambuf_iterator<char>(in), {}};
  auto result = pipeline::compile_source(
      source, parser, {.profile = o.profile.value_or(Profile::Basic), .record_events = events});
  const bool ok = result.executable && result.module.has_value();
  if (ok && result.profile == Profile::Advanced && !result.bottom_up_equal)
    throw std::runtime_error(result.violations.empty() ? "两种翻译生成的中间代码不一致"
                                                       : result.violations.front().message);
  if (ok && (!json_dump || pcode))
    p = compile_module(*result.module, {std::move(result.sources)}, o.opt, rules);
  if (json_dump) {
    auto data = pipeline::dump_json(result, middle);
    data.pop_back();  // 在公共 JSON 对象结尾追加 driver 负责的视图。
    std::ostringstream out;
    out << data;
    if (tokens) {
      out << ",\"tokens\":";
      write_tokens(out, scanned);
    }
    if (pcode) {
      out << ",\"pcode\":";
      write_instructions(out, p);
    }
    if (compare) out << ",\"bottom_up_equal\":" << (result.bottom_up_equal ? "true" : "false");
    out << "}\n";
    write_output(o, out.str());
  }
  report_diags(result.diags, o.json);
  return ok ? 0 : 1;
}

int run(std::string_view command, const std::vector<string>& args) {
  auto o = options(args);
  if (o.delegated) {
    std::cerr << "所选前端尚待对应模块接入。\n";
    return 2;
  }
  if (o.file.empty()) throw std::runtime_error("please specify an input file");
  const auto ext = input_path(o.file).extension();
  const bool dump = command == "dump";
  const bool legacy_quad = dump && o.what == "quad" && !o.json && !o.profile;
  if (ext == ".pl0" && o.rd && (o.profile || (dump && o.what != "pcode" && !legacy_quad))) {
    std::cerr << "独立递归下降演示支持运行、构建和文本四元式。公共视图请省略 --parser=rd。\n";
    return 2;
  }
  if (ext != ".pl0" && o.profile) throw std::runtime_error("--profile 用于 .pl0 源文件");
  if (ext != ".pl0" && dump && o.what != "pcode" && (o.what != "quad" || o.json)) {
    std::cerr << "公共中间结果需要 .pl0 源文件。\n";
    return 2;
  }
  if (o.lift && (command != "build" || o.target == "pcode"))
    throw std::runtime_error("lambda mode requires build --target=wasm|wat|llvm");
  std::ifstream in(input_path(o.file), std::ios::binary);
  if (!in) throw std::runtime_error("cannot open " + o.file);
  Program p;
  string ir;
  if (ext == ".pcode")
    p = read_code(in);
  else {
    std::ifstream rules;
    if (!o.rules.empty()) {
      rules.open(input_path(o.rules));
      if (!rules) throw std::runtime_error("cannot open " + o.rules);
    }
    auto* chosen_rules = o.rules.empty() ? nullptr : &rules;
    if (ext == ".pl0" && !legacy_quad && !o.rd) {
      const bool json_dump = dump && (o.json || o.what != "pcode");
      int status = compile_pl0(in, o, json_dump, chosen_rules, p);
      if (json_dump || status != 0) return status;
    } else {
      if (ext == ".pl0")
        ir = lower_source(in);
      else if (ext == ".ir")
        ir.assign(std::istreambuf_iterator<char>(in), {});
      else
        throw std::runtime_error("supported extensions: .pl0 .ir .pcode");
      std::istringstream q(ir);
      p = compile_ir(q, o.opt, chosen_rules);
    }
  }
  if (command == "build" || command == "dump") {
    std::ostringstream contents;
    if (command == "dump" && o.what == "quad") {
      if (ir.empty()) throw std::runtime_error("quad dump requires .ir or .pl0");
      contents << ir;
    } else if (command == "dump" && o.json) {
      contents << "{\"version\":1,\"pcode\":";
      write_instructions(contents, p);
      contents << "}\n";
    } else if (o.target == "pcode")
      write_code(p, contents);
    else {
      if (o.target == "wasm" && o.output.empty())
        throw std::runtime_error("binary wasm requires -o FILE");
      emit_target(p, o.target, contents, o.lift);
    }
    write_output(o, contents.str());
    return 0;
  }
  bool debug = command == "session" || command == "debug";
  o.vm.history = debug;
  std::istringstream supplied(o.input);
  VM vm(p, (o.haveInput || debug) ? static_cast<std::istream&>(supplied) : std::cin, o.vm);
  if (debug) {
    session(p, vm, command == "debug");
    return 0;
  }
  bool profile = command == "profile", trace = (command == "trace" || o.trace);
  std::map<int, int> perLine;
  std::map<string, int> stacks;
  while (!vm.halted()) {
    if (profile) {
      ++perLine[p.code[vm.p].line];
      string path;
      for (const auto& f : vm.frames) {
        if (!path.empty()) path += '/';
        auto info = procAt(p, f.entry);
        path += info ? info->name : "frame";
      }
      ++stacks[path];
    }
    if (trace) {
      const auto& s = p.code[vm.p];
      std::cerr << "step=" << vm.steps << " PC=" << vm.p << " B=" << vm.b << " T=" << vm.t << " "
                << s.name() << ' ' << s.l << ',' << s.a << " line=" << s.line << " quad=" << s.quad
                << '\n';
    }
    auto count = vm.output.size();
    vm.step();
    if (!o.json && !profile && count != vm.output.size())
      std::cout << vm.output.back() << std::endl;
  }
  if (o.json || profile) {
    std::cout << "{\"output\":" << numbers(vm.output) << ",\"steps\":" << vm.steps
              << ",\"calls\":" << vm.calls << ",\"linkHops\":" << vm.linkHops
              << ",\"peakStack\":" << vm.peakStack;
    if (profile) {
      std::cout << ",\"lines\":{";
      bool first = true;
      for (auto [n, c] : perLine) {
        if (!first) std::cout << ',';
        first = false;
        std::cout << quote(std::to_string(n)) << ':' << c;
      }
      std::cout << "},\"callPaths\":{";
      first = true;
      for (auto& [name, c] : stacks) {
        if (!first) std::cout << ',';
        first = false;
        std::cout << quote(name) << ':' << c;
      }
      std::cout << '}';
    }
    std::cout << "}\n";
  }
  return 0;
}
}  // namespace
int run_backend_command(std::string_view command, const std::vector<std::string>& args) {
  try {
    return run(command, args);
  } catch (const std::exception& e) {
    bool json = std::find(args.begin(), args.end(), "--json") != args.end();
    const bool color = !json && enableColor();
    if (color) std::cerr << "\033[31m";
    std::cerr << (json ? "{\"error\":" + quote(e.what()) + "}" : string("PL/0: ") + e.what());
    if (color) std::cerr << "\033[0m";
    std::cerr << '\n';
    return 1;
  }
}
