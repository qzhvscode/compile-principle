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
#include "../backend/strict_source.hpp"
#include "../backend/targets.hpp"
#include "../explain/json_text.hpp"
#include "../ir/ir_json.hpp"
#include "../pipeline/dump_json.hpp"
#include "../vm/vm.hpp"
#include "pl0/opt.hpp"
#include "source_input.hpp"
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
using pl0::driver::input_path;
using pl0::driver::report_diags;
namespace {
using std::string;
namespace fs = std::filesystem;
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
  o << "{\"pc\":" << vm.p << ",\"i\":" << vm.i << ",\"b\":" << vm.b << ",\"t\":" << vm.t
    << ",\"step\":" << vm.steps << ",\"halted\":" << (vm.halted() ? "true" : "false")
    << ",\"output\":" << numbers(vm.output) << ",\"writes\":" << numbers(vm.writes)
    << ",\"error\":" << quote(error) << ",\"frames\":[";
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
  string input, file, what = "pcode", target = "pcode", output, rules, lang;
  std::optional<pl0::Profile> profile;
  string parser{pl0::driver::kDefaultParser};
  int opt = 0;
  bool json = false, trace = false, remarks = false, lift = false, haveInput = false,
       delegated = false, explicit_parser = false;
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
    else if (s == "-O0" || s == "-O1" || s == "-O2")
      o.opt = s.back() - '0';
    else if (s == "--remarks")
      o.remarks = true;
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
    else if (s.starts_with("--parser=")) {
      o.parser = s.substr(9);
      o.explicit_parser = true;
    } else if (s.starts_with("--lang="))
      o.lang = s.substr(7);
    else if (s.starts_with("--ext") || s == "--compat")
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

}  // namespace
void pl0::driver::report_diags(const std::vector<pl0::Diag>& diags, bool json) {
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

namespace {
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

struct DumpViews {
  std::vector<std::string_view> middle;
  bool tokens = false, pcode = false, events = false, compare = false, opt_quad = false;
};

DumpViews parse_dump_views(std::string_view what, std::optional<pl0::Profile> profile) {
  DumpViews views;
  std::string_view list(what);
  for (;;) {
    const auto cut = list.find(',');
    const auto view = list.substr(0, cut);
    if (view.empty()) throw std::invalid_argument("--what 缺少视图名");
    if (view == "tokens")
      views.tokens = true;
    else if (view == "pcode")
      views.pcode = true;
    else if (view == "opt_quad")
      views.opt_quad = true;
    else if (view == "bottom_up_equal") {
      if (profile != pl0::Profile::Advanced)
        throw std::invalid_argument("bottom_up_equal 需要 advanced 档位");
      views.compare = true;
    } else {
      views.middle.push_back(view);
      if (view == "events" || view == "parse_tree" || view == "ast" || view == "annotated_tree" ||
          view == "attribute_graph")
        views.events = true;
    }
    if (cut == list.npos) break;
    list.remove_prefix(cut + 1);
  }
  return views;
}

bool cminus_view_supported(std::string_view view) {
  return view == "quad" || view == "opt_quad" || view == "symtab" || view == "pcode";
}

string format_module_quads(const pl0::Module& m) {
  constexpr std::array names{"+",        "-",       "*",       "/",       "mod",     "neg",
                             "odd",      ":=",      "j",       "j=",      "j<>",     "j<",
                             "j<=",      "j>",      "j>=",     "jz",      "label",   "param",
                             "call",     "ret",     "enter",   "read",    "write",   "nop",
                             "retval",   "loadidx", "storeidx","addr",    "loadind", "storeind"};
  auto fmt_op = [&](const pl0::Operand& op) -> string {
    switch (op.kind) {
      case pl0::Operand::Kind::None: return "-";
      case pl0::Operand::Kind::Const:
      case pl0::Operand::Kind::QuadIndex: return std::to_string(op.value);
      case pl0::Operand::Kind::Temp: return "t" + std::to_string(op.value);
      case pl0::Operand::Kind::Label: return "L" + std::to_string(op.value);
      case pl0::Operand::Kind::Sym: {
        if (op.value >= 0 && static_cast<size_t>(op.value) < m.symbols.size())
          return m.symbols[static_cast<size_t>(op.value)].name;
        return "s" + std::to_string(op.value);
      }
    }
    return "?";
  };
  std::ostringstream out;
  for (const auto& f : m.functions) {
    const string fname =
        f.proc < m.symbols.size() ? m.symbols[f.proc].name : ("p" + std::to_string(f.proc));
    out << "proc " << fname << " (level " << f.level << ")\n";
    for (size_t i = 0; i < f.code.size(); ++i) {
      const auto& q = f.code[i];
      const auto idx = static_cast<size_t>(q.op);
      const char* op_name = idx < names.size() ? names[idx] : "?";
      out << "  " << i << ": (" << op_name << ", " << fmt_op(q.a1) << ", " << fmt_op(q.a2) << ", "
          << fmt_op(q.res) << ")\n";
    }
  }
  return out.str();
}

// 公共优化、--remarks、后端编址与 JSON 视图输出段，PL/0 与 C− 共用。
int finish_compiled(pl0::pipeline::CompileResult& result, const Options& o, bool json_dump,
                    const DumpViews& views, std::istream* rules, Program& p) {
  using namespace pl0;
  const bool ok = result.executable && result.module.has_value();
  // 公共回填账本用优化前的编号。只在确有优化工作时复制 Module。
  const Module* emitted = ok ? &*result.module : nullptr;
  std::optional<Module> optimized;
  if (ok && (o.remarks || (o.opt && (!json_dump || views.pcode || views.opt_quad)))) {
    std::vector<opt::Remark> remarks;
    opt::Stats stats;
    if (o.opt) {
      optimized = *emitted;
      stats = opt::optimize(*optimized, o.opt, o.remarks ? &remarks : nullptr);
      emitted = &*optimized;
    } else {
      stats = opt::optimize(*result.module, 0);
    }
    if (o.remarks) {
      if (o.json) {
        std::cerr << "{\"level\":" << o.opt << ",\"quads_before\":" << stats.quads_before
                  << ",\"quads_after\":" << stats.quads_after << ",\"remarks\":[";
        for (size_t i = 0; i < remarks.size(); ++i) {
          if (i) std::cerr << ',';
          const auto& r = remarks[i];
          std::cerr << "{\"pass\":" << quote(r.pass) << ",\"kind\":"
                    << quote(r.kind == opt::RemarkKind::Applied ? "applied" : "missed")
                    << ",\"proc\":" << r.proc << ",\"quad\":" << r.quad << ",\"prov\":" << r.prov
                    << ",\"message\":" << quote(r.message) << '}';
        }
        std::cerr << "]}\n";
      } else {
        std::cerr << "-O" << o.opt << " 四元式 " << stats.quads_before << " → " << stats.quads_after
                  << '\n';
        for (const auto& r : remarks) std::cerr << opt::to_string(r) << '\n';
      }
    }
  }
  if (ok && (!json_dump || views.pcode))
    p = compile_module(*emitted, {std::move(result.sources)}, o.opt != 0, rules,
                       views.pcode ? &result.registry : nullptr);
  if (json_dump) {
    auto data = pipeline::dump_json(result, views.middle);
    data.pop_back();  // 在公共 JSON 对象结尾追加 driver 负责的视图。
    std::ostringstream out;
    out << data;
    if (views.tokens) {
      out << ",\"tokens\":";
      write_tokens(out, result.tokens);
    }
    if (views.pcode) {
      out << ",\"pcode\":";
      write_instructions(out, p);
    }
    if (views.opt_quad) out << ",\"opt_quad\":" << (emitted ? ir::quad_json(*emitted) : "[]");
    if (views.compare)
      out << ",\"bottom_up_equal\":" << (result.bottom_up_equal ? "true" : "false");
    out << "}\n";
    write_output(o, out.str());
  }
  report_diags(result.diags, o.json);
  return ok ? 0 : 1;
}

// 词法、事件和 P-code 在同一次编译中取号，工作台可以按编号跨视图跳转。
int compile_pl0(std::istream& in, pl0::ParserEngine& parser, const Options& o,
                bool json_dump, std::istream* rules, Program& p) {
  const DumpViews views = json_dump ? parse_dump_views(o.what, o.profile) : DumpViews{};
  auto result = pl0::driver::compile_input(in, parser, o.profile.value_or(pl0::Profile::Basic),
                                           views.events, views.tokens);
  return finish_compiled(result, o, json_dump, views, rules, p);
}

int compile_cminus(std::istream& in, const Options& o, bool dump, std::istream* rules, Program& p) {
  const bool text_quad = dump && !o.json && o.what == "quad";
  const bool json_dump = dump && !text_quad && (o.json || o.what != "pcode");
  const DumpViews views = json_dump ? parse_dump_views(o.what, o.profile) : DumpViews{};
  auto result = pl0::driver::compile_cminus_input(in, {.profile = pl0::Profile::Basic});
  if (text_quad) {
    report_diags(result.diags, false);
    if (!result.executable || !result.module) return 1;
    write_output(o, format_module_quads(*result.module));
    return 0;
  }
  return finish_compiled(result, o, json_dump, views, rules, p);
}

int run(std::string_view command, const std::vector<string>& args) {
  auto o = options(args);
  if (o.file.empty()) {
    if (o.delegated) {
      std::cerr << "所选前端尚待对应模块接入。\n";
      return 2;
    }
    throw std::runtime_error("please specify an input file");
  }
  const auto ext = input_path(o.file).extension();
  const bool is_ir_or_pcode = ext == ".ir" || ext == ".pcode";
  const auto lang = is_ir_or_pcode && o.lang.empty()
                        ? pl0::driver::SourceLang::Pl0
                        : pl0::driver::detect_lang(o.file, o.lang);
  const bool dump = command == "dump";

  if (lang == pl0::driver::SourceLang::CMinus) {
    if (is_ir_or_pcode) throw std::invalid_argument("--lang=cminus 不能用于 .ir 或 .pcode 文件");
    if (o.delegated) {
      std::cerr << "C− 暂不支持 --ext 或 --compat 选项。\n";
      return 2;
    }
    if (o.explicit_parser && o.parser != pl0::driver::kDefaultParser) {
      std::cerr << "C− 仅支持内置递归下降前端，不支持 --parser=" << o.parser << "。\n";
      return 2;
    }
    if (o.lift) {
      std::cerr << "C− 暂不支持 --nonlocal=lift。\n";
      return 2;
    }
    if (o.profile == pl0::Profile::Advanced) {
      std::cerr << "C− 暂不支持 --profile=advanced 档位。\n";
      return 2;
    }
    if (dump) {
      std::string_view list(o.what);
      for (;;) {
        const auto cut = list.find(',');
        const auto view = list.substr(0, cut);
        if (view.empty()) throw std::invalid_argument("--what 缺少视图名");
        if (!cminus_view_supported(view)) {
          std::cerr << "C− 暂不支持 dump 视图 " << view
                    << "（当前支持 quad、opt_quad、symtab、pcode）。\n";
          return 2;
        }
        if (cut == list.npos) break;
        list.remove_prefix(cut + 1);
      }
    }
    std::ifstream in(input_path(o.file), std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + o.file);
    std::ifstream rules;
    if (!o.rules.empty()) {
      rules.open(input_path(o.rules));
      if (!rules) throw std::runtime_error("cannot open " + o.rules);
    }
    auto* chosen_rules = o.rules.empty() ? nullptr : &rules;
    Program p;
    const int status = compile_cminus(in, o, dump, chosen_rules, p);
    const bool handled_dump = dump && (o.json || o.what != "pcode");
    if (handled_dump || status != 0) return status;
    if (command == "build" || command == "dump") {
      std::ostringstream contents;
      if (o.target == "pcode")
        write_code(p, contents);
      else {
        if (o.target == "wasm" && o.output.empty())
          throw std::runtime_error("binary wasm requires -o FILE");
        emit_target(p, o.target, contents, false);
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

  if (o.delegated) {
    std::cerr << "所选前端尚待对应模块接入。\n";
    return 2;
  }
  const bool pl0_source = ext == ".pl0" || (!is_ir_or_pcode && o.lang == "pl0");
  const bool demo = o.parser == "demo";
  auto parser = demo ? nullptr : pl0::driver::make_parser(o.parser);
  const bool legacy_quad = dump && o.what == "quad" && !o.json && !o.profile && !o.remarks &&
                           (o.parser == pl0::driver::kDefaultParser || o.parser == "strict" || demo);
  if (o.remarks && (!pl0_source || demo))
    throw std::invalid_argument("--remarks 需要用公共管线编译 .pl0 源码");
  if (pl0_source && demo &&
      (o.profile || (dump && o.what != "pcode" && !legacy_quad))) {
    std::cerr << "独立递归下降演示支持运行、构建和文本四元式。公共视图请改用 --parser=rd。\n";
    return 2;
  }
  if (!pl0_source && o.profile) throw std::runtime_error("--profile 用于 .pl0 源文件");
  if (!pl0_source && dump && o.what != "pcode" && (o.what != "quad" || o.json)) {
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
    if (pl0_source && !legacy_quad && !demo) {
      const bool json_dump = dump && (o.json || o.what != "pcode");
      int status = compile_pl0(in, *parser, o, json_dump, chosen_rules, p);
      if (json_dump || status != 0) return status;
    } else {
      if (pl0_source)
        ir = lower_source(in);
      else if (ext == ".ir")
        ir.assign(std::istreambuf_iterator<char>(in), {});
      else
        throw std::runtime_error("supported extensions: .pl0 .cm .ir .pcode");
      std::istringstream q(ir);
      p = compile_ir(q, o.opt != 0, chosen_rules);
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
                << " I=" << vm.i << '\n';
    }
    auto count = vm.output.size();
    try {
      vm.step();
    } catch (const std::runtime_error& e) {
      if (!o.json) throw;
      // 运行失败也要能检查出错前的输入输出顺序，诊断仍只写到 stderr。
      std::cerr << "{\"error\":" << quote(e.what()) << ",\"output\":" << numbers(vm.output)
                << ",\"inputsRead\":" << vm.inputs_read() << "}\n";
      return 1;
    }
    if (!o.json && !profile && count != vm.output.size())
      std::cout << vm.output.back() << std::endl;
  }
  if (o.json || profile) {
    std::cout << "{\"output\":" << numbers(vm.output) << ",\"steps\":" << vm.steps
              << ",\"calls\":" << vm.calls << ",\"linkHops\":" << vm.linkHops
              << ",\"peakStack\":" << vm.peakStack << ",\"inputsRead\":" << vm.inputs_read();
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
