#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""定期刷新现代词库：有新词时增量写入五笔词库并重建同源拼音词库。

流程：
  1. 复用 build_modern_dict.py 从 rime-frost（base+exthot）+ jieba + modern_seed
     生成候选（以当前 data/wubi86.txt 为已存在集合，只输出尚未收录的新词）；
  2. 把新增词追加到 data/wubi86_modern.txt 与 data/wubi86.txt；
  3. 调用 build_pinyin_dict.py 从 data/wubi86.txt 重建 data/pinyin86.txt，
     保证五笔/拼音词条集合与源哈希始终同源；
  4. 没有任何新词时保持文件不变，便于 CI 判断无需提交。

依赖：pip install jieba -r tools/pinyin-requirements.txt
用法：
  python3 tools/refresh_modern_dict.py
  python3 tools/refresh_modern_dict.py --base /path/base.dict.yaml --hot /path/exthot.dict.yaml --jieba /path/dict.txt
"""
import argparse
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def load_words(path):
    words = set()
    with open(path, 'r', encoding='utf-8') as f:
        for line in f:
            if not line or line.startswith('#'):
                continue
            parts = line.rstrip('\n').split('\t')
            if parts and parts[0]:
                words.add(parts[0])
    return words


def read_modern_rows(path):
    rows = []
    with open(path, 'r', encoding='utf-8') as f:
        for line in f:
            if not line or line.startswith('#'):
                continue
            parts = line.rstrip('\n').split('\t')
            if len(parts) < 3:
                continue
            text, code = parts[0].strip(), parts[1].strip()
            if not text or not code or not code.isalpha():
                continue
            try:
                weight = int(float(parts[2]))
            except ValueError:
                weight = 18
            rows.append((text, code, weight))
    return rows


def append_lines(path, lines):
    if not lines:
        return
    with open(path, 'a', encoding='utf-8', newline='\n') as f:
        for text, code, weight in lines:
            f.write(f'{text}\t{code}\t{weight}\n')


def main():
    ap = argparse.ArgumentParser(description='刷新现代词库并重建同源拼音词库')
    ap.add_argument('--wubi', default=os.path.join(ROOT, 'data', 'wubi86.txt'))
    ap.add_argument('--modern', default=os.path.join(ROOT, 'data', 'wubi86_modern.txt'))
    ap.add_argument('--pinyin', default=os.path.join(ROOT, 'data', 'pinyin86.txt'))
    ap.add_argument('--seed', default=os.path.join(ROOT, 'data', 'modern_seed.txt'))
    ap.add_argument('--base', default='')
    ap.add_argument('--hot', default='')
    ap.add_argument('--jieba', default='')
    args = ap.parse_args()

    with tempfile.TemporaryDirectory() as td:
        delta = os.path.join(td, 'modern_delta.txt')
        cmd = [
            sys.executable,
            os.path.join(HERE, 'build_modern_dict.py'),
            '--wubi', args.wubi,
            '--seed', args.seed,
            '--out', delta,
        ]
        if args.base:
            cmd += ['--base', args.base]
        if args.hot:
            cmd += ['--hot', args.hot]
        if args.jieba:
            cmd += ['--jieba', args.jieba]
        subprocess.run(cmd, check=True)
        new_rows = read_modern_rows(delta)

    if not new_rows:
        print('没有新增现代词，五笔/拼音词库保持不变')
        return 0

    existing = load_words(args.wubi)
    fresh = []
    seen = set()
    for row in new_rows:
        text = row[0]
        if text in existing or text in seen:
            continue
        seen.add(text)
        fresh.append(row)

    if not fresh:
        print('没有新增现代词，五笔/拼音词库保持不变')
        return 0

    append_lines(args.modern, fresh)
    append_lines(args.wubi, fresh)
    subprocess.run([
        sys.executable,
        os.path.join(HERE, 'build_pinyin_dict.py'),
        '--dict', args.wubi,
        '--out', args.pinyin,
    ], check=True)

    print(f'新增现代词 {len(fresh)} 条（已写入五笔与拼音同源词库）')
    for text, code, weight in fresh[:20]:
        print(f'  {text}\t{code}\t{weight}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
