/*
 * 程序名：text.js
 * 所属模块：在线工作台（C 负责）
 * 功能：源程序位置的换算。pl0 报告诊断位置时，offset 和 col 都按 UTF-8 字节数算；
 *       JS 字符串的下标按 UTF-16 编码单元算。源程序里有中文时两者对不上
 *       （一个汉字 UTF-8 占 3 个字节，JS 里只占 1 个下标），这里换算成 JS 下标和列号。
 * 主要函数：byteOffsetToIndex  UTF-8 字节偏移 → JS 字符串下标
 *           columnOf           JS 下标 → 第几列（从 1 开始，一个汉字算一列）
 * 作者：刘通良（C）    日期：2026-12-15
 */

// UTF-8 字节偏移 offset 对应 text 里的第几个下标（offset 落在一个字的中间时取这个字的开头）
function byteOffsetToIndex(text, offset) {
  var bytes = 0;
  var k = 0;
  while (k < text.length) {
    var c = text.charCodeAt(k);
    var size = 3; // 汉字等
    var units = 1; // 这个字在 JS 里占几个下标
    if (c < 0x80) size = 1;
    else if (c < 0x800) size = 2;
    else if (c >= 0xd800 && c <= 0xdbff) { // 代理对（比如表情符号）：UTF-8 4 个字节，JS 里两个下标
      size = 4;
      units = 2;
    }
    if (bytes + size > offset) return k;
    bytes += size;
    k += units;
  }
  return text.length;
}

// 下标 index 在它那一行的第几列，从 1 开始
function columnOf(text, index) {
  var lineStart = text.lastIndexOf("\n", index - 1) + 1;
  return index - lineStart + 1;
}

if (typeof module !== "undefined") {
  module.exports = { byteOffsetToIndex: byteOffsetToIndex, columnOf: columnOf };
}
