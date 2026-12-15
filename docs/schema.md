# JSON 导出格式

> 状态 **草案 v1**，对应[公共契约 §10](contracts.md#10-json-导出格式)。

`pl0 dump --what=... --json` 返回一个 UTF-8 JSON 对象，包含整数 `version: 1`、字符串 `profile`（`basic` 或 `advanced`）及请求的顶层键。请求的视图无记录时为 `[]`，未请求的键省略。以下各表的字段均必填，标记可空的字段用 `null`。所有编号、偏移和计数用 JSON 整数。产物的 `prov` 为本次编译的溯源编号，0 表示未登记。位置统一为 `{"line":1,"col":1,"offset":0}`，范围统一为 `{"file":0,"begin":位置,"end":位置}`，单位及边界见[公共契约 §1](contracts.md#1-源码位置)。

## tokens

按源码顺序的数组，包含 EOF。

| 字段 | 类型及含义 |
|---|---|
| `kind`, `name` | 整数种别码与 `token_kind_name` 字符串 |
| `lexeme`, `value` | 原文字符串与整数词法属性。标识符为 NameId，整数为字面量属性，其余为 0 |
| `range`, `prov` | 单词范围及溯源编号 |

## events

请求此视图须开启 `record_events`，否则导出抛出 `std::invalid_argument`。按规范事件顺序排列。即使没有请求 `tokens`，单词下标仍按同一次编译的完整词法序列计数。

| 字段 | 类型及含义 |
|---|---|
| `seq` | 自 0 递增的事件序号 |
| `kind` | 字符串 `Token`、`Enter`、`Exit`、`Action`、`Error` |
| `id` | Token 为 0，Enter/Exit 为 `NontermId` 的数值（1–35），Action 为动作编号，Error 为诊断编号 |
| `token` | Token 在词法序列中的 0 起下标，其余为 null |
| `range`, `prov` | 事件区间及溯源编号 |

## symtab

按 SymId 排序的数组。名字表和声明表使用独立编号。

| 字段 | 类型及含义 |
|---|---|
| `id`, `name_id`, `name` | 符号下标、词法名字下标（未绑定为 null）、名字字符串 |
| `kind` | `Const`、`Var`、`Param`、`RefParam`、`Proc`、`Func`、`Array` |
| `scope`, `level` | 所属过程的 SymId（主程序合成符号本身为 null），声明层数 |
| `offset`, `value` | 相对帧偏移与常量值。不适用于该种别时各自为 null |
| `entry`, `frame_size`, `params` | 入口标记（未分配为 null）、帧大小（未确定为 null）、按声明顺序的形参 SymId 数组。非过程及非函数前两项为 null，形参数组为空 |
| `use` | 对象 `{references, reads, calls, assigned}`，前三者为计数，assigned 为布尔值 |
| `array` | 非数组为 null，数组预留对象 `{dimensions, element_size}`，每维为 `{lower, upper}` |
| `decl`, `prov` | 声明范围及溯源编号 |
| `hidden` | 布尔值，标记重复或受损过程头生成的恢复符号。此项保留归档下标，xref 不收录该项 |

## xref

按 SymId 排列的数组，每个用户声明一条，包括零次引用的声明。只收录成功绑定的引用，组内按文件和偏移排序。

| 字段 | 类型及含义 |
|---|---|
| `symbol`, `name_id`, `name`, `kind` | 声明的 SymId、NameId、拼写和种类 |
| `level`, `offset`, `decl`, `prov` | 声明层、相对帧偏移（可空）、声明范围和溯源编号 |
| `references` | 引用数组。每项含 `range`、`prov`、`use`（`read`、`write` 或 `call`）和 `level_diff`（引用层减声明层） |

## quad

按 `Module.functions` 顺序排列的数组，每组含 `proc`（过程 SymId，主程序为 0）、`level`（过程体层数）、`prov`（该函数的登记号，可为 0）及 `code` 数组。

| `code` 项字段 | 类型及含义 |
|---|---|
| `index`, `op` | 当前函数内下标与整数 QOp 编号（见 `quad.hpp`） |
| `a1`, `a2`, `res` | 操作数对象 `{kind, value}`。kind 为 `None`、`Const`、`Sym`、`Temp`、`Label` 或 `QuadIndex`。None 用 0，其余按种类解释整数 |
| `prov` | 四元式溯源编号，源位置由溯源记录查得 |

## backpatch

按原语调用时间排列的数组。链中的整数始终是 `proc` 所在函数内的四元式下标。账本对应优化前的四元式。编译结果无 `Module` 时输出空数组。

| 字段 | 类型及含义 |
|---|---|
| `seq`, `op`, `proc`, `prov` | 0 起序号、`makelist` / `merge` / `backpatch`、过程 SymId 与溯源编号 |
| `inputs` | 输入链数组。makelist 为空，merge 有两条，backpatch 有一条 |
| `sites` | 操作涉及的下标序列。makelist 为单元素，merge 为按首次出现顺序去重的拼接结果，backpatch 为改写位置 |
| `target` | backpatch 的目标下标，其余为 null |
| `changes` | backpatch 每项为 `{index, before, after}`，before/after 为 quad 操作数对象，分别为 None 与 QuadIndex。其他操作为空数组 |

## prov

按 ProvId 升序排列的溯源记录数组。各视图中的非零 `prov` 引用此数组中的记录编号。

| 字段 | 类型及含义 |
|---|---|
| `id` | 从 1 连续分配的整数编号 |
| `stage` | 小写阶段名，取 `source`、`token`、`parse`、`symbol`、`quad`、`opt`、`pcode`、`wasm`、`run` |
| `range` | 源码区间对象，未登记区间为 null |
| `parents` | 按首次出现顺序去重的直接父节点编号数组，编号均小于本记录编号。无父节点为 [] |

`cfg`、`dag`、`pcode`、`trace` 与 `diagnostics` 视图留待相应契约定义。

## triples

按函数排列，每组含整数 `proc`、`level` 和 `code` 数组。所有下标在当前函数内从 0 起。

| 字段 | 类型及含义 |
|---|---|
| `index`, `op` | 三元式下标、课件运算符字符串 |
| `args` | 两个 `{kind,value}` 对象。种类为 `None`、`Const`、`Sym`、`Ref`、`Target`。None 用 0，Ref 指向产生值的三元式，Target 指向目标四元式的第一条三元式 |
| `quad`, `temp` | 来源四元式下标、原临时量编号（无临时量时为 null） |

关系跳转表示为比较后接 `jt`，两条归到同一个来源四元式。条件假跳为 `jf`，无条件跳为 `j`。

## indirect_triples

每组含 `proc`、`level`、`table`、`order`、`origins`。`table` 项沿用 triples 的字段，`index` 与 Ref 指向表下标，Target 仍指向执行位置。`order` 是按执行顺序排列的表下标数组，保留每次出现。`origins` 与 `order` 一一对应，每项包含 `quad`、`temp` 与两个 `refs`（该次出现的原 Ref 执行下标，其余为 null），可据此还原编号和引用关系。

## postfix

每组含 `proc`、`level` 和 `code`。每个 code 项含 `index`（组序号）、`quad`（组首四元式下标）、`op`（语句组的结束操作）和 `args`（完整后缀词序列）。词为 `{kind,value}`，操作符使用 kind `Op` 和字符串值，其他词沿用 triples 的整数参数种类，Target 指向组首四元式下标。

## backpatch_bottom_up

仅 `advanced` 档位开放。数组字段沿用 `backpatch`，按自底向上的标记与归约顺序排列。该路径的 `prov` 为 0，跳转位置与同一过程的 `quad` 关联。无可用结果时为空数组。

## reductions

仅 `advanced` 档位开放。数组按归约发生顺序排列，无可用结果时为空数组。

| 字段 | 类型及含义 |
|---|---|
| `seq` | 从 0 起的归约序号 |
| `rule` | 非终结符名称 |
| `stack_before`, `stack_after` | 弹出右部前、压入综合属性后的语义栈高度 |
| `actions` | 当前右部显式动作名数组，保留 `@` 前缀并按右部排列 |
| `range` | Exit 事件锚点 |

在 `basic` 档位请求上述任一视图将抛出 `std::invalid_argument`。两档共有视图的值逐字节一致，外层 `profile` 仍标识所选档位。

## parse_tree

两档共有，须开启 `record_events`。数组按节点 id 顺序排列，空事件流、错误恢复或不符合规范产生式的事件流输出空数组。节点字段均必填。

| 字段 | 类型及含义 |
|---|---|
| `id`, `parent`, `children` | 0 起节点号、父节点号（根为 null）、按产生式右部顺序排列的子节点号 |
| `kind` | `Rule`、`Token` 或 `Marker` |
| `rule`, `token_kind`, `action` | 分别为规则名、词法种别名、含 @ 的动作名，非对应种类为 null |
| `token`, `lexeme` | 词法下标和原文，非 Token 为 null，EOF 词素为空字符串 |
| `range` | 规则范围取 Enter 与 Exit 的锚点，叶子取事件范围 |

ε 规则保留为无子节点的 Rule。词法下标指向此次扫描序列，`tokens` 视图由 A 提供。

## ast

两档共有，须开启 `record_events`。数组按节点 id 升序排列，从 `parent:null` 定位根，访问顺序由 `children` 指定。具体分析树不可用时输出空数组。

| 字段 | 类型及含义 |
|---|---|
| `id`, `parent`, `children` | 节点号、可空父节点号、语义子节点号数组 |
| `kind` | Program、Proc、Const、Var、Param、Block、Compound、Assign、If、While、Call、Read、Write、Binary、Neg、Odd、Compare、Name 或 Number |
| `text` | Name/Number 的源码词素、Binary/Compare 的操作符，其余为 null |
| `sym` | Name 在对应声明或引用区间绑定的 SymId，未绑定或非 Name 时为 null |
| `range` | 对应源码范围，Name/Number 保留单词的精确范围 |

Program 的子项为名称和块。Proc 的子项为名称、形参和块。块依次含声明与语句体。Assign 含左值和右值，If 含条件、真支和可选假支，While 含条件与循环体，Call 含过程名与实参。二元运算按源语言的优先级和左结合规则归组。

## annotated_tree

仅 `advanced` 档位开放，须开启 `record_events`。有可用归约结果时输出对象 `{nodes,attributes}`，`nodes` 与 `parse_tree` 相同，每条属性通过 `node` 挂载到节点。无可用结果时输出空数组。

## attribute_graph

仅 `advanced` 档位开放，须开启 `record_events`。有可用归约结果时输出对象 `{attributes,edges}`，无可用结果时输出空数组。两种属性视图共用以下实例字段。

| 字段 | 类型及含义 |
|---|---|
| `id`, `node` | 从 0 起的属性实例号和具体分析树节点号。实例按求值顺序排列 |
| `name`, `value` | 属性名和格式化文本值，包括 place、op、inh、offset、nextlist、truelist、falselist、first、M.quad、N.nextlist。回填后的链另存为 patched.* 实例 |

| edges 项字段 | 类型及含义 |
|---|---|
| `from`, `to` | 源和目标属性实例号，均满足 `from < to` |
| `rule`, `is_backpatch` | 语义规则文本与回填标记 |
| `patch` | 依赖边为 null。回填边为对象 `{seq,proc,target,sites}`，与 `backpatch_bottom_up` 中同序号的实际回填操作一一对应 |

回填边从目标地址属性指向回填后的链实例，链的原状态也以一条普通依赖边连接到该实例。两个视图在 `basic` 请求时抛出需要 `advanced` 的 `std::invalid_argument`。任一档位在缺少事件录制时请求其已开放的树或属性视图，均抛出需要 `record_events` 的 `std::invalid_argument`。

## explain

按位置讲解仅在 `advanced` 且开启 `record_events` 时可用。外层为 `{"version":1,"profile":"advanced","explain":{...}}`。错误码目录独立于按位置讲解，两档均可使用。下表中的数组没有记录时用空数组，可空对象或下标没有记录时用 null。

| 字段 | 类型及含义 |
|---|---|
| `query` | 位置对象 `{line,col,offset}`。行列从 1 起，列和偏移按字节计算。能由同一行的词法位置推算时返回字节偏移，否则为 0 |
| `token` | 命中的词法下标，可空。先匹配同一文件左闭右开区间。空白或注释回退到同一行左侧最近单词，并追加说明。超出 EOF 或左侧无单词时仅返回覆盖位置的诊断，EOF 不参与匹配 |
| `syntax_path` | 从根到命中 Token 的事件栈快照，项为 `{rule,range}`。规则名为字符串，范围来自 Enter/Exit，未闭合时截至已消费的词。错误恢复的 Error 事件不抹去路径 |
| `ast_path` | 按根至叶排列的 AST 节点号。查询点优先，空白回退使用命中单词的位置。AST 缺失时为空 |
| `symbol` | 可空。字段为 `{id,name,kind,level,offset,value,decl,use}`，种类与用量同 symtab，偏移、常量值分别可空。标识符先匹配声明，再匹配引用。经检查已绑定但用途非法时，可附声明信息 |
| `reference` | 可空，成功引用时为 `{range,use,level_diff,prov}`，与 xref 引用项一致 |
| `quads` | 按 `(proc,index)` 排序的数组，每项为 `{proc,index,text,prov,relation,patches}`。text 为四元式文本，relation 为 token 溯源可达的 direct 或最内层语句覆盖四元式锚点的 statement，direct 优先且只入表一次。尾部零宽动作算在所属语句；patches 是同过程的 sites 或 inputs 中含该下标的账本序号，排序去重 |
| `downstream` | 按 `(stage,index,from_registry)` 排序去重的数组，项为 `{stage,index,text,quad_prov,line,from_registry}`。stage 为 pcode 或 run，line 可空。仅关联已选中的四元式。外部指令和步号的 from_registry 为 false，注册表登记号为 true，两套编号互不覆盖。调用方可为同一登记号补充 true 明细，优先于自动占位。自动记录以登记号作为 index，阶段名作为 text，行号沿溯源区间取得 |
| `diags` | 按原始上报顺序列出覆盖查询点或与命中 Token 重叠的诊断，零宽诊断在锚点命中。项含 `{code,severity,range,message,message_en,notes,fixes,catalog}`。severity 为 note/warning/error/fatal，notes 为字符串数组，fixes 为 `{range,replacement}` 数组，catalog 为 `{rule,title,example,hint}` 或 null |
| `notes` | 字符串数组，位置回退时记录“按左侧最近单词解释” |

## quiz

自测 JSON 为 `{"version":1,"profile":"basic","quiz":{...}}`，profile 为实际档位。quiz 含无符号 64 位整数 `seed`、题目数组 `questions`。需要在 JavaScript 精确保留大于安全整数上界的种子时，应使用无损 JSON 读取。`keys` 仅在明确请求答案时输出。

| questions 项字段 | 类型及含义 |
|---|---|
| `id` | 字符串 `<kind>-<16 位十六进制哈希>`。用题型与编译证据主键生成，与 seed 无关 |
| `kind` | level_diff、frame_layout、backpatch_target、backpatch_order、postfix、triples、indirect_order、semantic_rule、attribute_value、attribute_dependency、explain_chain |
| `chapter`, `difficulty` | 课件章节，难度整数 1–3 |
| `prompt`, `excerpt` | 题干和题面材料，均为字符串 |
| `form` | single、multiple、integer、sequence 或 text |
| `choices` | `{id,text}` 数组，id 使用 A 起的大写字母，无选项时为空 |
| `evidence` | `{view,keys,ranges,prov}` 数组。view 为目标视图名，keys 为证据定位键字符串数组，ranges 为源码区间数组，prov 为编译内溯源编号数组 |

keys 项为 `{question,answer,explanation}`。question 关联题目 id，answer 是字符串数组，选择题和带选项的排序题使用选项 id，无选项的顺序题使用下标文本，填空题使用整数或文本。explanation 为中文解析。未请求答案时，题面与证据中均无答案和解析字段。

## grade

判题 JSON 为 `{"version":1,"profile":"basic","grade":[...]}`，profile 为实际档位。数组顺序和题序一致。

| 字段 | 类型及含义 |
|---|---|
| `question`, `correct` | 题目 id 与布尔判定 |
| `expected`, `given` | 标准答案和提交内容的字符串数组，缺答时 given 为空 |
| `first_mismatch` | 顺序题首个不匹配的 0 起位置，包括截断位置。其余情况为 null |
| `explanation`, `evidence` | 解析字符串及与题目相同的证据数组 |

整数按有符号十进制值判断。选项和排序元素忽略首尾空白和 ASCII 大小写，多选按去重集合比较。文本归并连续空白和 ASCII 大小写，允许用题中实际绑定的 sN 代替源码名称。

## handcheck

手算核对 JSON 为 `{"version":1,"profile":"basic","handcheck":{...}}`，`profile` 为实际档位。内置九类核对项：`quad`、`backpatch`（默认自顶向下；自底向上仅限 `advanced`）、`symtab`、`xref`、`frame`、`forms`，以及文法核对 `first_follow`、`select`、`ll1_table`。文法核对均为 `basic` 档位，不依赖编译产物中的四元式，证据视图固定为 `grammar`。

| handcheck 顶层字段 | 类型及含义 |
|---|---|
| `total`, `ok_count` | 核对总项数与通过项数 |
| `passed` | 布尔值，当且仅当 `ok_count == total` 时为 true |
| `first_error` | 首处错误项的 `item` 标识，全对时为 null |
| `items` | 按核对顺序排列的逐项结果数组 |

| items 项字段 | 类型及含义 |
|---|---|
| `item` | 项标识，如 `quad:4#1`、`backpatch#0`、`symtab:5`、`xref:4@7:21`、`frame:4#3`、`postfix#0` |
| `status` | `ok`、`mismatch`、`missing` 或 `extra` |
| `expected`, `given` | 期望内容与提交内容文本。`extra` 时 `expected` 为空串，`missing` 时 `given` 为空串 |
| `explanation` | 中文核对结论与纠错提示 |
| `evidence` | 与 `quiz` 相同的 `{view,keys,ranges,prov}` 数组 |

宽容规则：允许通过 `--base` 或首条编号自动识别 `100` / `99+` 起始编号并同步换算跳转目标与回填下标；临时量允许改名但必须满足严格一一对应（双射），不得将两个不同程序临时量映射到同一学生临时量；四元式操作符按别名表等价（如 `j<`/`JLt`/`<`、`:=`/`Assign`、`j`/`Jmp`、`jz`/`jf`/`Jz`、`+`/`Add`、`-`/`Sub`（一元负号上下文对应 `Neg`）、`*`/`Mul`、`/`/`Div`）；标识符同时接受源码真实名称与对应 `sN`。四元式条数、顺序、操作数语义、换算后目标、回填顺序、偏移、层差与帧大小均须严格匹配。

文法核对（`first_follow` / `select` / `ll1_table`）使用内嵌严格文法 `grammar::strict_grammar()`，不依赖工作目录或环境变量；按行解析，忽略空行及 `#`、`//` 开头的注释行，兼容 CRLF 与 UTF-8 BOM；同一集合内重复元素去重且不判错，仅在 `explanation` 中提示“重复写了 x”。终结符可带或不带单引号，`IDENT` 接受 `id`/`ident`/`identifier`，`INTEGER` 接受 `num`/`number`/`integer`（均大小写不敏感），`EOF` 接受 `EOF`/`$`/`#`，`ε` 接受 `ε`/`eps`/`epsilon`/`@`/`''`；非终结符名区分大小写。`item` 形如 `FIRST(Block)`、`FOLLOW(Block)`、`SELECT(#12)`、`M[ElseOpt, else]`、`冲突数`，`expected` 为种别码升序且 `ε` 置末的规范集合；缺失项为 `missing`，未知非终结符、越界编号、未知终结符与填写空格子为 `extra`，无法解析的行为 `mismatch` 且 `item` 为 `第 N 行`、`explanation` 以 `格式错误：` 开头并附正确示例。三项说明如下：

- `first_follow`：行格式 `FIRST(X) = {a, b, ε}` 或 `FOLLOW(X) = {a, $}`，花括号可省、逗号或空白分隔，也接受 `FIRST X: a b` 简写；规范答案为 35 个非终结符各一条 `FIRST` 与一条 `FOLLOW`（共 70 项），`FIRST` 在可空时含 `ε`，`FOLLOW` 含 `EOF` 且写 `ε` 判 `mismatch`；支持 `%only FIRST`、`%only FOLLOW` 或 `%only Block, Exp` 过滤范围。证据键为 `first:X` / `follow:X`。
- `select`：行格式 `SELECT(#12) = {...}` 或 `SELECT(VarTail -> ',' VarItem VarTail) = {...}`；产生式编号从 1 起（即 `productions()` 下标 + 1，共 69 条），按右部匹配时忽略 `@动作` 并规范化 `ε` 与空白，须唯一匹配；规范答案为 69 条产生式的 `select(p)`，不含 `ε`，右部可空漏并 `FOLLOW(左部)` 时给出提示；支持 `%only #3, #12`。证据键为 `select:#k`。
- `ll1_table`：行格式 `M[X, a] = #k` 或 `M[X, a] = X -> α`，冲突格写 `M[ElseOpt, else] = #k | #m`（顺序不限，允许尾随 `（冲突）` 或 `conflict` 注释）；规范答案为全部非空格子（`LL1Table::entry() >= 0`）并把冲突格补全为两条候选，末尾附加一项 `item` 为 `冲突数`（期望 `"1"`，用 `%conflicts 1` 作答）；支持 `%rows Statement, ElseOpt` 仅核对指定行。证据键为 `ll1:X,a`（冲突数为 `ll1:conflicts`）。
