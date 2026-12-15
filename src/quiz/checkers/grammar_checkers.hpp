#pragma once

// src/quiz/checkers/grammar_checkers.hpp —— 文法手算核对插件（first_follow / select / ll1_table）。
//
// 三个核对器都以 grammar::Grammar 为唯一事实来源，核心核对函数只依赖
// const grammar::Grammar&，与文法来源解耦；插件注册时直接使用内嵌严格文法
// grammar::strict_grammar()（定义在 src/grammar/syntax_error.hpp），任意目录可用。
// 渲染函数输出规范答案文本，供单测和命令行示例复用。

#include <string>
#include <string_view>

#include "../../grammar/grammar.hpp"
#include "../../grammar/ll1.hpp"
#include "../handcheck.hpp"

namespace pl0::quiz {

/// 在注册表里登记 first_follow、select、ll1_table 三个内置核对器。
/// 必须由 CheckerRegistry 构造函数显式调用（pl0core 是静态库，禁止依赖静态自注册）。
void register_grammar_checkers(CheckerRegistry& registry);

/// 规范答案文本：35 条 FIRST + 35 条 FOLLOW，共 70 行。
std::string render_first_follow(const grammar::Grammar& grammar);
/// 规范答案文本：69 条 SELECT，编号从 1 起（productions() 下标 + 1）。
std::string render_select(const grammar::Grammar& grammar);
/// 规范答案文本：全部非空格子（冲突格写两条候选），末尾附 %conflicts 行。
std::string render_ll1_table(const grammar::Grammar& grammar);

/// 核心核对函数：与文法加载解耦，返回未 finish 的报告（profile = Basic）。
HandcheckReport check_first_follow(std::string_view answer, const grammar::Grammar& grammar);
HandcheckReport check_select(std::string_view answer, const grammar::Grammar& grammar);
HandcheckReport check_ll1_table(std::string_view answer, const grammar::Grammar& grammar);

}  // namespace pl0::quiz
