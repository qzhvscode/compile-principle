// node tools/backend/targets_node.mjs program.wasm [--stats] < inputs.txt
import fs from 'node:fs';
import {createInterface} from 'node:readline/promises';
const messages = ['', 'division by zero', 'stack/address out of range', 'array index out of bounds', 'step limit', 'expected int32 input'];
let ex;
function fail(code, line) { throw Error(`PC=${ex?.pc?.value ?? 0} line ${line}: ${messages[code] || 'runtime error'}`); }
async function main() {
    const path = process.argv[2];
    if (!path) throw Error('用法：node tools/backend/targets_node.mjs 文件.wasm [--stats]');
    let input = [];
    if (process.stdin.isTTY) {
        const terminal = createInterface({input:process.stdin,output:process.stderr});
        const text = await terminal.question('请输入本次运行的整数（用空格分开，无输入直接回车）：');
        terminal.close(); input = text.match(/\S+/g) || [];
    } else input = fs.readFileSync(0,'utf8').match(/\S+/g) || [];
    let cursor = 0;
    function read(line) {
        const token = input[cursor];
        const value = Number(token);
        if (cursor >= 100000 || !token || !/^[+-]?\d+$/.test(token) || value < -2147483648 || value > 2147483647) fail(5,line);
        ++cursor;
        return value;
    }
    const {instance} = await WebAssembly.instantiate(fs.readFileSync(path), {env:{read, write:n=>console.log(n), fail}});
    ex = instance.exports;
    try { ex.run(); } catch (e) {
        if (e instanceof RangeError) throw Error(`PC=${ex.pc.value} line ${ex.line.value}: host call stack exhausted`);
        throw e;
    } finally {
        if (process.argv.includes('--stats')) {
            const stats = Object.fromEntries(['steps','hops','calls','captures'].map(k=>[k,ex[k].value]));
            console.error(JSON.stringify({...stats, inputsRead:cursor}));
        }
    }
}
main().catch(e=>{console.error(e.message);process.exitCode=1;});
