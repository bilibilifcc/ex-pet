# 迁移前的回归基线

这里保留旧版协议、歌词解析和后台行为的测试参照。正式程序、CMake 构建和便携包均不执行这些脚本。QRC 原实现的 MIT 许可和来源随包分发。历史发布版本位于 16ca0a8。

运行旧测试需要 Python 环境和 Node.js。在工程根目录执行以下命令。

```powershell
.venv\Scripts\python.exe -m unittest discover -s tests
.venv\Scripts\python.exe -m unittest discover -s tests/reference/tools/lyrics_host
```

当前原生实现的验收请使用 `ctest --preset desktop`。
