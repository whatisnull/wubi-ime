#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""全面验证：DLL 导出、COM 实例化、注册表、词库、GUID 字节序正确。"""
import ctypes
import os
import sys
import winreg
from ctypes import wintypes

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
BUILD = os.path.join(ROOT, 'build')
DLL = os.path.join(BUILD, 'WubiIME.dll')

CLSID = '7A3D5E21-9B84-4C6F-A1D2-3E8F5B6C9A70'
CLSID_R = '{' + CLSID + '}'

class GUID(ctypes.Structure):
    _fields_ = [('a', wintypes.DWORD), ('b', wintypes.WORD),
                ('c', wintypes.WORD), ('d', ctypes.c_ubyte * 8)]

def guid(s):
    x = bytes.fromhex(s.replace('-', ''))
    return GUID(int.from_bytes(x[:4], 'big'), int.from_bytes(x[4:6], 'big'),
                int.from_bytes(x[6:8], 'big'), (ctypes.c_ubyte * 8)(*x[8:]))

def check(name, ok, detail=''):
    print(('[OK]  ' if ok else '[FAIL]') + ' ' + name + (('  ' + detail) if detail else ''))
    return ok

all_ok = True

# 1. 文件
all_ok &= check('DLL 存在', os.path.exists(DLL), '%.1f KB' % (os.path.getsize(DLL)/1024 if os.path.exists(DLL) else 0))
dict_path = os.path.join(BUILD, 'data', 'wubi86.txt')

def pe_subsystem(path):
    """返回 PE 可选头 Subsystem：2=Windows GUI，3=控制台；失败返回 -1。"""
    try:
        with open(path, 'rb') as f:
            data = f.read()
        if data[:2] != b'MZ':
            return -1
        pe = int.from_bytes(data[0x3C:0x40], 'little')
        if data[pe:pe+4] != b'PE\0\0':
            return -1
        opt = pe + 24
        magic = int.from_bytes(data[opt:opt+2], 'little')
        off = opt + (68 if magic == 0x20B else 92)
        return int.from_bytes(data[off:off+2], 'little')
    except Exception:
        return -1

for nm in ('WubiSetup.exe', '王的五笔安装程序.exe', 'WubiCenter.exe', '王的五笔设置.exe'):
    p = os.path.join(ROOT, 'dist', nm)
    sz = os.path.getsize(p) if os.path.exists(p) else 0
    all_ok &= check('安装程序 ' + nm, os.path.exists(p) and pe_subsystem(p) == 2,
                    '%.1f MB, PE GUI' % (sz/1024/1024) if sz else '缺失')

def count_entries(p):
    n = 0
    with open(p, encoding='utf-8') as f:
        for line in f:
            if line.startswith('#'):
                continue
            if len(line.rstrip('\n').split('\t')) >= 2:
                n += 1
    return n
all_ok &= check('词库存在', os.path.exists(dict_path),
                '%d 条' % (count_entries(dict_path) if os.path.exists(dict_path) else 0))

# 2. 注册表（Windows 10/11 要求系统级 HKLM；HKCU 为无管理员权限时的回退）
def key_exists(root, sub):
    try:
        winreg.OpenKey(root, sub)
        return True
    except Exception:
        return False

cls_ok = key_exists(winreg.HKEY_LOCAL_MACHINE, 'Software\\Classes\\CLSID\\' + CLSID_R) or \
         key_exists(winreg.HKEY_CURRENT_USER, 'Software\\Classes\\CLSID\\' + CLSID_R)
cls_m = key_exists(winreg.HKEY_LOCAL_MACHINE, 'Software\\Classes\\CLSID\\' + CLSID_R)
all_ok &= check('COM 类已注册', cls_ok, 'HKLM' if cls_m else ('HKCU(回退)' if cls_ok else '缺失'))
tip_ok = key_exists(winreg.HKEY_LOCAL_MACHINE, 'Software\\Microsoft\\CTF\\TIP\\' + CLSID_R) or \
         key_exists(winreg.HKEY_CURRENT_USER, 'Software\\Microsoft\\CTF\\TIP\\' + CLSID_R)
tip_m = key_exists(winreg.HKEY_LOCAL_MACHINE, 'Software\\Microsoft\\CTF\\TIP\\' + CLSID_R)
all_ok &= check('TSF TIP 已注册', tip_ok, 'HKLM' if tip_m else ('HKCU(回退)' if tip_ok else '缺失'))
IME_ID = '0804:' + CLSID_R + '{2C8E4F10-6D3A-4B95-8E27-1F5A9C3D7B62}'
try:
    k = winreg.OpenKey(winreg.HKEY_CURRENT_USER, 'Control Panel\\International\\User Profile\\zh-Hans-CN')
    winreg.QueryValueEx(k, IME_ID)
    all_ok &= check('已加入用户输入法列表', True)
except Exception:
    all_ok &= check('已加入用户输入法列表', False, '未加入（设置中心点「添加到输入法列表」）')

# 3. COM 实例化 + 接口
os.add_dll_directory(BUILD)
ole = ctypes.windll.ole32
ole.CoInitialize(None)
p = ctypes.c_void_p()
hr = ole.CoCreateInstance(ctypes.byref(guid(CLSID)), None, 1,
                          ctypes.byref(guid('00000000-0000-0000-C000-000000000046')),
                          ctypes.byref(p))
all_ok &= check('COM 实例化', hr == 0, '0x%08X' % hr)
if hr == 0:
    vt = ctypes.cast(p, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p)))
    QI = ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p,
                            ctypes.POINTER(GUID), ctypes.POINTER(ctypes.c_void_p))(vt[0][0])
    for name, iid in [('ITfTextInputProcessor', 'AA80E7F7-2021-11D2-93E0-0060B067B86E'),
                      ('ITfKeyEventSink', 'AA80E7F5-2021-11D2-93E0-0060B067B86E'),
                      ('ITfEditSession', 'AA80E803-2021-11D2-93E0-0060B067B86E'),
                      ('ITfCompositionSink', 'A781718C-579A-4B15-A280-32B8577ACC5E'),
                      ('ITfDisplayAttributeProvider', 'FEE477DD-1F96-4CFD-9560-6C7F2F0E5A4B')]:
        out = ctypes.c_void_p()
        r = QI(p, ctypes.byref(guid(iid)), ctypes.byref(out))
        all_ok &= check('接口 ' + name, r == 0)
ole.CoUninitialize()

# 3b. DLL 导出函数
try:
    dll = ctypes.WinDLL(DLL)
    for fn in ('DllRegisterServer', 'DllUnregisterServer', 'DllCanUnloadNow', 'DllGetClassObject'):
        all_ok &= check('导出 ' + fn, hasattr(dll, fn))
except Exception as e:
    all_ok &= check('DLL 可加载', False, str(e))

# 4. 词库编码抽查
sample = {}
with open(dict_path, encoding='utf-8') as f:
    for line in f:
        if line.startswith('#'):
            continue
        parts = line.rstrip('\n').split('\t')
        if len(parts) >= 2 and parts[1] == 'khlg':
            sample.setdefault(parts[1], []).append(parts[0])
all_ok &= check('编码 khlg → 中国', '中国' in sample.get('khlg', []))

print('\n' + ('=== 全部验证通过 ===' if all_ok else '=== 存在失败项 ==='))
sys.exit(0 if all_ok else 1)
