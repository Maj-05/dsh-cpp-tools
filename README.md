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
| **pocket-search** | `index_dir`, `forget_dir`, `search`, `stats` |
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

## 搜索索引刷新与恢复

- `index_dir` 必须明确传入 `dir`。它递归替换该目录树内本次选中扩展名的记录，删除已消失或超过大小上限的记录。其他扩展名及目录保留。父目录刷新也覆盖其子目录。请保持路径大小写和拼写一致。
- 要从索引移除一个目录，请调用 `forget_dir`，仅传 `dir`，例如 `{"dir":"D:/示例/笔记"}`。请使用搜索结果中的绝对目录路径，大小写须一致。不能传根目录、相对路径或含 `..` 的路径。操作覆盖子目录及所有扩展名，不影响同名前缀的相邻目录。目录已不存在时仍可用，没有匹配记录时返回 0。
- `forget_dir` 只按记录的路径匹配，不访问或删除源文件，不解析符号链接。含旧相对路径的索引只读。此操作不提供物理安全擦除，旧备份不受影响。之后再次索引该目录或其父目录，文件仍可能重新出现。
- 使用 `--index-file` 时，启动只读取指定索引，不自动扫描源文件。新记录使用绝对路径。索引含路径、词项与片段，请仅保存在本地受信任的可写目录，一个文件只供一个进程写入。
- 支持程序原生紧凑 JSON 格式。旧索引中的重复计数要在刷新对应目录后才会消除。含相对路径的旧索引可查询，但缺少原工作目录信息，不能原地刷新。若格式损坏、片段不是有效 UTF-8 或加载失败，服务会返回错误。请保留旧文件，另选新索引路径并明确指定需要重建的目录。
- 读取失败、遇到非 UTF-8 文本、写入失败或检测到索引被外部修改时，刷新中止并保留内存快照。先写同目录的 `.tmp` 文件再替换，已有同名临时文件时拒写。请先停止服务、检查并备份残留文件。

## 二进制比较

`compare_files` 可用 `offset` 指定两个文件共同的起始字节，默认 0。`maxBytes` 默认 1048576。两者使用 0 到 9007199254740991 的整数。起点不能超过较长文件的长度，恰好等于该长度时窗口为空。旧调用仍支持 `limit` 别名和十进制整数字符串形式的上限。

例如 `{"pathA":"a.bin","pathB":"b.bin","offset":1048576,"maxBytes":4096}` 从第二个 MiB 开始，最多比较 4096 字节。

- `sizeA`、`sizeB` 为实际文件长度。窗口从 `startOffset` 开始，到 `endOffsetExclusive` 之前结束，长度为 `scannedBytes`。窗口内仅一方存在的字节也计入 `diffBytes`。`firstDiffOffset` 是窗口内首个差异的绝对位置，无差异时为 -1。
- `complete` 表示覆盖两个完整文件。仅完整匹配时 `identical=true`，`comparison` 为 `identical`。长度不同或窗口内发现差异时为 `different`。等长且只比对了相同的局部内容时为 `unknown`，即使已比较到文件末尾也无法确认整体相同。
- 比较时请保持文件不变。定位或读取失败、检测到长度或修改时间变化时会报错，无法保证发现所有并发改写。

`find_strings` 默认最多返回 100 条，`maxResults=0` 返回空数组。

## 文本转换

- `extract_lines` 用换行符连接匹配行，空行也计入 `maxResults`。只匹配一个空行和没有匹配时都返回空字符串。
- `format_table` 对表头和单元格中的反斜杠、竖线做反斜杠转义，将 `&`、`<`、`>` 转为 HTML 实体，将 CR、LF 或 CRLF 各转为一个 `<br>`。其他 Markdown 行内语法（如强调和链接）仍由渲染器处理。所有对象都没有字段时返回 `No columns to display`。

## 技术说明

- C++20，只用标准库
- JSON 解析：自写递归下降解析器
- MCP 协议：JSON-RPC 2.0 over stdio，实现 `initialize` / `tools/list` / `tools/call`
- 中文分词：UTF-8 逐字符 + 相邻汉字 2-gram，无需第三方分词库

## 许可

MIT
