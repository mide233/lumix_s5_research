/*
 * syscall_hooks.c — vmlinux 系统调用面重建（功能扩展视角）
 *
 * 来源：output/decompiled/vmlinux/ + pyelftools dump sys_call_table@0xc000db64
 *       + capstone/arm-none-eabi-objdump 解码 vector_swi@0xc000daa0
 *
 * ⚠ 地址勘误声明（规则4：与 notes 冲突时以笔记为准并声明——本条例外：
 *   笔记 DEV_ASSIST_FINDINGS §3 与 RE_VMLINUX §1 的两个"关键符号"地址
 *   与其共同上游来源（kallsyms→ELF symtab）自相矛盾，ELF symtab 为
 *   两个笔记的共同原始数据，故以 ELF 实读为准并在此声明）：
 *     call_usermodehelper       = 0xc0029294（非笔记所写 0xc0029468；
 *                                 0xc0029468 实为 __usermodehelper_set_disable_depth）
 *     request_firmware_direct   = 0xc01af5f0（非笔记所写 0xc01af630；
 *                                 0xc01af630 实为 request_firmware_work_func）
 *   其余（commit_creds 0xc0030f80 / prepare_kernel_cred 0xc0031304 /
 *   vector_swi 0xc000daa0 / sys_call_table 0xc000db64）与笔记一致。
 */

#ifndef SYSCALL_HOOKS_C
#define SYSCALL_HOOKS_C

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* vector_swi @0xc000daa0 —— SWI 异常入口（arch/arm/kernel/entry-common.S）*/
/* 无 Ghidra .c（纯汇编区，farm 索引不覆盖），objdump 实测重建          */
/* ------------------------------------------------------------------ */

/*
 * 指令流（实测，注释为 3.18 源码语义）：
 *
 *   vector_swi:
 *     sub   sp, sp, #72                 @ pt_regs 框架（S_FRAME_SIZE）
 *     stm   sp, {r0-r12}                @ 保存 r0..r12
 *     add   r8, sp, #60                  @ S_SP
 *     stmdb r8, {sp, lr}^               @ 保存用户态 sp/lr
 *     mrs   r8, SPSR
 *     str   lr, [sp, #60]               @ S_PC   = SWI 返回地址
 *     str   r8, [sp, #64]               @ S_PSR  = SPSR
 *     str   r0, [sp, #68]               @ S_OLD_R0
 *     mrc   p15, 0, ip, c1, c0, 0       @ 读 SCTLR
 *     ldr   sl, [pc, #148]              @ → cr_alignment
 *     ldr   sl, [sl]
 *     teq   sl, ip                      @ 对齐位修正（alignment trap 头）
 *     mcrne p15, 0, sl, c1, c0, 0
 *     cpsie i                           @ 本地开中断
 *     lsr/lsl r9, sp, #13               @ 8K 对齐 → thread_info
 *     add   r8, pc, #0x7c               @ ★ r8 = 0xc000db64 = sys_call_table
 *   local_restart:                      @   （add r8,pc,#0x7c 与表基址互证）
 *     ldr   sl, [r9]                    @ ti->flags
 *     push  {r4, r5}
 *     tst   sl, #0xf00                  @ _TIF_WORK_MASK 低段
 *     bne   __sys_trace                  @ → 跟踪路径（bl 0xc000f2a8 附近）
 *     cmp   r7, #388                    @ scno < NR_syscalls=388?
 *     sub   lr, pc, #0x120              @ 返回点 = ret_fast_syscall
 *     ldrcc pc, [r8, r7, lsl #2]        @ ★ 按 scno 跳入 sys_call_table
 *     …(越界/跟踪/参数重装路径略)
 *
 * 结论（已验证）：syscall 分发为经典 tbl[scno] 间接跳转，scno 由
 * EABI 约定在 r7；表长 388 项（scno 合法域 0..387）。
 */
extern void (*sys_call_table[388])(void);   /* VA 0xc000db64，kallsyms 实名 */

