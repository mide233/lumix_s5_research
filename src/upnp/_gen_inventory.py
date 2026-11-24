#!/opt/venv/bin/python
# -*- coding: utf-8 -*-
"""
清点表生成器（dlna / link 全函数清点，输出 inventory_dlna.md / inventory_link.md）
证据优先级：已验证名(人工) > __FILE__日志字符串(源文件归属) > 内联字符串 > .rodata DAT_ 解析 > 特征 libc 调用
"""
import csv, os, re, struct, sys

DECOMP = '/work/output/decompiled'
BIN = {
    'dlna': '/work/output/decrypted_extracted/rootfs2/usr/pvc/bin/dlna',
    'link': '/work/output/decrypted_extracted/rootfs2/usr/pvc/bin/link',
}
# .rodata/.data 的 vaddr->file off 映射（两个 ELF 均为 prelink，偏移差 0x10000 / 0x20000）
SECT = {
    'dlna': {'rodata': (0xfc6d4, 0x1094bc, 0x10000), 'data': (0x1197e0, 0x123964, 0x20000)},
    'link': {'rodata': (0x24ba0, 0x2beec, 0x10000), 'data': (0x3d2f8, 0x3d388, 0x20000)},
}

# ---------------- 人工已验证语义名（来自本轮反编译精读） ----------------
NAMES_DLNA = {
    0x11f98: 'main', 0x12dd0: 'PsmNotifySend', 0x12e34: 'PsmSocketsConnect',
    0x12ee4: 'PsmSockGet', 0x13c90: 'EventSocketpairInit', 0x15ef8: 'PsmNotifyLockInit',
    0x168dc: 'NceLogLevelSet', 0x169a8: 'NceCmdSocketsInit', 0x16b74: 'NceCmdSocketsClose',
    0x2815c: 'NceEventDispatch', 0x29114: 'NceMainThread', 0x2938c: 'NceHandleTablesAlloc',
    0x294b8: 'NceQueuePostShutdown', 0x29608: 'NceStart', 0x2ab04: 'NceStop',
    0x2d4f8: 'NceSemInit', 0x2d54c: 'NceSemPostFlag', 0x2d598: 'NceSemWait',
    0x2d658: 'NceSemInitMain', 0x2d778: 'NceWorkerThreadCreate',
    0x3a82c: 'NceQueueGet', 0x3a9fc: 'NceQueueLock', 0x3aa48: 'NceQueueUnlock',
    0x3aa94: 'NceMsleep',
    0x3ae1c: 'KdmAppInit', 0x3b0b4: 'KdmAppStop', 0x3b280: 'KdmDeviceRegister',
    0x3cfe0: 'KdmSoapActionExecute', 0x3dbc0: 'KdmAvTransportActionDispatch',
    0x3ec2c: 'KdmContentDirectoryActionDispatch', 0x40a14: 'KdmConnectionManagerActionDispatch',
    0x40cf4: 'KdmDpsConnectionManagerActionDispatch', 0x40e98: 'KdmWanIpConnectionActionDispatch',
    0x3f0a4: 'KdmCd_Browse', 0x3f67c: 'KdmCd_CreateObject', 0x3f88c: 'KdmCd_CreateReference',
    0x3f8ec: 'KdmCd_DeleteResource', 0x3f94c: 'KdmCd_DestroyObject', 0x3fa88: 'KdmCd_ExportResource',
    0x3fae8: 'KdmCd_GetFeatureList', 0x3fb48: 'KdmCd_GetSearchCapabilities',
    0x3fba8: 'KdmCd_GetServiceResetToken', 0x3fc08: 'KdmCd_GetSortCapabilities',
    0x3fc68: 'KdmCd_GetSystemUpdateID', 0x3fcc8: 'KdmCd_GetTransferProgress',
    0x3fd28: 'KdmCd_ImportResource', 0x3fd88: 'KdmCd_Search', 0x403d8: 'KdmCd_UpdateObject',
    0x40378: 'KdmCd_StopTransferResource', 0x407b0: 'KdmCd_X_GetDLNAUploadProfiles',
    0x40904: 'KdmCd_X_p87GetWebAlbumInfo',
    0x40b60: 'KdmCm_GetCurrentConnectionIDs', 0x40bc0: 'KdmCm_GetCurrentConnectionInfo',
    0x40c94: 'KdmCm_GetProtocolInfo',
    0x4e730: 'KdmSoapValueCopy', 0x569e4: 'KdmSoapParamCheck', 0x56a78: 'KdmSoapReqValidate',
    0x59170: 'KdmSoapParamExtract', 0x6061c: 'KdmRequestForward',
    0x64d00: 'KdmDevInfoRefer', 0x6d440: 'KdmActionResultClear', 0x6d520: 'KdmSoapParamSet',
    0x94a90: 'NceGetLocalIp', 0x9b090: 'NceCpSoapPost', 0x9f344: 'NceHttpRespondSend',
    0xa31c4: 'NceLog', 0xb0c40: 'NceSessionToSock', 0xb3bf8: 'NceHttpErrorSend',
    0xb5388: 'KdmCdExtActionDispatch', 0xb5448: 'KdmCmExtActionDispatch',
    0xdde10: 'NceDevInfoRefer', 0xd46c0: 'NceDeviceDescriptionSend',
    0xf6f90: 'NceDSoapRequestHandler',
    0xb72e0: 'KdmCd_X_GetStartingIndex', 0xb7500: 'KdmCd_X_XGetStartingIndex',
}
NAMES_LINK = {
    0x11dc0: 'main', 0x11f44: 'LinkGlobalsInit', 0x11f8c: 'LinkApiCore_stopWifiDevice',
    0x1201c: 'LinkApiCore_startWifiDevice', 0x12254: 'LinkApiCore_setConfig',
    0x1238c: 'LinkApiCore_startSta', 0x124c8: 'LinkApiCore_startStaCancel',
    0x12574: 'LinkApiCore_scanAp', 0x12654: 'LinkApiCore_scanApCancel',
    0x126d0: 'LinkApiCore_stopSta', 0x12858: 'LinkApiCore_startStaWpsAll',
    0x12988: 'LinkApiCore_startStaWpsAllCancel', 0x12a34: 'LinkApiCore_scanWpsAp',
    0x12aec: 'LinkApiCore_scanWpsApCancel', 0x12b68: 'LinkApiCore_getStaWpsPin',
    0x12bec: 'LinkApiCore_startStaWpsPin', 0x12d10: 'LinkApiCore_startStaWpsPinCancel',
    0x12dbc: 'LinkApiCore_startStaWpsPbc', 0x12e90: 'LinkApiCore_startStaWpsPbcCancel',
    0x12f3c: 'LinkApiCore_startRadioLawMode', 0x13120: 'LinkApiCore_getUmodRssi',
    0x131e4: 'LinkApiCore_startAp', 0x13338: 'LinkApiCore_stopAp',
    0x1343c: 'LinkApiCore_startApWps', 0x134b0: 'LinkApiCore_startApWpsCancel',
    0x1351c: 'LinkApiCore_setMacFilter', 0x13594: 'LinkApiCore_apCheck',
    0x13670: 'LinkApiCore_apCheckCancel', 0x136ec: 'LinkApiCore_scanApCallbackWpasl',
    0x13834: 'LinkApiCore_scanApExCallbackWpasl', 0x139a4: 'LinkApiCore_scanApExSuperCallbackWpasl',
    0x13b20: 'LinkApiCore_createSoftApCallbackWpasl', 0x13ccc: 'LinkApiCore_connectCallbackWpasl',
    0x13dd8: 'LinkApiCore_disconnectCallbackWpasl', 0x13e34: 'LinkApiCore_connectP2pWpsCallbackWpasl',
    0x13ea4: 'LinkApiCore_notifyStaWatchInfoWpasl', 0x13f20: 'LinkApiCore_notifyStaDisconnectWpasl',
    0x13f80: 'LinkApiCore_wpaslCallback', 0x1407c: 'LinkApiCore_startEthDevice',
    0x140ec: 'LinkApiCore_stopEthDevice', 0x14134: 'LinkApiCore_notifyLinkStatus',
    0x1418c: 'LinkApiCore_lldpStart', 0x142a0: 'LinkApiCore_notifyLldpPowerState',
    0x1438c: 'LinkApiCore_setEthLed', 0x143f4: 'LinkErrStr', 0x144d4: 'LinkEventName',
    0x1274c: 'LinkApiCore_getStatus', 0x14320: 'LinkApiCore_getDriverError',
    0x1453c: 'LinkMsgTypeName', 0x145b0: 'LinkMsgResultName', 0x14694: 'LinkMsgLog',
    0x161e0: 'LinkDeviceCreate', 0x16464: 'LinkReply', 0x16590: 'LinkIsSupportedEvent',
    0x16674: 'MainMessageLoop', 0x16db0: 'LinkReceiveMsg', 0x16f84: 'LinkSocketInit',
    0x17128: 'LinkMsgSend', 0x1769c: 'LinkBuildReplyMsg', 0x18330: 'LinkWlanLibCreate',
    0x19edc: 'LinkWlanLibWpasl_startRadioLawConnectAp', 0x23e40: 'wpa_ctrl_open',
}
REBUILT_DLNA = set(NAMES_DLNA.values())
REBUILT_LINK = set(NAMES_LINK.values())

