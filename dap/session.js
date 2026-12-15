'use strict';

const {spawn} = require('node:child_process');
const readline = require('node:readline');

class Session {
  constructor(binary, program, input = [], mode = 'chain', cwd, optimize = false) {
    const args = ['session', program, '--input=' + input.join(',')];
    if (optimize) args.push('-O2');
    if (mode === 'display') args.push('--nonlocal=display');
    this.child = spawn(binary, args, {cwd, windowsHide: true, stdio: ['pipe', 'pipe', 'pipe']});
    this.pending = [];
    this.stderr = '';
    const lines = readline.createInterface({input: this.child.stdout});
    lines.on('line', line => {
      const request = this.pending.shift();
      if (!request) return;
      try { request.resolve(JSON.parse(line)); }
      catch { request.reject(new Error('无法读取 VM 会话输出：' + line.slice(0, 150))); }
    });
    this.child.stderr.on('data', data => { this.stderr = (this.stderr + data).slice(-2000); });
    const stop = err => {
      this.error = err;
      for (const req of this.pending.splice(0)) req.reject(err);
    };
    this.child.stdin.on('error', stop);
    this.child.on('error', stop);
    this.child.on('close', code => stop(new Error(this.stderr.trim() || 'VM 会话已关闭，退出码 ' + code)));
  }

  request(command) {
    if (this.error) return Promise.reject(this.error);
    return new Promise((resolve, reject) => {
      this.pending.push({resolve, reject});
      this.child.stdin.write(command + '\n');
    });
  }

  close() {
    this.child.stdin.end();
    this.child.kill();
  }
}
module.exports = {Session};
