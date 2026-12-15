#pragma once

#include <iosfwd>
#include <memory>
#include <string>
#include <vector>

namespace pl0::lsp {

/// PL/0 语言服务器（JSON-RPC 2.0 over stdio）。
/// 通过构造函数注入输入/输出流，便于进程内单元测试驱动。
class LspServer {
 public:
  LspServer(std::istream& input, std::ostream& output);
  ~LspServer();
  LspServer(const LspServer&) = delete;
  LspServer& operator=(const LspServer&) = delete;

  int run();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

/// 处理 `pl0 lsp` 子命令：把标准输入/输出设为二进制模式并运行服务器。
int run_lsp_command(const std::vector<std::string>& args);

}  // namespace pl0::lsp