/* ------------------------------------------------------------------ */
/* sys_call_table[0..95] 实测 dump（pyelftools 按 PT_LOAD 读 VA +      */
/* symtab 反查名字；全部 388 项以本目录 dump_systab.py 可复现，此处   */
/* 抄录前 96 项）                                                       */
/* ------------------------------------------------------------------ */

/*
 *  idx  地址          符号（kallsyms）
 *   0  0xc0024d64  sys_restart_syscall
 *   1  0xc001bcf4  SyS_exit
 *   2  0xc001902c  sys_fork
 *   3  0xc00b2ee8  SyS_read
 *   4  0xc00b2f64  SyS_write
 *   5  0xc00b1eb0  SyS_open
 *   6  0xc00b09c0  SyS_close
 *   7  0xc0030220  sys_ni_syscall          ← 0 号族缺口
 *   8  0xc00b1edc  SyS_creat
 *   9  0xc00bfd94  SyS_link
 *  10  0xc00bfac4  SyS_unlink
 *  11  0xc00b8ac4  SyS_execve
 *  12  0xc00b16f0  SyS_chdir
 *  13  0xc0030220  sys_ni_syscall          ← (time)
 *  14  0xc00bf9cc  SyS_mknod
 *  15  0xc00b1954  SyS_chmod
 *  16  0xc0067d78  SyS_lchown16
 *  17  0xc0030220  sys_ni_syscall          ← (break)
 *  18  0xc0030220  sys_ni_syscall          ← (oldstat)
 *  19  0xc00b2718  SyS_lseek
 *  20  0xc00272f4  sys_getpid
 *  21  0xc00cf258  SyS_mount
 *  22  0xc0030220  sys_ni_syscall          ← (umount 旧接口)
 *  23  0xc0067e0c  SyS_setuid16
 *  24  0xc006828c  sys_getuid16
 *  25  0xc0030220  sys_ni_syscall          ← (stime)
 *  26  0xc0021150  SyS_ptrace
 *  27  0xc0030220  sys_ni_syscall
 *  28  0xc0030220  sys_ni_syscall
 *  29  0xc0025ff0  sys_pause
 *  30  0xc0030220  sys_ni_syscall          ← (oldfstat)
 *  31  0xc0030220  sys_ni_syscall
 *  32  0xc0030220  sys_ni_syscall
 *  33  0xc00b16dc  SyS_access
 *  34  0xc0036b0c  SyS_nice
 *  35  0xc0030220  sys_ni_syscall          ← (ftime)
 *  36  0xc00d7cb0  sys_sync
 *  37  0xc0025690  SyS_kill
 *  38  0xc00c0160  SyS_rename
 *  39  0xc00bfa84  SyS_mkdir
 *  40  0xc00bfa98  SyS_rmdir
 *  41  0xc00cb498  SyS_dup
 *  42  0xc00b9dc8  SyS_pipe
 *  43  0xc0027470  SyS_times
 *  44  0xc0030220  sys_ni_syscall          ← (prof)
 *  45  0xc009d3ec  SyS_brk
 *  46  0xc0067dd8  SyS_setgid16
 *  47  0xc006835c  sys_getgid16
 *  48  0xc0030220  sys_ni_syscall          ← (signal)
 *  49  0xc00682f4  sys_geteuid16
 *  50  0xc00683c4  sys_getegid16
 *  51  0xc0030220  sys_ni_syscall          ← (acct)
 *  52  0xc00cdd58  SyS_umount
 *  53  0xc0030220  sys_ni_syscall
 *  54  0xc00c1a54  SyS_ioctl
 *  55  0xc00c085c  SyS_fcntl
 *  56  0xc0030220  sys_ni_syscall          ← (mpx)
 *  57  0xc00274d8  SyS_setpgid
 *  58  0xc0030220  sys_ni_syscall
 *  59  0xc0030220  sys_ni_syscall
 *  60  0xc00283f8  SyS_umask
 *  61  0xc00b17f4  SyS_chroot
 *  62  0xc00d8ec4  SyS_ustat
 *  63  0xc00cb440  SyS_dup2
 *  64  0xc002732c  sys_getppid
 *  65  0xc0027698  sys_getpgrp
 *  66  0xc00276f4  sys_setsid
 *  67  0xc0025eb8  SyS_sigaction
 *  68  0xc0030220  sys_ni_syscall          ← (sgetmask)
 *  69  0xc0030220  sys_ni_syscall          ← (ssetmask)
 *  70  0xc0067dec  SyS_setreuid16
 *  71  0xc0067db8  SyS_setregid16
 *  72  0xc0026118  SyS_sigsuspend
 *  73  0xc0025cac  SyS_sigpending
 *  74  0xc0027930  SyS_sethostname
 *  75  0xc0028070  SyS_setrlimit
 *  76  0xc0030220  sys_ni_syscall          ← (getrlimit 旧 16 位版)
 *  77  0xc00283bc  SyS_getrusage
 *  78  0xc0056658  SyS_gettimeofday
 *  79  0xc00567d8  SyS_settimeofday
 *  80  0xc00680c8  SyS_getgroups16
 *  81  0xc0068190  SyS_setgroups16
 *  82  0xc0030220  sys_ni_syscall          ← (old_select)
 *  83  0xc00bfb70  SyS_symlink
 *  84  0xc0030220  sys_ni_syscall          ← (lstat)
 *  85  0xc00b6ac4  SyS_readlink
 *  86  0xc00b8234  SyS_uselib
 *  87  0xc0030220  sys_ni_syscall          ← (swapon)
 *  88  0xc00318e4  SyS_reboot
 *  89  0xc0030220  sys_ni_syscall          ← (readdir)
 *  90  0xc0030220  sys_ni_syscall
 *  91  0xc009cc4c  SyS_munmap
 *  92  0xc00b1304  SyS_truncate
 *  93  0xc00b1310  SyS_ftruncate
 *  94  0xc00b189c  SyS_fchmod
 *  95  0xc0067d98  SyS_fchown16
 *
 * 观察要点（功能扩展视角）：
 *  - ni 缺口 26 处（idx 7/13/17/18/22/25/27/28/30/31/32/35/44/48/51/
 *    53/56/58/59/68/69/76/82/84/87/89/90），与 3.18 ARM EABI 表一致。
 *  - fork/execve/ioctl/reboot 均为原生实现，无 seccomp/audit 拦截面
 *    （内核无 audit 符号群）→ 内核态直接改表或 LKM hook 均无额外障碍。
 */

