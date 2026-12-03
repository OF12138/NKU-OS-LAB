#ifndef __LIBS_COWCTL_H__
#define __LIBS_COWCTL_H__

#include <defs.h>

/*
【T5 Challenge 1】COW 观察与 Dirty COW 模拟用的系统调用 SYS_cowctl 的接口，内核和用户程序共用。
sys_cowctl(cmd, addr, arg, flags)：
  COW_CMD_ENABLED      返回 1 表示内核按 COW 编译（make COW=1，默认），0 表示 fork 仍整页复制（make COW=0）
  COW_CMD_NR_FREE      返回当前空闲物理页数，用来比较 fork 前后的内存占用
  COW_CMD_QUERY        查询用户地址 addr 所在页的映射，把 struct cow_pte_info 写到用户地址 arg
  COW_CMD_FORCE_WRITE  模拟 Linux 写 /proc/self/mem（get_user_pages 带 FOLL_FORCE）：
                       内核绕过页表的写权限，把一个字节 arg 写进 addr，只读页也照写（写进私有副本）。
                       flags 见 COW_FW_*。
*/
#define COW_CMD_ENABLED     0
#define COW_CMD_NR_FREE     1
#define COW_CMD_QUERY       2
#define COW_CMD_FORCE_WRITE 3

#define COW_FW_BUGGY        0x1 // 用存在 Dirty COW 漏洞的旧逻辑（打破 COW 后丢掉“写”意图再查一次页表）
#define COW_FW_RACE         0x2 // 在“打破 COW”与“重新查页表”之间注入一次竞争：模拟另一线程 madvise(MADV_DONTNEED)

// 页表项中用户程序关心的位（与 kern/mm/mmu.h 一致，内核里用 static_assert 核对）
#define COW_PTE_V           0x001
#define COW_PTE_R           0x002
#define COW_PTE_W           0x004
#define COW_PTE_X           0x008
#define COW_PTE_U           0x010
#define COW_PTE_D           0x080
#define COW_PTE_COW         0x100 // RSW 软件保留位 bit 8：这一页是写时复制共享页

struct cow_pte_info
{
    uint64_t pa;    // 物理页起始地址
    uint32_t flags; // 页表项低 10 位
    int32_t ref;    // 物理页引用计数（有几个页表项映射它）
};

#endif /* !__LIBS_COWCTL_H__ */
