# -*- coding: utf-8 -*-
# 05_cluster.py — 把字符串引用聚成 64KB 区，按模块关键词打分，输出草稿区表
# 数据源：refs_dump.json（代码区 ADR/LDR/MOVW 引用）+ strref_dump.json（u32 池/表指针）
import json, re, collections

BASE = 0x06280000
CH = 0x10000

refs = json.load(open('/work/src/map/refs_dump.json'))
strs = {int(k, 16): v for k, v in refs['strings'].items()}
func_strs = {int(k, 16): {int(s, 16): c for s, c in v.items()} for k, v in refs['func_strs'].items()}
bins = {int(k, 16): {int(s, 16): c for s, c in v.items()} for k, v in refs['bins'].items()}

pool = json.load(open('/work/src/map/strref_dump.json'))
pool_rows = pool['pool_rows']   # [pool_off, pool_va, sva, attr, func]

# ---------- 模块关键词表（依据 notes/DEV_ASSIST_FINDINGS §2.1 roster 扩充）----------
MODS = [
    ('SD存储',     r'Sdd|SDDS|SD[_ ]|SDCard|SDHC|MMC|FAT|FORMAT_SD|ClusterSize|card'),
    ('音效',       r'AUD_|AUDIO_|sound|Sound|Music|beep|Beep|tone|Tone|sfx|PCM'),
    ('更新器',     r'loader[123]|program$|storage$|USBCHARGE|EXTF|RLXU|\.upd|Update|update|firmware|FW_'),
    ('按键',       r'KEY_|ModeDial|MODE_DIAL|DRIVE_DIAL|joystick|JOYSTICK|keyevent|RemoteKey'),
    ('网络WIFI',   r'NETMW|net_|_net|wifi|WIFI|SSID|80211|802\.11|wlan|ipaddr|DHCP|UDP|TCP|socket|SSL|samba|http'),
    ('USB',        r'USB|usb|Usb|bulk|BulkOut|BulkIn|descriptor|EP0|MassStorage|MSC|PTP|MTP'),
    ('图像CCD',    r'ccd|CCD|sensor|Sensor|Exposure|AE_|AF_|Focus|focus|WhiteBal|ISO|gain|Gain|shutter|Shutter|liveview|LiveView'),
    ('录像',       r'rec_|REC|movie|Movie|MOVIE|stream|Stream|codec|Codec|h264|H264|bitrate'),
    ('UI菜单',     r'Menu|menu|UI[A-Z]|Ui[A-Z]|Tab|Icon|icon|OSD|Dialog|TopMenu|Screen|_disp|Disp'),
    ('图形GL',     r'gl[A-Z]|GL_|gles|GLES|EGL|shader|Shader|font|Font|texture|Texture|draw|Draw'),
    ('XML',        r'[Xx][Mm][Ll]|XML|expat|Expat|dtd|DOCTYPE|element'),
    ('ThreadX',   r'ThreadX|tx_|TX_|semaphore|Semaphore|queue|Queue|mutex|Mutex|tick|Tick|priorit'),
    ('日志断言',   r'ASSERT|assert|Assert|DBG|dbg|log|Log|LOG_|trace|Trace|printf|MONITOR|mon_'),
    ('UART',       r'[Uu][Aa][Rr][Tt]'),
    ('工程菜单',   r'evm|EVM|Evm|FACTORY|factory|FACT_|DebugMode|Adjust|adjust|inspect'),
    ('镜头',       r'[Ll]ens|LENS|zoom|Zoom|ZOOM|OIS|ois'),
    ('电池电源',   r'[Bb]attery|CHARGE|charge|Power|power|PMIC|voltage|temp|TEMP|Overheat'),
    ('koutei',     r'koutei|DYC|dyc|TV_PIC|LCD_PIC'),
    ('EEPROM参数', r'EEP|eep|Eeprom|E2P|adjust_data|Adj|adj_'),
    ('文件系统',   r'[Ff]ile|FileSys|folder|Folder|DCIM|JPG|jpg|jpeg|DNG|exif|Exif'),
]
MOD_RE = [(name, re.compile(p)) for name, p in MODS]

def classify(s):
    r = []
    for name, rx in MOD_RE:
        if rx.search(s):
            r.append(name)
    return r

# ---------- 函数数直方图（重算）----------
import csv
entries = []
with open('/work/output/decompiled/program/_index.csv', newline='') as f:
    for row in csv.DictReader(f):
        entries.append(int(row['address'], 16))
fhist = collections.Counter((a - BASE) // CH for a in entries)

# ---------- 输出草稿 ----------
print('=' * 110)
for b in sorted(set(list(bins.keys()) + [k for k in fhist if fhist[k] > 0])):
    cnt = bins.get(b, {})
    mods = collections.Counter()
    for sva, c in cnt.items():
        s = strs.get(sva, '?')
        for m in classify(s):
            mods[m] += c
    total = sum(cnt.values())
    top = sorted(cnt.items(), key=lambda kv: -kv[1])[:14]
    print(f'\n## 区间 file 0x{b*CH:06x}..0x{(b+1)*CH:06x}  VA 0x{BASE+b*CH:08x}..0x{BASE+(b+1)*CH:08x}  '
          f'函数{fhist.get(b,0)}  串引用{total}')
    if mods:
        print('   模块分:', ' '.join(f'{m}:{c}' for m, c in mods.most_common(6)))
    for sva, c in top:
        print(f'   [x{c}] {strs.get(sva, "?")[:76]}')