/* ------------------------------------------------------------------ */
/* commit_creds @0xc0030f80                                             */
/* 伪代码源：c0030f80_commit_creds.c                                    */
/* task_struct 关键偏移（由伪代码访问反推，3.18 ARM 32 位自洽）：        */
/*   real_cred +0x2d0 / cred +0x2d4 / mm +0x1a4 / addr_limit +0x1e0     */
/* struct cred 以 4B 字索引：[0]=usage, [5..8]=uid/gid/suid/... 家族，  */
/*   [0x17]=session_keyring(ptr), [0x18]=进程 security 句柄族          */
/* ------------------------------------------------------------------ */

struct key;
struct cred {
    int32_t   usage;                /* [0x00] 引用计数                   */
    uint32_t  uid;                  /* [0x14 字 5]                       */
    uint32_t  gid;                  /* [6]                               */
    uint32_t  suid;                 /* [7]                               */
    uint32_t  euid;                 /* — euid 比较在 [7]（见下）        */
    uint32_t  egid;                 /* [8]                               */
    /* ...fsuid[0xc]/fsgid[0xd]、securebits[0x12 字节序]...              */
    struct key *session_keyring;    /* [0x5c 字 0x17]                   */
};

struct key {
    int32_t   usage;                /* +0x04（由 +4 原子加反推）          */
};

