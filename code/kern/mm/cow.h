#ifndef __KERN_MM_COW_H__
#define __KERN_MM_COW_H__

#include <defs.h>
#include <mmu.h>
#include <vmm.h>

// 【T5 Challenge 1】Copy on Write。编译开关：Makefile 中 COW ?= 1 时定义 UCORE_COW；make COW=0 回到 fork 整页复制。
#ifdef UCORE_COW
#define COW_ENABLED 1
#else
#define COW_ENABLED 0
#endif

// ![image](../../../.vscode/image-comment/Screenshot-2026-12-03-215038.png)

// 给 la 换上一个“只属于本页表”的物理页并设置权限 perm：引用计数为 1 时直接改权限复用，否则分配新页复制内容
int cow_copy_page(pde_t *pgdir, uintptr_t la, uint32_t perm);

// 缺页处理：只处理用户可写 vma 中 PTE_COW 页的写缺页；处理成功返回 0，其余情况返回负数由调用者杀进程或 panic
int do_pgfault(struct mm_struct *mm, uint64_t cause, uintptr_t addr);

// SYS_cowctl 的内核实现，cmd 见 libs/cowctl.h
int do_cowctl(int cmd, uintptr_t addr, uintptr_t arg, uint32_t flags);

#endif /* !__KERN_MM_COW_H__ */
