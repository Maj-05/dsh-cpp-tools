# Pocket Tools · C++ 本地工具集

三个零第三方依赖的 C++20 程序，作为 **MCP stdio 服务**接入 DSH，全部在本机运行，数据不上传。

```
dsh-cpp-tools/
├── common/             共享库：JSON 解析、MCP 协议、文件工具
├── apps/
│   ├── search/         本地全文检索（倒排索引 + 中文 2-gram）
│   ├── binaria/        二进制分析（魔数识别、字符串提取、字节对比）
│   └── convert/        文本转换（命名风格、行过滤、统计、表格）
├── bundle/             DSH MCP bundle（安装后工具自动可用）
├── build.ps1           统一构建脚本
└── *.exe               编译产物（含运行时 DLL）
```

## 三个应用

| 应用 | MCP 工具 |
|---|---|
| **pocket-search** | `index_dir`, `search`, `stats` |
| **pocket-binaria** | `inspect_file`, `find_strings`, `compare_files` |
| **pocket-convert** | `convert_case`, `extract_lines`, `word_count`, `format_table` |

## 构建

需要 MinGW-W64（本项目用 winget 安装的 GCC 16.2）：

```powershell
winget install --id BrechtSanders.WinLibs.POSIX.UCRT.LLVM --exact
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

构建脚本会编译三个 exe，并把运行时 DLL 复制到同目录。

## 接入 DSH

`bundle/` 是一个标准 MCP bundle。通过 DSH 的 **插件 → 添加插件** 选择 `bundle/` 目录安装。安装后三个服务的工具会以 `mcp__pocket-search__*`、`mcp__pocket-binaria__*`、`mcp__pocket-convert__*` 的形式出现。

> bundle 里的路径是本机绝对路径；换机器需修改 `bundle/cordis.patch.yml` 中的 `command` 路径。

## 技术说明

- C++20，只用标准库
- JSON 解析：自写递归下降解析器
- MCP 协议：JSON-RPC 2.0 over stdio，实现 `initialize` / `tools/list` / `tools/call`
- 中文分词：UTF-8 逐字符 + 相邻汉字 2-gram，无需第三方分词库

## 许可

MIT
