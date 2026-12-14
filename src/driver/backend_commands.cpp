#include "backend_commands.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

#include "../backend/backend.hpp"
#include "../backend/strict_source.hpp"
#include "../backend/targets.hpp"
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
  std::ostringstream out;
  out << '"';
  const char hex[] = "0123456789abcdef";
  for (unsigned char c : s) {
    if (c == '"' || c == '\\')
      out << '\\' << c;
    else if (c < 32)
      out << "\\u00" << hex[c / 16] << hex[c % 16];
    else
      out << c;
  }
  out << '"';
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
    else if (s.starts_with("--rules="))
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
int run(std::string_view command, const std::vector<string>& args) {
  auto o = options(args);
  if (o.delegated || (command == "dump" && o.what != "quad" && o.what != "pcode")) {
    std::cerr << "所选前端或转储项尚待对应模块接入。\n";
    return 2;
  }
  if (command == "dump" && o.what == "quad" && o.json) {
    std::cerr << "公共四元式 JSON 由中端提供。查看 D 的文本四元式可用 --what=quad。\n";
    return 2;
  }
  if (o.file.empty()) throw std::runtime_error("please specify an input file");
  if (o.lift && (command != "build" || o.target == "pcode"))
    throw std::runtime_error("lambda mode requires build --target=wasm|wat|llvm");
  std::ifstream in(input_path(o.file));
  if (!in) throw std::runtime_error("cannot open " + o.file);
  Program p;
  string ir;
  if (input_path(o.file).extension() == ".pcode")
    p = read_code(in);
  else {
    if (input_path(o.file).extension() == ".pl0")
      ir = lower_source(in);
    else if (input_path(o.file).extension() == ".ir") {
      std::ostringstream buf;
      buf << in.rdbuf();
      ir = buf.str();
    } else
      throw std::runtime_error("supported extensions: .pl0 .ir .pcode");
    std::ifstream rules;
    if (!o.rules.empty()) {
      rules.open(input_path(o.rules));
      if (!rules) throw std::runtime_error("cannot open " + o.rules);
    }
    std::istringstream q(ir);
    p = compile_ir(q, o.opt, o.rules.empty() ? nullptr : &rules);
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
    if (o.output.empty())
      std::cout << contents.str();
    else {
      if (fs::exists(input_path(o.output)) &&
          fs::equivalent(input_path(o.file), input_path(o.output)))
        throw std::runtime_error("output would overwrite input");
      std::ofstream out(input_path(o.output), std::ios::binary);
      out << contents.str();
      out.close();
      if (!out) throw std::runtime_error("output write failed");
    }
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