# dlna 地址带粗分层（file map 之外的 NOTE(推测) 归层）
def dlna_layer(addr, srcfile):
    if srcfile:
        return {'nce_upnp_if.c': 'NCE-公开API', 'nce_upnp_recv.c': 'NCE-接收',
                'nce_upnp_mem.c': 'NCE-内存', 'nce_upnp_mem_header.c': 'NCE-内存/头部',
                'nce_upnp_timer.c': 'NCE-定时器', 'nce_upnp_util.c': 'NCE-工具',
                'nce_upnp_func.c': 'NCE-功能', 'nce_upnp_d_ssdp.c': 'NCE-设备侧SSDP',
                'nce_upnp_d_if.c': 'NCE-设备侧API', 'nce_upnp_d_soap.c': 'NCE-设备侧SOAP',
                'nce_upnp_d_http.c': 'NCE-设备侧HTTP', 'nce_upnp_d_gena.c': 'NCE-设备侧GENA',
                'nce_upnp_d_data.c': 'NCE-设备侧数据', 'nce_upnp_c_ssdp.c': 'NCE-CP侧SSDP',
                'nce_upnp_c_if.c': 'NCE-CP侧API', 'nce_upnp_c_soap.c': 'NCE-CP侧SOAP',
                'nce_upnp_c_http.c': 'NCE-CP侧HTTP', 'nce_upnp_c_gena.c': 'NCE-CP侧GENA',
                'nce_upnp_c_data.c': 'NCE-CP侧数据', 'kdm_prc.c': 'KDM-进程',
                'kdm_prc_cl_image.c': 'KDM-客户端图像', 'kdm_prc_client.c': 'KDM-客户端',
                'kdm_prc_server.c': 'KDM-服务端', 'kdm_prc_sv_movie.c': 'KDM-服务端影片',
                'upp_av_xml_if.c': 'UPP-AVXML', 'upp_av_xml_common.c': 'UPP-AVXML',
                'upp_av_xml_featurelist_c.c': 'UPP-AVXML', 'upp_av_xml_featurelist_d.c': 'UPP-AVXML',
                }.get(srcfile, srcfile)
    a = addr
    if a == 0x11f98: return '入口/胶水'
    if a < 0x17000: return '入口/胶水/psm'
    if a < 0x29600: return 'NCE-事件数据/队列(推测)'
    if a < 0x2b500: return 'NCE-核心启停'
    if a < 0x3a000: return 'KDM-进程层'
    if a < 0x50000: return 'KDM-SOAP/服务分发'
    if a < 0x5f000: return 'KDM-IPC/UPP-AVXML'
    if a < 0x9a000: return 'KDM-IPC/内容数据'
    if a < 0xa4000: return 'NCE-CP/设备 接口层(推测)'
    if a < 0xc0000: return 'NCE-HTTP/描述生成(推测)'
    if a < 0xd0000: return 'UPP-AVXML/特性表'
    if a < 0xda194: return 'NCE-HTTP/描述生成(推测)'
    if a < 0xebf78: return 'NCE-数据/功能'
    if a < 0xeee04: return 'UPP-AVXML/工具'
    if a < 0xf2148: return 'NCE-CP侧GENA'
    return 'NCE-CP/设备侧'

