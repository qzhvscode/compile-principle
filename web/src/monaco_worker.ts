/**
 * 程序名：monaco_worker.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：Monaco Editor 0.58 通用编辑 Worker 入口，由 build.mjs 单独打包为文本并内联至离线 HTML，
 *       运行时通过 Blob URL 启动，满足 file:// 离线零外链要求。
 */
import "monaco-editor/editor/editor.worker.js";
