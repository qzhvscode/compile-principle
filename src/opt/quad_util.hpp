/*
 * 程序名：quad_util.hpp
 * 所属模块：代码优化（C 负责）
 * 功能：各个优化 pass 都要用的小函数——判断四元式是哪一类、把操作数换成单元或常数、
 *       按 32 位整数做常量运算、写优化备注。
 * 主要内容：结构体 Var（可以被赋值的单元）；函数 as_var、constant_of、fold、holds、
 *           quad_text、add_remark、nop_of、has_extended_quads
 * 作者：刘通良（C）    日期：2026-12-14
 */
#pragma once

#include <string>
#include <vector>

#include "pl0/opt.hpp"
#include "pl0/quad.hpp"

namespace pl0::opt {

bool is_conditional(QOp op);   // j=、j<>、j<、j<=、j>、j>=、jz
bool is_jump(QOp op);          // j 或者条件跳转
bool is_binary(QOp op);        // +、-、*、/、mod
bool is_arith(QOp op);         // 双目运算再加 neg、odd，都会算出一个结果
std::string qop_name(QOp op);  // "+"、"j<" 这样的写法

// 扩展操作（数组、地址、间接访问、函数返回值，PL/0 本身用不到）：
// retval、loadidx、storeidx、addr、loadind、storeind
bool is_extended_op(QOp op);
// 扩展操作，或者带返回值的 call
bool is_extended_quad(const Quad& q);
// 过程里第一条扩展四元式的下标放进 index，返回 true；没有就返回 false
bool first_extended_quad(const Function& f, std::size_t& index);
// 过程里有没有扩展四元式。有的话各个 pass 都跳过这个过程（保守处理，见 docs/contracts.md §6）
bool has_extended_quads(const Function& f);

// 可以被赋值的单元：临时量 t0、t1……，或者变量、形参
struct Var {
  bool temp = false;   // true 是临时量，false 是变量或形参
  long long id = 0;    // 临时量的编号，或者变量在符号表里的下标
  bool operator<(const Var& other) const;   // 放进 set、map 要用
  bool operator==(const Var& other) const;
};

// 操作数是临时量、变量或形参时，把它存到 v 里，返回 true；常数、const 常量、过程名返回 false
bool as_var(const Module& m, const Operand& x, Var& v);
Operand to_operand(const Var& v);

std::string operand_name(const Module& m, const Operand& x);  // 变量用源程序里的名字，临时量是 t0……
std::string var_name(const Module& m, const Var& v);
std::string quad_text(const Module& m, const Quad& q);  // "(+, x, 1, t0)"

// 只保留低 32 位（补码回绕）
int wrap32(long long v);
// 按 docs/language-spec.md 第 5 节算 a op b，单目运算不看 b。
// 除数是 0 时返回 false：编译时不算，留到运行时报错
bool fold(QOp op, int a, int b, int& result);
// 两个操作数都是常数时，条件跳转是否成立（jz 只看 a 是不是 0）
bool holds(QOp op, int a, int b);
// 操作数是 32 位范围内的数或者 const 常量时，把值存到 value 里，返回 true
bool constant_of(const Module& m, const Operand& x, int& value);

// 删除四元式时先换成 nop（保留溯源编号），最后由 compact 统一压缩
Quad nop_of(const Quad& q);

// 给第 i 条四元式记一条备注
void add_remark(std::vector<Remark>& remarks, const char* pass, RemarkKind kind,
                const Function& f, std::size_t i, const std::string& message);

}  // namespace pl0::opt
