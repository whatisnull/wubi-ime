#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
构建五笔86 IME 码表。
输入：极点五笔码表(wubi86_jidian*.dict.yaml) + 可选搜狗/腾讯词频表
输出：data/wubi86.txt  —— 每行: 文本<TAB>编码<TAB>权重(UTF-8)

权重策略：
  - 极点原始 weight 作为基础（单字/词条的固有优先级，已调好序）
  - 若提供大厂词频表(词<TAB>频次)，命中词条时按频次对数加成，
    让"大厂高频词"在同一编码的候选中更靠前。
"""
import os
import sys
import argparse

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def parse_jidian_yaml(path):
    """解析极点 .dict.yaml，返回 [(text, code, weight), ...]"""
    entries = []
    in_body = False
    with open(path, 'r', encoding='utf-8') as f:
        for line in f:
            raw = line.rstrip('\n')
            if not in_body:
                # 正文从第一个数据行开始（以 tab 分隔且第2列像编码）
                parts = raw.split('\t')
                if len(parts) >= 3 and parts[1] and all(c in 'abcdefghijklmnopqrstuvwxyz' for c in parts[1]):
                    in_body = True
                else:
                    continue
            parts = raw.split('\t')
            if len(parts) < 2:
                continue
            text = parts[0].strip()
            code = parts[1].strip()
            if not text or not code or text.startswith('#'):
                continue
            if not all(c in 'abcdefghijklmnopqrstuvwxyz' for c in code):
                continue
            weight = 10
            if len(parts) >= 3:
                try:
                    weight = int(float(parts[2]))
                except ValueError:
                    weight = 10
            entries.append((text, code, weight))
    return entries


def parse_freq_file(path):
    """解析大厂词频表：词<TAB>频次（忽略注释）。返回 {词: 频次}"""
    freq = {}
    if not path or not os.path.exists(path):
        return freq
    with open(path, 'r', encoding='utf-8', errors='ignore') as f:
        for line in f:
            line = line.rstrip('\n').strip()
            if not line or line.startswith('#'):
                continue
            parts = line.split('\t')
            if len(parts) >= 2:
                word = parts[0].strip()
                try:
                    n = int(float(parts[1]))
                    freq[word] = max(freq.get(word, 0), n)
                except ValueError:
                    pass
    return freq


def build(dict_dir, freq_file, out_file, modern_file=''):
    main = os.path.join(dict_dir, 'wubi86_jidian.dict.yaml')
    extra = os.path.join(dict_dir, 'wubi86_jidian_extra.dict.yaml')

    entries = []
    for p in (main, extra):
        if os.path.exists(p):
            e = parse_jidian_yaml(p)
            print(f'  读取 {os.path.basename(p)}: {len(e)} 条')
            entries.extend(e)
        else:
            print(f'  跳过（不存在）: {p}')

    # 现代常用词补充表（tools/build_modern_dict.py 生成）：只补上游没有的词
    if modern_file and os.path.exists(modern_file):
        upstream_texts = {text for text, _, _ in entries}
        added = 0
        with open(modern_file, 'r', encoding='utf-8') as mf:
            for line in mf:
                if not line or line.startswith('#'):
                    continue
                parts = line.rstrip('\n').split('\t')
                if len(parts) < 3:
                    continue
                text, code = parts[0], parts[1].strip()
                if not text or not code or text in upstream_texts:
                    continue
                try:
                    weight = int(float(parts[2]))
                except ValueError:
                    weight = 10
                entries.append((text, code, weight))
                upstream_texts.add(text)
                added += 1
        print(f'  现代补充词表: {added} 条')

    # 大厂词频
    freq = parse_freq_file(freq_file)
    print(f'  大厂词频词条: {len(freq)}')

    import math
    # 合并去重：同 (text, code) 取最大权重；同 text 多编码保留
    merged = {}
    for text, code, weight in entries:
        key = (text, code)
        merged[key] = max(merged.get(key, 0), weight)

    out = []
    for (text, code), weight in merged.items():
        # 大厂词频对数加成（收敛，避免碾压固有排序）
        boost = 0
        if text in freq and freq[text] > 0:
            boost = int(min(60, math.log10(freq[text] + 1) * 6))
        out.append((text, code, weight + boost))

    os.makedirs(os.path.dirname(out_file), exist_ok=True)
    with open(out_file, 'w', encoding='utf-8', newline='\n') as f:
        f.write('# wubi86 IME dict | text\tcode\tweight\n')
        for text, code, weight in out:
            f.write(f'{text}\t{code}\t{weight}\n')

    print(f'  输出 {out_file}: {len(out)} 条')
    return len(out)


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--dict-dir', default=os.path.join(ROOT, 'data', 'rime-wubi86-jidian'))
    ap.add_argument('--freq', default='', help='可选大厂词频表: 词<TAB>频次')
    ap.add_argument('--modern', default=os.path.join(ROOT, 'data', 'wubi86_modern.txt'),
                    help='现代常用词补充表（默认 data/wubi86_modern.txt）')
    ap.add_argument('--out', default=os.path.join(ROOT, 'data', 'wubi86.txt'))
    args = ap.parse_args()
    print('开始构建五笔86码表...')
    n = build(args.dict_dir, args.freq, args.out, args.modern)
    print(f'完成，共 {n} 条。')
