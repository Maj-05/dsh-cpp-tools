# Pocket Tools · C++ 本地工具集

三个零依赖的 C++20 程序，通过 MCP stdio 接入 DSH。全部在本机运行，数据不上传。

## pocket-search · 本地全文检索

- `forget_dir`：按绝对目录路径移除索引中的子树（含全部扩展名），保留源文件和旧备份。
- `index_dir`：递归索引目录（中文 2-gram + 英文单词）
- `search`：按相关度排序检索，返回路径、标题、摘要
- `stats`：查看索引状态

首次使用先调 `index_dir` 建立索引，之后 `search` 即可毫秒级检索。

## pocket-binaria · 二进制分析

- `inspect_file`：魔数识别文件类型 + ASCII 字符串抽样
- `find_strings`：按子串过滤二进制中的字符串（带偏移）
- `compare_files`：从可选的 `offset` 开始比较最多 `maxBytes` 字节，首个差异使用绝对偏移。局部匹配且等长时 `comparison` 为 `unknown`。

适合分析游戏 dll、存档、未知二进制文件。

## pocket-convert · 文本转换

- `convert_case`：大小写/命名风格转换
- `extract_lines`：按子串或正则过滤行
- `word_count`：行/词/字符统计
- `format_table`：JSON 数组转 Markdown 表格

## 构建

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

需要 winget 安装的 MinGW-W64。构建脚本会把运行时 DLL 复制到 exe 同目录。
