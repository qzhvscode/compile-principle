/*
 * 程序名：file.js
 * 所属模块：在线工作台（C 负责）
 * 功能：源程序的新建、打开、保存、另存为，和一般的编辑器一样：
 *       1. 新建：清空编辑区，文件名是“未命名”；
 *       2. 打开：选一个本机的 .pl0 / .cm 文件读进来，按扩展名选语言，然后编译；
 *       3. 保存：打开过或保存过的文件直接写回去；新程序第一次保存时要起名字（另存为）；
 *       4. 换程序、关页面前，如果改过还没保存，先问要不要保存。
 *       Chrome、Edge 用浏览器自带的打开、保存对话框（File System Access API），能直接写回原文件；
 *       别的浏览器打开用 <input type="file">，保存时在页面里问文件名，再下载下来。
 * 主要函数：newFile / openFile / saveFile / saveFileAs  四个按钮
 *           guardUnsaved  改过没保存时先问一下，再做下一步
 *           showDialog    页面里的小对话框（起名字、问要不要保存）
 * 快捷键：Ctrl+S 保存，Ctrl+Shift+S 另存为，Ctrl+O 打开
 * 作者：刘通良（C）    日期：2026-12-15
 */

var CAN_PICK = typeof window.showSaveFilePicker === "function" && typeof window.showOpenFilePicker === "function";

// 当前编辑的文件：name 文件名，handle 浏览器给的文件句柄（能写回原文件），saved 上次打开或保存时的内容
var file = { name: "", handle: null, saved: "", untitled: false };

function extOfLang(lang) {
  return lang === "cminus" ? ".cm" : ".pl0";
}

function langOfName(name) {
  return /\.cm$/i.test(name) ? "cminus" : "pl0";
}

function isModified() {
  return byId("source").value !== file.saved;
}

// 源程序标题后面显示文件名，改过没保存加 *
function renderFileName() {
  byId("filename").textContent = file.name + (isModified() ? " *" : "");
}

function setFile(name, handle, saved, untitled) {
  file.name = name;
  file.handle = handle;
  file.saved = saved;
  file.untitled = untitled;
  renderFileName();
}

// ---------------- 页面里的小对话框 ----------------

/*
 * text 提示文字；value 不是 null 时显示一个输入框，初始内容是 value；
 * buttons 是 [{ label, value }]，第一个是默认按钮（输入框里按回车就是它）；
 * 关掉对话框后调用 done(按钮的 value, 输入框内容)，按 Esc 关掉时按钮的 value 是 ""。
 */
function showDialog(text, value, buttons, done) {
  var dialog = byId("dialog");
  var input = byId("dialog-input");
  byId("dialog-text").textContent = text;
  input.style.display = value === null ? "none" : "";
  input.value = value === null ? "" : value;
  var box = byId("dialog-buttons");
  box.innerHTML = "";
  for (var k = 0; k < buttons.length; k++) {
    var b = document.createElement("button");
    b.value = buttons[k].value;
    b.textContent = buttons[k].label;
    if (k === 0) b.className = "primary";
    box.appendChild(b);
  }
  dialog.returnValue = "";
  dialog.onclose = function () {
    done(dialog.returnValue, input.value);
  };
  dialog.showModal();
  if (value !== null) {
    input.focus();
    var dot = input.value.lastIndexOf("."); // 先选中扩展名前面的部分，直接打字就是改名
    input.setSelectionRange(0, dot > 0 ? dot : input.value.length);
  }
}

// 改过还没保存：问一下“保存 / 不保存 / 取消”，确定能往下走时调用 next
function guardUnsaved(next, cancel) {
  if (!isModified()) {
    next();
    return;
  }
  var buttons = [{ label: "保存", value: "save" }, { label: "不保存", value: "drop" }, { label: "取消", value: "" }];
  showDialog("“" + file.name + "”改过还没保存。", null, buttons, function (choice) {
    if (choice === "save") saveFile(next, cancel);
    else if (choice === "drop") next();
    else if (cancel) cancel();
  });
}

// ---------------- 新建、打开 ----------------

// 把一段程序放进编辑区，从头显示
function putSource(text) {
  var src = byId("source");
  src.value = text;
  src.scrollTop = 0;
  src.scrollLeft = 0;
  src.setSelectionRange(0, 0);
}

function newFile() {
  guardUnsaved(function () {
    stopPlay();
    app.request++; // 还在路上的编译结果作废
    app.compiling = false;
    putSource("");
    byId("example").value = "";
    app.exampleValue = "";
    byId("input").value = "";
    app.model = null;
    app.run = null;
    app.links = null;
    app.execLine = 0;
    app.dirty = true;
    showDiagnostics([], [], "");
    clearPanels();
    renderBackdrop();
    setStatus("");
    setFile("未命名" + extOfLang(byId("lang").value), null, "", true);
    byId("source").focus();
  });
}

// 读进来一个文件：按扩展名选语言，编译
function loadText(name, handle, text) {
  putSource(text);
  byId("example").value = "";
  app.exampleValue = "";
  byId("input").value = "";
  byId("lang").value = langOfName(name);
  setFile(name, handle, text, false);
  compileAndRun();
}

