#pragma once

// src/grammar/railroad.hpp —— 文法铁路图（语法图）EBNF 还原与纯 SVG 生成器。
//
// 从内嵌或外部 Grammar 对象自动识别右递归（*Tail）与可选（*Opt）辅助规则，
// 还原为课程设计大纲 EBNF 的重复环 { ... } 与可选旁路 [ ... ]，
// 输出零外部依赖、完全确定性、黑白打印友好的独立 SVG 与总览 SVG。

#include <filesystem>
#include <string>
#include <vector>

#include "grammar.hpp"

namespace pl0::grammar {

/// 单个非终结符对应的铁路图及覆盖元数据。
struct RailroadDiagram {
  std::uint16_t nonterm_id = 0;                 ///< 对应 Grammar 中的 NontermId
  std::string name;                             ///< 非终结符名
  std::string ebnf_text;                        ///< 还原后的 EBNF 表达式文本
  std::string svg;                              ///< 完整独立的 UTF-8 LF SVG 文档
  std::vector<std::string> collapsed_rules;     ///< 在本图中折叠展开的辅助非终结符
  std::vector<std::string> terminals_rendered;  ///< 图中实际渲染出的终结符标签
  std::vector<std::string> nonterms_rendered;   ///< 图中实际渲染出的非终结符标签
  bool has_loop = false;                        ///< 是否包含 EBNF 重复环路
  bool has_optional = false;                    ///< 是否包含 EBNF 可选旁路
  bool is_core_rule = false;                    ///< 是否属于大纲核心主语法构型
  int width = 0;                                ///< SVG 视图宽度（像素）
  int height = 0;                               ///< SVG 视图高度（像素）
};

/// 整套文法的铁路图产物集合。
struct RailroadCollection {
  std::vector<RailroadDiagram> diagrams;  ///< 按 Grammar::nonterminals() 顺序排列
  std::string overview_svg;               ///< 核心主语法构型合并总览 SVG
  std::string index_markdown;             ///< 确定性索引清单（Markdown）
};

/// 根据给定文法生成全部非终结符的铁路图及核心构型总览。
RailroadCollection build_railroad_collection(const Grammar& grammar);

/// 将铁路图集合写出到目标目录（不存在时自动创建），全部文件采用 UTF-8 LF 二进制写出。
bool write_railroad_directory(const RailroadCollection& collection,
                              const std::filesystem::path& out_dir,
                              std::string& error);

}  // namespace pl0::grammar
