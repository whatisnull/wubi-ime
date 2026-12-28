#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""从五笔主词库派生拼音词库（词条集合严格一致）。

输入：data/wubi86.txt  —— 每行 文本<TAB>五笔编码<TAB>权重
输出：data/pinyin86.txt —— 每行 文本<TAB>音节(空格分隔)<TAB>权重
文件头记录源词库 SHA-256 与条数，供 CI/在线更新校验两边同源。

约定：
  - 无声调、小写、ü 写作 v（女=nv，绿=lv，略=lve）
  - 词库内所有词条都保留；纯符号/英文/emoji 等无汉字读音的词条拼音列为空，
    运行时跳过，不凭空生成拼音
  - 同一词条在五笔词库有多个编码时取最大权重
  - 依赖 pypinyin（仅构建期需要，版本固定在 tools/pinyin-requirements.txt）
"""
import argparse
import hashlib
import os
import sys
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def read_wubi(path):
    words = {}
    order = []
    with open(path, 'r', encoding='utf-8') as f:
        for line in f:
            if not line or line.startswith('#'):
                continue
            parts = line.rstrip('\n').split('\t')
            if len(parts) < 3:
                continue
            text = parts[0]
            try:
                weight = int(float(parts[2]))
            except ValueError:
                weight = 10
            if text not in words:
                words[text] = weight
                order.append(text)
            elif weight > words[text]:
                words[text] = weight
    return words, order


def make_pinyin(word, lazy_pinyin, Style):
    # 默认 errors 会把非汉字原样返回；纯标点/空格直接丢掉（如“你好，李焕英”），
    # 字母按小写保留（英文词也能在拼音侧作为编码），数字、日文、emoji 等
    # 无法转成拼音音节的词条则整条留空，运行时跳过。
    raw = lazy_pinyin(word, style=Style.NORMAL, errors=lambda x: list(x))
    syl = []
    for tok in raw:
        t = tok.lower()
        if t and all('a' <= c <= 'z' for c in t):
            syl.append(t)
            continue
        if all((not c.isalnum()) and (unicodedata.category(c)[0] in 'PZS' or c.isspace())
               for c in t):
            continue
        return None
    return syl or None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dict', default=os.path.join(ROOT, 'data', 'wubi86.txt'))
    ap.add_argument('--out', default=os.path.join(ROOT, 'data', 'pinyin86.txt'))
    args = ap.parse_args()

    try:
        from pypinyin import lazy_pinyin, Style
    except ImportError:
        print('缺少 pypinyin，请先执行: pip install -r tools/pinyin-requirements.txt', file=sys.stderr)
        return 1

    words, order = read_wubi(args.dict)
    if not words:
        print('五笔词库为空或无法读取: ' + args.dict, file=sys.stderr)
        return 1

    data = open(args.dict, 'rb').read()
    # 统一按 LF 计算哈希，避免 Windows 检出（CRLF）与仓库（LF）产生不同指纹
    data = data.replace(b'\r\n', b'\n').replace(b'\r', b'\n')
    source_sha = hashlib.sha256(data).hexdigest()
    # 运行时不做 SHA-256，用 64 位 FNV-1a 快速校验五笔/拼音两份词库是否同源
    fnv = 14695981039346656037
    for b in data:
        fnv = ((fnv ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    rows = []
    supported = 0
    for w in order:
        syl = make_pinyin(w, lazy_pinyin, Style)
        if syl:
            supported += 1
            code = ' '.join(syl)
        else:
            code = ''
        rows.append((w, code, words[w]))

    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    tmp = args.out + '.tmp'
    with open(tmp, 'w', encoding='utf-8', newline='\n') as f:
        f.write('# wubi86 pinyin dict | text<TAB>syllables<TAB>weight | '
                f'source_sha256={source_sha} | source_fnv1a64={fnv:016x} | '
                f'entries={len(rows)} | supported={supported}\n')
        for w, code, weight in rows:
            f.write(f'{w}\t{code}\t{weight}\n')
    os.replace(tmp, args.out)
    print(f'五笔词条: {len(rows)}，有拼音: {supported}，无拼音: {len(rows) - supported}')
    print(f'输出: {args.out} ({os.path.getsize(args.out) / 1024:.0f} KB)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