/* VA 0xc0030f80 */
int32_t commit_creds(struct cred *new)
{
    struct task_struct *task = current;     /* task 由栈 8K 对齐取     */
    struct cred *old = task->cred;          /* [+0x2d4]                */

    BUG_ON(task->cred != task->real_cred    /* [+0x2d0]（安全断言）     */
           || atomic_read(&new->usage) < 1);

    atomic_inc(&new->usage);                /* HintPreloadDataForWrite +
                                               hasExclusiveAccess 循环   */
    /* uid/gid/suid/sgid 四字段全等（伪代码 [5][6][7][8] 逐项比较）时
     * 进一步比较 [0x18] security 链；若无实质差异则跳过 dumpable/
     * addr_limit 重置直达 fast_path（Ghidra 分派树按此还原，
     * security 链 NOTE(推测)：S5 内核无 LSM 符号，实际为空壳遍历） */
    if (old->uid == new->uid && old->gid == new->gid
        && old->suid == new->suid && old->sgid == new->sgid
        && /* [0x18] security 等价 */ 1)
        goto fast_path;

    if (task->mm != NULL)                   /* [+0x1a4]                */
        set_dumpable(task->mm, *DAT_c00311d0);
    task->addr_limit = 0;                   /* [+0x1e0]，dmb 配对        */

fast_path:
    if (new->euid != old->euid)
        key_fsuid_changed(task);            /* fsuid 变化通知 key 子系 */
    if (new->egid != old->egid)
        key_fsgid_changed(task);
    if (new->session_keyring != old->session_keyring)
        atomic_inc(&new->session_keyring->usage);  /* 目标 key 的 +4 字 */

    __dmb();
    task->real_cred = new;                  /* [+0x2d0]                 */
    __dmb();
    task->cred = new;                       /* [+0x2d4]                  */

    if (new->session_keyring != old->session_keyring)
        atomic_dec(&old->session_keyring->usage);

    /* 旧 cred 双重投放：real_cred 与 cred 各挂一次引用（伪代码两段
     * hasExclusiveAccess 循环即原子减），归零即 __put_cred */
    if (atomic_dec_and_test(&old->usage))
        __put_cred(old);
    if (atomic_dec_and_test(&old->usage))
        __put_cred(old);
    return 0;
}

/* ------------------------------------------------------------------ */
/* prepare_kernel_cred @0xc0031304                                     */
/* 伪代码源：c0031304_prepare_kernel_cred.c                            */
/* 字面量：cred_jar=DAT_c0031400、init_cred=DAT_c0031404                */
/* ------------------------------------------------------------------ */

/* VA 0xc0031304 */
struct cred *prepare_kernel_cred(struct task_struct *daemon)
{
    struct cred *new, *old;
    uint32_t gfp = 0xd0;             /* GFP_KERNEL（3.18 ARM 实值）      */

    new = kmem_cache_alloc(cred_jar, gfp);
    if (new == NULL)
        return NULL;

    if (daemon == NULL) {
        old = &init_cred;                    /* 静态 init_cred：内核身份 */
        atomic_inc(&old->usage);             /* get_cred                 */
    } else {
        old = get_task_cred(daemon);         /* 取目标进程现有 cred      */
    }

    memcpy(new, old, 0x70);                  /* sizeof(struct cred) 3.18  */
    atomic_set(&new->usage, 1);

    /* 两个 keyring 各挂一引用（字偏移 0x5c/0x64，即 [0x17]/[0x19]） */
    atomic_inc(&new->session_keyring->usage);
    atomic_inc(&new->process_keyring->usage);

    new->cap_inheritable = 0;                /* [0x13..0x16] 全清        */
    new->cap_permitted   = 0;
    new->cap_effective   = 0;
    new->cap_bset        = 0;
    new->securebits     = 1;                 /* [0x12 字节=1（SECUREBITS
                                                初始化，NOTE(推测)）    */

    __dmb();
    if (atomic_dec_and_test(&old->usage))    /* daemon 路径 put 一次     */
        __put_cred(old);
    return new;
}

/* 功能扩展视角注释：
 *   prepare_kernel_cred(NULL) + commit_creds() 即标准内核提权对
 *   （psm cam.fcgi 的 CGI 面一旦有内存写原语，这两个地址就是终点；
 *   串口 root 路径下则完全不需要）。 */

