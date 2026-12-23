#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
从大厂词库文本生成词频表：输出 词<TAB>频次，供 build_dict.py 的 --freq 注入。
数据源优先级：
  1) 腾讯词向量词频（gshang2017/rime-dict 生成的 rime-dict.txt，词<TAB>词频）
  2) 搜狗/THUOCL 等纯词表（每行一词，按出现顺序/行号折算频次）
用法：
  python3 make_freq.py --input 词库文件 --out data/freq.txt [--mode freq|order]
"""
import argparse
import os


def from_freq_file(path):
    """输入已是 词<TAB>频次"""
    out = {}
    with open(path, 'r', encoding='utf-8', errors='ignore') as f:
        for line in f:
            parts = line.rstrip('\n').split('\t')
            if len(parts) < 2:
                continue
            w = parts[0].strip()
            try:
                n = int(float(parts[1]))
            except ValueError:
                continue
            if w:
                out[w] = max(out.get(w, 0), n)
    return out


def from_wordlist(path):
    """输入每行一词，用出现次数/靠前程度折算频次"""
    out = {}
    with open(path, 'r', encoding='utf-8', errors='ignore') as f:
        total = sum(1 for _ in f)
    with open(path, 'r', encoding='utf-8', errors='ignore') as f:
        for i, line in enumerate(f):
            w = line.strip()
            if not w:
                continue
            # 越靠前频次越高（线性衰减到 1000）
            freq = max(1000, total - i)
            out[w] = max(out.get(w, 0), freq)
    return out


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--input', required=True)
    ap.add_argument('--out', default='')
    ap.add_argument('--mode', choices=['freq', 'order'], default='freq')
    args = ap.parse_args()

    freq = from_freq_file(args.input) if args.mode == 'freq' else from_wordlist(args.input)
    out = args.out or (os.path.splitext(args.input)[0] + '.freq.txt')
    with open(out, 'w', encoding='utf-8', newline='\n') as f:
        f.write('# big-vendor word frequency\n')
        for w, n in freq.items():
            f.write(f'{w}\t{n}\n')
    print(f'写入 {out}: {len(freq)} 条')
