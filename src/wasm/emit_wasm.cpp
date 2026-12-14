#include <algorithm>
#include <sstream>

#include "../backend/target_blocks.hpp"
namespace pl0::backend::target {
namespace {
// WebAssembly 的文本、二进制由同一次发射生成。LEB128 是模块索引和立即数的标准编码。
using Bytes = std::vector<unsigned char>;
void uleb(Bytes& b, unsigned n) {
  do {
    unsigned v = n & 127;
    n >>= 7;
    b.push_back(static_cast<unsigned char>(n ? v | 128 : v));
  } while (n);
}
void sleb(Bytes& b, int n) {
  bool more = true;
  while (more) {
    int v = n & 127;
    n >>= 7;
    more = !((n == 0 && !(v & 64)) || (n == -1 && (v & 64)));
    b.push_back(static_cast<unsigned char>(more ? v | 128 : v));
  }
}
void bytes(Bytes& a, const Bytes& b) {
  a.insert(a.end(), b.begin(), b.end());
}
void str(Bytes& b, const std::string& s) {
  uleb(b, unsigned(s.size()));
  b.insert(b.end(), s.begin(), s.end());
}
void section(Bytes& b, int id, const Bytes& data) {
  b.push_back(static_cast<unsigned char>(id));
  uleb(b, unsigned(data.size()));
  bytes(b, data);
}
const std::map<std::string, int> wasmCodes = {
    {"unreachable", 0}, {"block", 2},       {"loop", 3},       {"if", 4},
    {"end", 11},        {"br", 12},         {"return", 15},    {"call", 16},
    {"select", 27},     {"local.get", 32},  {"local.set", 33}, {"global.get", 35},
    {"global.set", 36}, {"i32.load", 40},   {"i32.store", 54}, {"i32.const", 65},
    {"i32.eqz", 69},    {"i32.eq", 70},     {"i32.ne", 71},    {"i32.lt_s", 72},
    {"i32.gt_s", 74},   {"i32.gt_u", 75},   {"i32.le_s", 76},  {"i32.ge_s", 78},
    {"i32.ge_u", 79},   {"i32.add", 106},   {"i32.sub", 107},  {"i32.mul", 108},
    {"i32.div_s", 109}, {"i32.rem_s", 111}, {"i32.and", 113},  {"i32.or", 114},
    {"i32.shl", 116}};
struct WasmBody {
  Bytes data;
  std::ostringstream text;
  int indent = 2;
  void op(const std::string& name, int arg = 0) {
    int byte = wasmCodes.at(name);
    if (name == "end") --indent;
    text << std::string(indent * 2, ' ') << name;
    data.push_back(static_cast<unsigned char>(byte));
    if (name == "i32.const") {
      sleb(data, arg);
      text << ' ' << arg;
    } else if (byte == 12 || byte == 16 || (byte >= 32 && byte <= 36)) {
      uleb(data, unsigned(arg));
      text << ' ' << arg;
    } else if (byte == 40 || byte == 54) {
      uleb(data, 2);
      uleb(data, 0);
    } else if (byte >= 2 && byte <= 4) {
      data.push_back(0x40);
      ++indent;
    }
    text << '\n';
  }
};
struct WasmModule {
  using Sig = std::pair<int, bool>;
  std::vector<Sig> types;
  std::vector<int> decl;
  std::vector<Bytes> bodies;
  std::ostringstream wat;
  int type(Sig s) {
    auto it = std::find(types.begin(), types.end(), s);
    if (it == types.end()) {
      types.push_back(s);
      return int(types.size()) - 1;
    }
    return int(it - types.begin());
  }
  static std::string signature(Sig s) {
    std::string r;
    for (int i = 0; i < s.first; ++i) r += " (param i32)";
    if (s.second) r += " (result i32)";
    return r;
  }
  void function(Sig args, int locals, WasmBody& body) {
    decl.push_back(type(args));
    Bytes b;
    uleb(b, locals ? 1 : 0);
    if (locals) {
      uleb(b, unsigned(locals));
      b.push_back(0x7f);
    }
    bytes(b, body.data);
    b.push_back(11);
    bodies.push_back(b);
    wat << "  (func" << signature(args);
    if (locals) {
      wat << " (local";
      for (int i = 0; i < locals; ++i) wat << " i32";
      wat << ')';
    }
    wat << '\n' << body.text.str() << "  )\n";
  }
  void emit(const Module& m, std::ostream& out, bool binary) {
    Bytes imports;
    uleb(imports, 3);
    wat << "(module\n";
    auto importFn = [&](const std::string& name, Sig s) {
      str(imports, "env");
      str(imports, name);
      imports.push_back(0);
      uleb(imports, unsigned(type(s)));
      wat << "  (import \"env\" \"" << name << "\" (func" << signature(s) << "))\n";
    };
    importFn("read", {1, true});
    importFn("write", {1, false});
    importFn("fail", {2, false});
    wat << "  (memory 4 4)\n";
    Bytes gs;
    uleb(gs, unsigned(globals.size()));
    for (size_t i = 0; i < globals.size(); ++i) {
      wat << "  (global (mut i32) (i32.const " << (i ? 0 : -1) << "))\n";
      gs.insert(gs.end(), {0x7f, 1, 65});
      sleb(gs, i ? 0 : -1);
      gs.push_back(11);
    }
    WasmBody check;
    check.op("local.get", 0);
    check.op("if");
    check.op("local.get", 1);
    check.op("local.get", 2);
    check.op("call", FAIL);
    check.op("unreachable");
    check.op("end");
    function({3, false}, 0, check);
    for (bool writing : {false, true}) {
      WasmBody b;
      b.op("local.get", 0);
      b.op("i32.const", 65536);
      b.op("i32.ge_u");
      b.op("i32.const", 2);
      b.op("local.get", writing ? 2 : 1);
      b.op("call", CHECK);
      b.op("local.get", 0);
      b.op("i32.const", 2);
      b.op("i32.shl");
      if (writing) b.op("local.get", 1);
      b.op(writing ? "i32.store" : "i32.load");
      function({writing ? 3 : 2, !writing}, 0, b);
    }
    for (auto& f : m.funcs) {
      WasmBody b;
      int dispatch = f.params();
      b.op("i32.const", f.proc.entry);
      b.op("local.set", dispatch);
      b.op("loop");
      for (auto& block : f.blocks) {
        b.op("local.get", dispatch);
        b.op("i32.const", block.pc);
        b.op("i32.eq");
        b.op("if");
        for (auto& o : block.ops) b.op(o.name, o.arg);
        if (block.yes < 0)
          b.op("return");
        else {
          if (block.no >= 0) {
            b.op("local.set", dispatch + 1);
            b.op("i32.const", block.yes);
            b.op("i32.const", block.no);
            b.op("local.get", dispatch + 1);
            b.op("select");
          } else
            b.op("i32.const", block.yes);
          b.op("local.set", dispatch);
          b.op("br", 1);
        }
        b.op("end");
      }
      b.op("unreachable");
      b.op("end");
      function({f.params(), false}, 3, b);
    }
    WasmBody run;
    for (int i = SP; i <= PC; ++i) {
      run.op("i32.const", i == SP ? -1 : (i == STEPS && m.initialJump ? 1 : 0));
      run.op("global.set", i);
    }
    for (int addr = 0; addr < 3; ++addr) {
      run.op("i32.const", addr);
      run.op("i32.const", addr == 2 ? -1 : 0);
      run.op("i32.const", 0);
      run.op("call", STORE);
    }
    run.op("i32.const", 0);
    run.op("call", FIRST_FN + m.main);
    function({0, false}, 0, run);
    Bytes exports;
    uleb(exports, 1 + unsigned(globals.size()) - 1);
    auto exp = [&](const std::string& name, int kind, int idx) {
      str(exports, name);
      exports.push_back(static_cast<unsigned char>(kind));
      uleb(exports, unsigned(idx));
      wat << "  (export \"" << name << "\" (" << (kind == 3 ? "global" : "func") << ' ' << idx
          << "))\n";
    };
    exp("run", 0, FIRST_FN + int(m.funcs.size()));
    for (int i = STEPS; i <= PC; ++i) exp(globals[i], 3, i);
    wat << ")\n";
    if (!binary) {
      out << wat.str();
      return;
    }
    Bytes all = {0, 97, 115, 109, 1, 0, 0, 0};
    Bytes ts;
    uleb(ts, unsigned(types.size()));
    for (auto [params, result] : types) {
      ts.push_back(0x60);
      uleb(ts, unsigned(params));
      ts.insert(ts.end(), params, 0x7f);
      uleb(ts, result ? 1 : 0);
      if (result) ts.push_back(0x7f);
    }
    section(all, 1, ts);
    section(all, 2, imports);
    Bytes fs;
    uleb(fs, unsigned(decl.size()));
    for (int t : decl) uleb(fs, unsigned(t));
    section(all, 3, fs);
    section(all, 5, {1, 1, 4, 4});
    section(all, 6, gs);
    section(all, 7, exports);
    Bytes code;
    uleb(code, unsigned(bodies.size()));
    for (auto& b : bodies) {
      uleb(code, unsigned(b.size()));
      bytes(code, b);
    }
    section(all, 10, code);
    out.write(reinterpret_cast<const char*>(all.data()), std::streamsize(all.size()));
  }
};
}  // namespace
void emit_wasm(const Module& m, std::ostream& out, bool binary) {
  WasmModule{}.emit(m, out, binary);
}
}  // namespace pl0::backend::target