function openFile() {
  guardUnsaved(function () {
    if (!CAN_PICK) {
      byId("file-input").click(); // 选好以后在 onFileChosen 里读
      return;
    }
    var types = [{ description: "PL/0、C− 程序", accept: { "text/plain": [".pl0", ".cm", ".txt"] } }];
    window.showOpenFilePicker({ types: types, multiple: false }).then(function (handles) {
      var handle = handles[0];
      return handle.getFile().then(function (f) {
        return f.text().then(function (text) {
          loadText(f.name, handle, text);
        });
      });
    }).catch(function (e) {
      if (e.name !== "AbortError") setStatus("打开失败：" + e.message, true);
    });
  });
}

// 不支持 showOpenFilePicker 的浏览器：<input type="file"> 选好了文件
function onFileChosen() {
  var input = byId("file-input");
  if (!input.files.length) return;
  var f = input.files[0];
  input.value = ""; // 清掉，下次选同一个文件也能触发
  f.text().then(function (text) {
    loadText(f.name, null, text);
  });
}

// ---------------- 保存、另存为 ----------------

// 文件名里不能有的字符去掉；没写扩展名就按语言补上
function cleanName(name) {
  name = name.replace(/[\\/:*?"<>|]/g, "").trim();
  if (name === "") return "";
  if (name.indexOf(".") < 0) name += extOfLang(byId("lang").value);
  return name;
}

// 保存成功以后：记下文件名；扩展名和语言对不上时，换语言重新编译
function afterSave(name, handle, text) {
  setFile(name, handle, text, false);
  setStatus("已保存 " + name);
  var lang = langOfName(name);
  if (lang !== byId("lang").value) {
    byId("lang").value = lang;
    compileAndRun();
  }
}

function writeHandle(handle, text) {
  return handle.createWritable().then(function (w) {
    return w.write(text).then(function () {
      return w.close();
    });
  });
}

// 下载一个文本文件（不支持 showSaveFilePicker 的浏览器用）
function downloadText(name, text) {
  var blob = new Blob([text], { type: "text/plain" });
  var link = document.createElement("a");
  link.href = URL.createObjectURL(blob);
  link.download = name;
  document.body.appendChild(link);
  link.click();
  document.body.removeChild(link);
  setTimeout(function () {
    URL.revokeObjectURL(link.href);
  }, 1000);
}

// 保存：有文件句柄就写回原文件，否则另存为。保存成功调用 next，取消或失败调用 cancel
function saveFile(next, cancel) {
  var text = byId("source").value;
  if (!file.handle) {
    saveFileAs(next, cancel);
    return;
  }
  writeHandle(file.handle, text).then(function () {
    afterSave(file.handle.name, file.handle, text);
    if (next) next();
  }).catch(function (e) {
    if (e.name !== "AbortError") setStatus("保存失败：" + e.message, true);
    if (cancel) cancel();
  });
}

// 另存为：要求起名字
function saveFileAs(next, cancel) {
  var text = byId("source").value;
  var lang = byId("lang").value;
  var suggested = file.name || "未命名" + extOfLang(lang);
  if (CAN_PICK) { // 浏览器自带的保存对话框：选位置、起名字
    var pl0 = { description: "PL/0 程序", accept: { "text/plain": [".pl0"] } };
    var cm = { description: "C− 程序", accept: { "text/plain": [".cm"] } };
    window.showSaveFilePicker({ suggestedName: suggested, types: lang === "cminus" ? [cm, pl0] : [pl0, cm] })
      .then(function (handle) {
        return writeHandle(handle, text).then(function () {
          afterSave(handle.name, handle, text);
          if (next) next();
        });
      }).catch(function (e) {
        if (e.name !== "AbortError") setStatus("保存失败：" + e.message, true);
        if (cancel) cancel();
      });
    return;
  }
  // 别的浏览器：页面里问文件名，然后下载（存到浏览器的下载目录）
  var buttons = [{ label: "保存", value: "ok" }, { label: "取消", value: "" }];
  showDialog("文件名", suggested, buttons, function (choice, name) {
    name = cleanName(name);
    if (choice !== "ok" || name === "") {
      if (cancel) cancel();
      return;
    }
    downloadText(name, text);
    afterSave(name, null, text);
    if (next) next();
  });
}

// ---------------- 初始化 ----------------

function initFile() {
  byId("btn-new").onclick = newFile;
  byId("btn-open").onclick = openFile;
  byId("btn-save").onclick = function () { saveFile(null, null); };
  byId("btn-saveas").onclick = function () { saveFileAs(null, null); };
  byId("file-input").onchange = onFileChosen;
  byId("source").addEventListener("input", renderFileName);
  document.addEventListener("keydown", function (e) {
    if (!e.ctrlKey || byId("dialog").open) return;
    var key = e.key.toLowerCase();
    if (key === "s" && e.shiftKey) saveFileAs(null, null);
    else if (key === "s") saveFile(null, null);
    else if (key === "o") openFile();
    else return;
    e.preventDefault();
  });
  // 关页面或刷新时，改过没保存让浏览器提醒一下
  window.addEventListener("beforeunload", function (e) {
    if (isModified()) {
      e.preventDefault();
      e.returnValue = "";
    }
  });
}
