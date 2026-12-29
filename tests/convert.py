"""Synthetic Pocket Convert requests through MCP stdio."""
import json
import subprocess
import sys


def table(data, **opts):
    return 'format_table', dict(json=json.dumps(data, ensure_ascii=False), **opts)


def lines(text, pattern='', **opts):
    return 'extract_lines', dict(text=text, pattern=pattern, **opts)


cases = [
    (lines('\n\n中文', '^', mode='regex'), '\n\n中文'),
    (lines('\r\n\r\n甲', maxResults=2), '\n'),
    (lines('\n甲', maxResults=1), ''),
    (lines('skip\n\n甲\n\n乙', 'skip', mode='not_contains', maxResults=0), '\n甲\n\n乙'),
    (lines('甲\n乙\n甲二', '甲'), '甲\n甲二'),
    (lines('a\n' * 101), '\n'.join(['a'] * 100)),
    (table([{'a': 1}, {'b': True}], rows=1), '| a | b |\n| --- | --- |\n| 1 |  |'),
    (table([{}, {'a': '甲'}]), '| a |\n| --- |\n|  |\n| 甲 |'),
    (table([{}, {}]), 'No columns to display'),
    (table([]), 'No objects to display'),
    (table([{'列\\|名\n<&>': '甲\\|乙\r丙\r\n丁\n<br>&', '项': r'a\b|c'}]),
     r'| 列\\\|名<br>&lt;&amp;&gt; | 项 |' + '\n| --- | --- |\n' +
     r'| 甲\\\|乙<br>丙<br>丁<br>&lt;br&gt;&amp; | a\\b\|c |'),
]
requests = [dict(jsonrpc='2.0', id=i, method='tools/call', params=dict(name=name, arguments=args))
            for i, ((name, args), _) in enumerate(cases, 1)]
payload = ''.join(json.dumps(req, ensure_ascii=False) + '\n' for req in requests)
output = subprocess.check_output([sys.argv[1]], input=payload.encode(), timeout=15)
responses = output.decode().splitlines()
assert len(responses) == len(cases)
for i, (line, (_, expected)) in enumerate(zip(responses, cases), 1):
    response = json.loads(line)
    assert response['id'] == i and not response['result'].get('isError')
    actual = response['result']['content'][0]['text']
    assert actual == expected, (i, actual, expected)
print(f'{len(cases)} Convert MCP checks passed')