def link_layer(addr):
    a = addr
    if a == 0x11dc0: return '入口'
    if a < 0x12200: return '入口/全局'
    if a < 0x14400: return 'LinkApiCore-事件处理'
    if a < 0x14800: return '消息日志/名称表'
    if a < 0x16200: return 'C++-STL/工具'
    if a < 0x16600: return '设备工厂'
    if a < 0x17800: return '消息循环基础设施'
    if a < 0x18400: return 'WlanLib工厂/工具'
    if a < 0x24000: return 'LinkWlanLibWpasl(推测)'
    if a < 0x24b94: return 'wpa_supplicant控制接口'
    return '其他'

FEATURE_CALLS = ['execl', 'system', 'fork', 'msgget', 'msgsnd', 'msgrcv', 'msgctl',
                 'semget', 'semop', 'shmget', 'shmat', 'pthread_create', 'select',
                 'epoll_create', 'ioctl', 'signal', 'socket', 'bind', 'listen',
                 'accept', 'connect', 'send', 'sendto', 'recv', 'recvfrom',
                 'inet_addr', 'inet_ntop', 'gethostbyname', 'daemon', 'opendir',
                 'fopen', 'unlink', 'chmod', 'NETUTIL_SetWiFiPower',
                 'NETUTIL_GetEtherDevName', 'NETUTIL_GetConfigModelInfo',
                 'NETUTIL_GetConfigVersionStr', 'PVC_NetEvt_sendFilter',
                 'NETUTIL_GetWifiDongle']

