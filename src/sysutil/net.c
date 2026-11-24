/*
 * net —— LUMIX DC-S5 rootfs2 用户态守护"总启动器"
 * 重建自 Ghidra 反编译产物 output/decompiled/net/（V29 固件，ARM EABI5 Cortex-A7）
 * 原始二进制: output/decrypted_extracted/rootfs2/usr/pvc/bin/net (5552B, 已剥离符号)
 * 由 rootfs1 的 /etc/init.d/netstart 以 root 执行（notes/CANDIDATE_PATHS_CHECKLIST.md 已证）。
 *
 * 一句话职责：fork 出 7 个网络侧守护子进程（picm/link/psm/lvdp/nws/bt/linuxutil），
 * 然后永久 sleep 充当"不会退出"的父进程；SIGCHLD 由收割器回收，不重启子进程。
 *
 * 核心发现：
 *  1) psm（相机 API/流核心，root 权限）正是本进程的子进程 —— 7 个 execl 表项在
 *     .data 0x208a8（已用 readelf+strings 对拍二进制确证）。
 *  2) sleep(10000) 双重循环 = 主动"睡死"，无 watchdog、无重启逻辑 —— 杀掉某个子进程
 *     不会被拉起（自定义固件可安全替换/终止任一子进程）。
 *  3) SIGCHLD handler 只做 waitpid(WNOHANG) 批量回收，对退出码零处理。
 *
 * 与自定义固件的关系：要替换某个守护（例如塞自己的 lvdp/ptpip 变体），直接改名放
 * /usr/pvc/bin 下同名文件即可 —— net 只按文件名 execl（PATH=/usr/pvc/bin 之外按
 * execl(path,path) 相对路径语义，实际依赖 netstart 的 cwd/PATH 环境即 /usr/pvc/bin）。
 */

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* 常量                                                                */
/* ------------------------------------------------------------------ */

/* execl 目标表（.data @0x208a8，7 项；.rodata 字符串 0x10730..0x10754 实证） */
static const char *const kChildPrograms[7] = {
    "picm",       /* LUMIX CLUB 云守护 */
    "link",       /* C++ Wi-Fi STA/AP 链路管理 */
    "psm",        /* 相机 API/流核心（root，其余守护的总上游） */
    "lvdp",       /* liveview MJPEG/音频推流（见 transfer/lvdp.c） */
    "nws",        /* 网络服务停止器 */
    "bt",         /* 蓝牙栈（mtkbt/hci_cmd 的父进程） */
    "linuxutil",  /* AES-256-CBC/PBKDF2 加密服务（见 sysutil/linuxutil.c） */
};

/* SIGCHLD = 17（0x11），Linux ARM 通用 */
#define SIGCHLD_NO        17
#define WNOHANG_FLAG      1
/* main 里 sigaction.sa_flags = 0x10000001 = SA_RESTART|SA_NOCLDSTOP */
#define SA_FLAGS_MAIN     0x10000001

/* ------------------------------------------------------------------ */
/* 函数重建                                                             */
/* ------------------------------------------------------------------ */

/*
 * sigchld_reaper —— SIGCHLD 回收器  /* VA 0x00010654 */
 * 行为：循环 waitpid(-1, status, WNOHANG) 直到没有更多僵尸。
 * 退出码/信号完全不分析（调用方无从知晓子进程为何死）。
 */
void sigchld_reaper(void)
{
    int status[2];
    pid_t got;

    do {
        got = waitpid(-1, status, WNOHANG_FLAG);
    } while (got > 0);                      /* 收到 1 个就继续收，直到无僵尸 */
}

/*
 * main  /* VA 0x0001044c */
 * 全流程：
 *   1. sigaction(SIGCHLD) 注册收割器（sa_flags=SA_RESTART|SA_NOCLDSTOP）；
 *   2. printf("NET process start. [%d]\n", getpid())；
 *   3. 连续 fork 7 次，子进程各自 execl(kChildPrograms[i], 同名, NULL)，
 *      execl 失败 perror("execl") 后 exit(-1)（子进程体）；
 *   4. 父进程进入 sleep(10000)+sleep(10000) 死循环。
 * 反编译噪声清理：原伪代码把 sigaction 结构放在 33 项 union 数组里、
 * sa_handler 即 FUN_00010654、sa_flags 落在尾部 local_18；重写为语义形式。
 */
void net_main(void)
{
    struct sigaction sa = { .sa_handler = sigchld_reaper, .sa_flags = SA_FLAGS_MAIN };
    pid_t pid;
    int i;

    sigaction(SIGCHLD_NO, &sa, NULL);

    printf("NET process start. [%d] \n", getpid());

    for (i = 0; i < 7; i++) {
        pid = fork();
        if (pid == -1) {
            perror("fork");
            continue;
        }
        if (pid == 0) {                     /* 子进程：换身，不回来 */
            printf("fork  exec = %s \n", kChildPrograms[i]);
            execl(kChildPrograms[i], kChildPrograms[i], NULL);
            perror("execl");               /* execl 只有失败才返回 */
            exit(-1);
        }
        /* 父进程继续 fork 下一个 */
    }

    for (;;) {                              /* 睡死，永不退出 */
        sleep(10000);
        sleep(10000);
    }
}

/*
 * entry  /* VA 0x0001051c */
 * ELF 入口：__libc_start_main(main, argv, envp, fini=FUN_0001067c, DAT_000106e0)。
 */
void entry(int argc, char **argv, char **envp)
{
    __libc_start_main(net_main, argc, envp, fini_walker, (void *)0x106e0 /* .fini */, 0);
    abort();                                /* __libc_start_main 不返回 */
}

/*
 * fini_walker  /* VA 0x0001067c */
 * _DT_FINI：遍历 .fini_array（@0x20768，1 项）逐个调用。
 */
void fini_walker(void)
{
    void (**fp)(void) = (void (**)(void))0x20768;
    int i;

    _DT_INIT();                             /* 先跑 .init（0x1039c，空） */
    for (i = 0; i < 1; i++) {
        fp++;
        (*fp)();
    }
}

/* 辅助/空函数（保留完整性） */
void gmon_stub(void)      /* VA 0x00010558 */ { __gmon_start__(); }
void empty_fini_0(void)  /* VA 0x0001057c */ { /* _FINI_0 哨兵，空 */ }
void empty_init_0(void)  /* VA 0x00010620 */ { /* _INIT_0，空（Ghidra 亦示 unreachable） */ }
