#pragma once

#include <span>
#include <string>
#include <vector>

#include "symbol_table.hpp"

namespace pl0::sema {

std::string symtab_json(const SymbolTable& table);
/// 两个视图按 SymId 索引，长度相同。
std::string symtab_json(std::span<const Symbol> symbols, const std::vector<bool>& hidden);
/// 输入为 SymbolTable::xref() 生成的有序归档。
std::string xref_json(std::span<const XrefEntry> xref);

}  // namespace pl0::sema