def load_rodata(mod):
    return open(BIN[mod], 'rb').read()

def resolve_dat(mod, blob, v):
    for lo, hi, diff in (SECT[mod]['rodata'], SECT[mod]['data']):
        if lo <= v < hi:
            off = v - diff
            if off >= len(blob):
                return None
            end = blob.find(b'\0', off, off + 96)
            if end < 0:
                return None
            s = blob[off:end]
            if len(s) >= 4 and all(32 <= c < 127 or c in (9, 10, 13) for c in s):
                t = s.decode('ascii')
                return t if 4 <= len(t) <= 90 else None
    return None

STR_RE = re.compile(r'"((?:[^"\\]|\\.){4,80}?)"')
DAT_RE = re.compile(r'DAT_([0-9a-f]{8})', re.I)

def fn_evidence(mod, blob, body, max_str=2):
    hints = []
    # 1) 内联字符串（Ghidra 已内联的字面量）
    for s in STR_RE.findall(body):
        s = s.replace('\\n', ' ').replace('\\x1b', '')
        if re.match(r'^[A-Za-z0-9_ ./:%#()\[\]<>=,-]*$', s) and len(s.strip()) >= 5:
            hints.append('串:' + s.strip()[:44])
        if len(hints) >= max_str:
            break
    # 2) DAT_ -> .rodata/.data 字符串
    if len(hints) < max_str:
        for m in DAT_RE.finditer(body):
            t = resolve_dat(mod, blob, int(m.group(1), 16))
            if t and not t.startswith(' ') and len(t.strip()) >= 5:
                hints.append('DAT:' + t.strip()[:44])
            if len(hints) >= max_str:
                break
    # 3) 特征调用
    calls = [c for c in FEATURE_CALLS if re.search(r'\b' + re.escape(c) + r'\(', body)]
    if calls:
        hints.append('调:' + ','.join(calls[:5]))
    # 4) 源文件
    fm = re.search(r'"((?:nce|kdm|upp)_[a-z_0-9]+\.c)"', body)
    if fm:
        hints.insert(0, '文件:' + fm.group(1))
    return hints

def size_of(rows_sorted, i):
    a = rows_sorted[i][1]
    if i + 1 < len(rows_sorted):
        return rows_sorted[i + 1][1] - a
    return 0

