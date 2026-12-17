import json, os, sys, tempfile
from types import SimpleNamespace as N
import tools
from agent import Agent
c = tools.needs_confirm
assert not c("powershell", {"command": "Get-Process"}, False)
for bad in ["Get-Process; del x", "Get-Process | Stop-Process", "Get-Date\nrm x", "Get-ChildItem $(rm x)",
            "Remove-Item C:\\a", "Get-ChildItem \\\\evil\\s"]:
    assert c("powershell", {"command": bad}, False), bad
assert c("powershell", {"command": "Get-Process"}, True)
assert c("delete_path", {"path": "a"}, False)
assert c("open_path", {"path": "a.exe"}, False) and c("open_path", {"path": "a.lnk"}, False)
assert not c("open_path", {"path": "a.pdf"}, False)
assert c("read_file", {"path": "//evil/x"}, False) and c("read_file", {"path": "\\\\evil\\x"}, False)
assert not c("open_url", {"url": "https://ya.ru"}, False) and c("open_url", {"url": "https://ya.ru"}, True)

def msg(calls=None, content=None):
    return N(tool_calls=calls, content=content, model_dump=lambda **k: {"role": "assistant"})
def call(n, **a):
    return N(id="1", function=N(name=n, arguments=json.dumps(a)))
def client(*msgs):
    it = iter(msgs)
    return N(chat=N(completions=N(create=lambda **k: N(choices=[N(message=next(it))]))))
p = os.path.join(tempfile.mkdtemp(), "a.txt")
for ok in (False, True):
    a = Agent(client(msg([call("write_file", path=p, content="x")]), msg(content="готово")), "m", "~")
    assert a.run("t", lambda *_: ok, lambda: False) == "готово"
    assert os.path.exists(p) == ok
print("все проверки пройдены")
