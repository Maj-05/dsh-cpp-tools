# Pocket Tools · C++ 本地工具集

三个零第三方依赖的 C++20 程序，作为 **MCP stdio 服务**接入 DSH，全部在本机运行，数据不上传。

```
dsh-cpp-tools/
├── common/             共享库：JSON 解析、MCP 协议、文件工具
├── apps/
│   ├── search/         本地全文检索（倒排索引 + 中文 2-gram）
│   ├── binaria/        二进制分析（魔数识别、字符串提取、字节对比）
│   └── convert/        文本转换（命名风格、行过滤、统计、表格）
├── bundle/             DSH MCP bundle模板（不可直接安装）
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

构建脚本优先使用上述 WinGet 安装目录中的编译器，找不到时使用 PATH 中的 `g++.exe`。脚本会编译三个 exe，并把运行时 DLL 复制到同目录。

## 接入 DSH

**不要直接安装 `bundle/`**。模板含占位符。使用 Node.js 18 或更新版本，无需 npm 安装依赖。在项目根目录构建后运行：

```powershell
node .\generate-bundle.cjs .
```

第一个参数必填，指向三个 exe 和运行时 DLL 所在目录。第二个参数可指定已有、可写的索引目录，默认与 exe 同目录。例如：

```powershell
node .\generate-bundle.cjs "D:\本地工具\O'Brien Tools" "D:\搜索 索引"
```

在 DSH 的 **插件 → 添加插件** 中选择生成的 `bundle.local/`。服务通过绝对路径使用原目录里的程序和 `search-index.json`，请保留这些目录。生成器检查三个 exe 和索引路径，不启动服务，也不创建或改写索引。路径不能含控制字符或 `${`。

`bundle.local/` 含本机路径，已由 Git 忽略，请勿上传或分享。已有同名目录或文件时生成器会停止。换机或移动程序后，先备份并移走旧副本，再重新生成并安装。

## 技术说明

- C++20，只用标准库
- JSON 解析：自写递归下降解析器
- MCP 协议：JSON-RPC 2.0 over stdio，实现 `initialize` / `tools/list` / `tools/call`
- 中文分词：UTF-8 逐字符 + 相邻汉字 2-gram，无需第三方分词库

## 许可

MIT