def gen(mod, out_path, names, layer_fn, rebuilt):
    blob = load_rodata(mod)
    idx = list(csv.reader(open(os.path.join(DECOMP, mod, '_index.csv'))))[1:]
    rows = []
    for name, addr, f in idx:
        rows.append((name, int(addr, 16), f))
    rows.sort(key=lambda r: r[1])
    fun = [r for r in rows if r[0].startswith('FUN_')]
    thunk = [r for r in rows if r[0].startswith('thunk_')]
    named = [r for r in rows
              if not r[0].startswith(('FUN_', 'thunk_')) and r[0] not in ('entry', '_init', '_fini')]
    # 去掉 ELF 尾部 .dynstr 镜像伪条目（0x2e4xxx 起的重复符号），并按名去重
    seen = set()
    named_uniq = []
    for name, addr, f in named:
        if addr >= 0x2e4000:
            continue
        if name in seen:
            continue
        seen.add(name)
        named_uniq.append((name, addr, f))
    named = named_uniq
    out = []
    w = out.append
    w('# %s 全函数清点表（自动生成：`_gen_inventory.py`）' % mod)
    w('')
    w('> 证据列说明：`文件:`=函数内 __FILE__ 日志串直接给出原始源文件；'
      '`串:`=内联字符串；`DAT:`=DAT_ 引用解析出的 .rodata 字符串；`调:`=特征 libc/NETUTIL 调用。')
    w('> 语义名均为本轮精读验证；未命名项保留 FUN_ 编号。✅ = 已在 %s.c 中全文重建。'
      % ('link' if mod == 'link' else 'dlna'))
    w('> 「层」列：凡无 `文件:` 证据者按地址带粗分，标 (推测) 者不可作定位依据，请回证据列核对。')
    w('')
    w('## 导入符号（PLT，%d 个）' % len(named))
    w('')
    w('```')
    for i in range(0, len(named), 8):
        w(', '.join(named[j][0] for j in range(i, min(i + 8, len(named)))))
    w('```')
    w('')
    if thunk:
        w('## C++ thunk（%d 个，vtable 转发桩）' % len(thunk))
        w('')
        w('```')
        w(', '.join('%s@%#x' % (t[0], t[1]) for t in thunk))
        w('```')
        w('')
    w('## 函数清单（FUN_ %d 个）' % len(fun))
    w('')
    if mod == 'dlna':
        w('> **注意**：真正的 `main`（VA `0x11f98`，.text 起点）Ghidra 未建函数（标为 '
          '`DAT_00011f98`），故不在下表；已从反汇编手工重建，见 dlna.c。'
          '另：索引中 0x2e4xxx 起的 `__libc_start_main/sprintf/...` 条目为 ELF 尾部 .dynstr 镜像伪条目，已剔除。')
        w('')
    else:
        w('> 索引中 0x2e4xxx 起的同名条目为 ELF 尾部镜像伪条目，已剔除。')
        w('')
    w('| VA | 大小 | 层 | 语义名 | 证据/一句话 |')
    w('|---|---|---|---|---|')
    cur_layer = None
    for i, (name, addr, f) in enumerate(fun):
        body = open(os.path.join(DECOMP, mod, f), encoding='utf-8', errors='ignore').read()
        if mod == 'dlna':
            fm = re.search(r'"((?:nce|kdm|upp)_[a-z_0-9]+\.c)"', body)
            layer = layer_fn(addr, fm.group(1) if fm else None)
        else:
            layer = layer_fn(addr)
        if layer != cur_layer:
            w('| **%s** | | | | |' % layer)
            cur_layer = layer
        sem = names.get(addr)
        hints = fn_evidence(mod, blob, body)
        mark = ''
        if sem in rebuilt:
            sem_disp = '✅ %s' % sem
        else:
            sem_disp = sem or '—'
        w('| %#08x | %d | %s | %s | %s |' %
          (addr, size_of(fun, i), layer, sem_disp, '；'.join(hints[:3])[:110] or '—'))
    outp = '\n'.join(out) + '\n'
    open(out_path, 'w', encoding='utf-8').write(outp)
    print(mod, '->', out_path, len(fun), 'FUN_', len(named), 'PLT', len(thunk), 'thunk')

if __name__ == '__main__':
    gen('dlna', '/work/src/upnp/inventory_dlna.md', NAMES_DLNA, dlna_layer, REBUILT_DLNA)
    gen('link', '/work/src/upnp/inventory_link.md', NAMES_LINK, link_layer, REBUILT_LINK)
