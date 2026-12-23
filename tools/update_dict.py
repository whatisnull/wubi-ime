#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
词库持续更新：git pull 上游码表 -> 重建 wubi86.txt -> 直接部署到已安装的输入法目录。
已安装的输入法会在下一次按键时自动检测词库文件变化并热重载，无需重打/重装 exe。

用法：
  python tools/update_dict.py                 # 拉取上游 + 重建 + 部署到已安装目录
  python tools/update_dict.py --no-pull       # 不联网，直接用本地上游码表重建 + 部署
  python tools/update_dict.py --deploy-only   # 不重建，把现有 data/wubi86.txt 部署过去
  python tools/update_dict.py --no-deploy     # 只生成 data/wubi86.txt，不写入安装目录
  python tools/update_dict.py --install-dir D:\\path\\WubiIME   # 指定安装目录
"""
import argparse
import datetime
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
DICT_DIR = os.path.join(ROOT, 'data', 'rime-wubi86-jidian')
OUT = os.path.join(ROOT, 'data', 'wubi86.txt')


def default_install_dir():
    base = os.environ.get('LOCALAPPDATA')
    if not base:
        return ''
    return os.path.join(base, 'WubiIME')


def count_entries(path):
    n = 0
    try:
        with open(path, 'r', encoding='utf-8', errors='ignore') as f:
            for line in f:
                if line and line[0] != '#' and '\t' in line:
                    n += 1
    except OSError:
        return 0
    return n


def git_pull():
    if not os.path.isdir(os.path.join(DICT_DIR, '.git')):
        print('[SKIP] 上游码表仓库不存在，跳过拉取')
        return False
    try:
        r = subprocess.run(['git', '-C', DICT_DIR, 'pull', '--ff-only'],
                           capture_output=True, text=True, timeout=180)
    except (OSError, subprocess.TimeoutExpired) as e:
        print(f'[WARN] git pull 失败（{e}），继续使用本地码表')
        return False
    out = (r.stdout + r.stderr).strip()
    if out:
        print(out)
    if r.returncode != 0:
        print('[WARN] git pull 返回非 0，继续使用本地码表')
        return False
    return 'Already up to date' not in out and '已经是最新' not in out


def rebuild():
    r = subprocess.run([sys.executable, os.path.join(HERE, 'build_dict.py'),
                        '--dict-dir', DICT_DIR, '--out', OUT],
                       capture_output=True, text=True)
    out = r.stdout.strip()
    if out:
        print(out)
    if r.returncode != 0:
        err = r.stderr.strip()
        if err:
            print(err)
        print('[FAIL] 词库重建失败，已保留现有词库')
        return False
    return True


def deploy(src, install_dir):
    """把生成的 wubi86.txt 原子替换到已安装目录，旧词库备份为 wubi86.txt.bak。"""
    if not install_dir:
        print('[SKIP] 无法确定安装目录（缺少 LOCALAPPDATA），未部署')
        return False
    target = os.path.join(install_dir, 'data', 'wubi86.txt')
    if not os.path.isdir(os.path.dirname(target)):
        print(f'[SKIP] 未检测到已安装的输入法（{os.path.dirname(target)} 不存在），未部署')
        return False
    if not os.path.exists(src):
        print(f'[FAIL] 找不到源词库: {src}')
        return False
    if os.path.normcase(os.path.abspath(src)) == os.path.normcase(os.path.abspath(target)):
        print(f'[INFO] 源词库与安装词库是同一文件，无需复制: {target}')
        return True

    n = count_entries(src)
    if n < 1000:
        print(f'[FAIL] 源词库仅 {n} 条，疑似不完整，中止部署（旧词库未动）')
        return False

    # 备份旧词库（保留一份 .bak，方便回滚）
    if os.path.exists(target):
        try:
            shutil.copy2(target, target + '.bak')
        except OSError as e:
            print(f'[WARN] 备份旧词库失败: {e}')

    # 先写临时文件再原子替换，避免输入法读到写了一半的词库
    tmp = target + '.new'
    try:
        shutil.copyfile(src, tmp)
        for attempt in range(5):
            try:
                os.replace(tmp, target)
                break
            except PermissionError:
                if attempt == 4:
                    raise
                time.sleep(0.2)
    except OSError as e:
        print(f'[FAIL] 写入安装目录失败: {e}')
        try:
            if os.path.exists(tmp):
                os.remove(tmp)
        except OSError:
            pass
        return False

    if os.path.getsize(target) != os.path.getsize(src):
        print('[FAIL] 部署后文件大小不一致，请检查杀毒软件/权限')
        return False

    print(f'[OK] 词库已部署: {target}')
    print(f'     共 {n} 条，{os.path.getsize(target) / 1024:.0f} KB；旧词库已备份为 wubi86.txt.bak')
    print('     输入法会在下一次按键时自动重载，无需重启、无需重装 exe。')
    return True


def main():
    ap = argparse.ArgumentParser(description='五笔86 词库更新（拉取/重建/热部署）')
    ap.add_argument('--no-pull', action='store_true', help='不拉取上游 git 仓库')
    ap.add_argument('--no-deploy', action='store_true', help='只生成词库，不写入已安装目录')
    ap.add_argument('--deploy-only', action='store_true', help='跳过拉取和重建，只部署现有词库')
    ap.add_argument('--install-dir', default='', help='输入法安装目录（默认 %%LOCALAPPDATA%%\\WubiIME）')
    args = ap.parse_args()

    install_dir = args.install_dir or default_install_dir()
    print(f'=== 词库更新 {datetime.datetime.now():%Y-%m-%d %H:%M} ===')

    if args.deploy_only:
        ok = deploy(OUT, install_dir)
        return 0 if ok else 1

    changed = False
    if not args.no_pull:
        changed = git_pull()

    if changed or not os.path.exists(OUT):
        if not rebuild():
            return 1
    else:
        print('[INFO] 上游码表无更新，沿用现有词库。')

    print(f'[INFO] 本地词库: {OUT}（{count_entries(OUT)} 条）')
    if args.no_deploy:
        print('[INFO] 已指定 --no-deploy，不写入安装目录。')
        return 0

    ok = deploy(OUT, install_dir)
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
