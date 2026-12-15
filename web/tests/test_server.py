#!/usr/bin/env python3
"""
程序名：test_server.py
所属模块：在线工作台（C 负责）
功能：测本地服务 web/server.py。在随机端口上真的起一个服务，用 HTTP 请求测：
      编译成功和编译出错、逐步轨迹、运行出错、请求参数检查、示例列表、
      静态文件只能取 web/ 下的 html/css/js；
      以及 #52 审查里发现的问题：请求体不是对象、输入 2 万个数（命令行超长）、
      pl0 启动不了、Host 和 Origin 不是本机。
对应课件：无（测试）
用法：python web/tests/test_server.py <pl0 可执行文件>
作者：刘通良（C）    日期：2026-12-15
"""

import http.client
import json
import sys
import threading
import unittest
import urllib.error
import urllib.request
from pathlib import Path

WEB = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(WEB))

import server  # noqa: E402

FACT = (server.ROOT / "examples" / "fact.pl0").read_text(encoding="utf-8")
DIVIDE = "program dz;\nvar a, b\nbegin\n  read(a);\n  b := 10 / a;\n  write(b)\nend\n"


class ServerTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        server.child_env()  # 先用真的 pl0 确定好环境变量，下面有个测试会临时换成不存在的 pl0
        cls.httpd = server.ThreadingHTTPServer(("127.0.0.1", 0), server.Handler)
        cls.port = cls.httpd.server_address[1]
        cls.base = "http://127.0.0.1:%d" % cls.port
        threading.Thread(target=cls.httpd.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.httpd.shutdown()
        cls.httpd.server_close()

    def post(self, path, body):
        data = json.dumps(body).encode("utf-8")
        request = urllib.request.Request(self.base + path, data=data,
                                         headers={"Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(request, timeout=60) as response:
                return response.status, json.loads(response.read().decode("utf-8"))
        except urllib.error.HTTPError as e:
            return e.code, json.loads(e.read().decode("utf-8"))

    def raw(self, method, path, body, headers):
        """自己写请求头发请求（Host、Content-Length 这些 urllib 会自动填）。"""
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=60)
        conn.putrequest(method, path, skip_host=True, skip_accept_encoding=True)
        for key in headers:
            conn.putheader(key, headers[key])
        conn.endheaders()
        if body:
            conn.send(body)
        response = conn.getresponse()
        status = response.status
        response.read()
        conn.close()
        return status

    def get(self, path):
        try:
            with urllib.request.urlopen(self.base + path, timeout=60) as response:
                return response.status, response.read()
        except urllib.error.HTTPError as e:
            return e.code, b""

    def test_compile_fact(self):
        status, res = self.post("/api/compile", {"source": FACT, "lang": "pl0", "level": 2})
        self.assertEqual(status, 200)
        self.assertTrue(res["ok"])
        for view in ["quad", "opt_quad", "pcode", "symtab", "prov"]:
            self.assertIn(view, res["dump"])
        self.assertEqual(res["dump"]["pcode"][0]["op"], "JMP")
        self.assertEqual(res["stats"]["level"], 2)

    def test_compile_error(self):
        bad = "program p;\nvar x\nbegin\n  x := 1 +;\nend\n"
        status, res = self.post("/api/compile", {"source": bad, "lang": "pl0", "level": 0})
        self.assertEqual(status, 200)
        self.assertFalse(res["ok"])
        codes = [d["code"] for d in res["diagnostics"]]
        self.assertIn(2009, codes)  # 期待表达式

    def test_trace_fact(self):
        status, res = self.post("/api/trace", {"source": FACT, "lang": "pl0", "level": 0, "input": "3"})
        self.assertEqual(status, 200)
        self.assertEqual(res["final"]["output"], [6])
        self.assertEqual(res["records"][0], [0, 0, -1])  # 第 0 步执行前：P=0、B=0、T=-1
        self.assertEqual(len(res["records"]), res["final"]["steps"])  # 每一步执行前打印一行

    def test_trace_runtime_error(self):
        status, res = self.post("/api/trace", {"source": DIVIDE, "lang": "pl0", "level": 0, "input": "0"})
        self.assertEqual(status, 200)
        self.assertIn("除数为零", res["final"]["error"])
        self.assertIn("除数为零", res["traceError"])

    def test_input_with_spaces_and_commas(self):
        status, res = self.post("/api/trace", {"source": DIVIDE, "lang": "pl0", "level": 2, "input": " 5 ,"})
        self.assertEqual(res["final"]["output"], [2])

    def test_bad_request(self):
        status, res = self.post("/api/compile", {"source": FACT, "lang": "pl0", "level": 5})
        self.assertEqual(status, 400)
        status, res = self.post("/api/compile", {"source": FACT, "lang": "java", "level": 0})
        self.assertEqual(status, 400)

    def test_body_not_object(self):
        status, res = self.post("/api/compile", [1, 2])
        self.assertEqual(status, 400)
        status, res = self.post("/api/trace", "abc")
        self.assertEqual(status, 400)

    def test_bad_content_length(self):
        host = "127.0.0.1:%d" % self.port
        self.assertEqual(self.raw("POST", "/api/compile", b"", {"Host": host, "Content-Length": "abc"}), 400)

    def test_many_inputs(self):
        # 2 万个数放在命令行里会超过 Windows 的长度限制，现在从标准输入给
        status, res = self.post("/api/trace", {"source": FACT, "lang": "pl0", "level": 0, "input": "5 " * 20000})
        self.assertEqual(status, 200)
        self.assertEqual(res["final"]["output"], [120])
        status, res = self.post("/api/trace", {"source": FACT, "lang": "pl0", "level": 0, "input": "5 " * 100001})
        self.assertEqual(status, 400)

    def test_pl0_cannot_start(self):
        saved = server.PL0
        server.PL0 = server.ROOT / "no_such_dir" / "pl0.exe"
        try:
            code, out, err = server.run_pl0(["version"])
        finally:
            server.PL0 = saved
        self.assertNotEqual(code, 0)
        self.assertIn("无法启动 pl0", err)

    def test_foreign_host(self):
        host = "127.0.0.1:%d" % self.port
        self.assertEqual(self.raw("GET", "/", b"", {"Host": "evil.example:%d" % self.port}), 403)
        body = json.dumps({"source": FACT}).encode("utf-8")
        headers = {"Host": host, "Content-Type": "application/json", "Content-Length": str(len(body)),
                   "Origin": "http://evil.example"}
        self.assertEqual(self.raw("POST", "/api/compile", body, headers), 403)
        headers["Origin"] = "http://" + host
        self.assertEqual(self.raw("POST", "/api/compile", body, headers), 200)
        self.assertEqual(self.raw("GET", "/", b"", {"Host": "localhost:%d" % self.port}), 200)

    def test_examples(self):
        status, body = self.get("/api/examples")
        self.assertEqual(status, 200)
        examples = json.loads(body.decode("utf-8"))["examples"]
        self.assertEqual(examples[0]["name"], "fact")
        self.assertGreater(len(examples), 100)
        groups = set(ex["group"] for ex in examples)
        self.assertIn("runtime/backend", groups)  # 更深一层目录里的用例也要找到
        for ex in examples:
            self.assertTrue(ex["source"])

    def test_cminus(self):
        source = (server.CASES / "cminus" / "sort" / "prog.cm").read_text(encoding="utf-8")
        status, res = self.post("/api/compile", {"source": source, "lang": "cminus", "level": 0})
        self.assertTrue(res["ok"])
        self.assertNotIn("prov", res["dump"])  # C− 没有溯源视图

    def test_static_files(self):
        self.assertEqual(self.get("/")[0], 200)
        self.assertEqual(self.get("/js/vm.js")[0], 200)
        self.assertEqual(self.get("/style.css")[0], 200)
        self.assertEqual(self.get("/server.py")[0], 404)  # 只发 html、css、js
        self.assertEqual(self.get("/../README.md")[0], 404)  # 不能跳出 web/
        self.assertEqual(self.get("/js/../../CMakeLists.txt")[0], 404)


def main():
    if len(sys.argv) < 2:
        print("用法：python web/tests/test_server.py <pl0 可执行文件>")
        return 2
    server.PL0 = Path(sys.argv[1]).resolve()
    result = unittest.main(argv=[sys.argv[0]], exit=False, verbosity=1).result
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