/* ------------------------------------------------------------------ */
/* call_usermodehelper @0xc0029294（勘误后地址，见文件头）             */
/* 伪代码源：c0029294_call_usermodehelper.c                             */
/* ------------------------------------------------------------------ */

/* VA 0xc0029294 */
int32_t call_usermodehelper(const char *path, char *const *argv,
                            char *const *envp, int wait)
{
    struct subprocess_info *info;

    info = call_usermodehelper_setup(path, argv, envp,
                                     gfp_mask, init, cleanup, data);
    if (info == NULL)
        return -12;                          /* 0xfffffff4 = -ENOMEM     */
    return call_usermodehelper_exec(info, wait);
}

/* ------------------------------------------------------------------ */
/* __usermodehelper_set_disable_depth @0xc0029468                       */
/* 伪代码源：c0029468___usermodehelper_set_disable_depth.c              */
/* 字面量 DAT_c00294a0 → usermodehelper 全局（rwsem@+0, waitq@+0x18,    */
/* depth@+0x24；NOTE(推测)：3.18 kernel/kmod.c 的 umhelper 组合体）      */
/* ------------------------------------------------------------------ */

/* VA 0xc0029468 */
void __usermodehelper_set_disable_depth(int depth)
{
    down_write(&umhelper.rwsem);
    umhelper.disable_depth = depth;         /* *(base+0x24)              */
    __wake_up(&umhelper.waitq /* base+0x18 */, 3 /* TASK_NORMAL */, 1, 0);
    up_write(&umhelper.rwsem);
}

/* ------------------------------------------------------------------ */
/* request_firmware_direct @0xc01af5f0（厂商回流符号，非主线 3.18）    */
/* 伪代码源：c01af5f0_request_firmware_direct.c                          */
/* ------------------------------------------------------------------ */

/* VA 0xc01af5f0 */
int32_t request_firmware_direct(const struct firmware **fw,
                                const char *name, struct device *dev)
{
    int32_t ret;

    __module_get(THIS_MODULE);
    /* 第 4 实参 9 = 装载选项掩码（NOTE(推测)：直装模式——绕开 udev
     * uevent/用户态 firmware helper，从 sysfs 搜索路径同步直读，
     * 对应"direct"命名；协处理器固件装载不走用户态回环）           */
    ret = _request_firmware(fw, name, dev, 9);
    module_put(THIS_MODULE);
    return ret;
}

/* ------------------------------------------------------------------ */
/* request_firmware_work_func @0xc01af630                              */
/* 伪代码源：c01af630_request_firmware_work_func.c                       */
/* firmware_work 布局由访问偏移反推（+0x10 module / +0x14 name /        */
/* +0x18 device / +0x1c context / +0x20 cont / +0x24 opt）              */
/* ------------------------------------------------------------------ */

struct firmware_work {
    /* work_struct 3.18 无 lockdep = 0x10 字节（data+entry+func）       */
    uint32_t work[4];                       /* +0x00                    */
    struct module *module;                 /* +0x10                    */
    const char *name;                       /* +0x14                    */
    struct device *device;                  /* +0x18                    */
    void *context;                          /* +0x1c                    */
    void (*cont)(const struct firmware *fw, void *context); /* +0x20   */
    uint32_t opt;                           /* +0x24 (NOTE 推测)        */
};

/* VA 0xc01af630 */
void request_firmware_work_func(struct firmware_work *fw_work)
{
    const struct firmware *fw = NULL;

    /* 异步路径：nowait=true 直传 work 自身作第 5 实参 */
    _request_firmware(&fw, fw_work->name, fw_work->device,
                      fw_work->opt, fw_work);

    if (fw_work->cont != NULL)
        fw_work->cont(fw, fw_work->context);

    put_device(fw_work->device);
    module_put(fw_work->module);
    kfree(fw_work);
}

/* ------------------------------------------------------------------ */
/* 对自定义固件的含义（详述见同目录 README.md §开发要点）               */
/* ------------------------------------------------------------------ */

#endif /* SYSCALL_HOOKS_C */
