#include <defs.h>
#include <string.h>
#include <error.h>
#include <assert.h>
#include <stdio.h>
#include <riscv.h>
#include <mmu.h>
#include <memlayout.h>
#include <pmm.h>
#include <vmm.h>
#include <proc.h>
#include <cowctl.h>
#include <cow.h>

//lab5 challenge1 2411264
/*
【T5 Challenge 1】Copy on Write（写时复制）与 Dirty COW 模拟。

COW 的约定（与 pmm.c 的 copy_range、trap.c 的写缺页分支配合）：
  - fork 时 copy_range(share = 1) 不再复制数据页，而是让子进程映射父进程的同一个物理页（page_ref 加 1）；
    原本可写的页在父子两边都去掉 PTE_W、加上软件位 PTE_COW；
    原本只读的页（代码、只读数据）直接只读共享，不加 PTE_COW。
  - 之后任何一方写这一页都会触发 store page fault，
    do_pgfault 确认它是可写 vma 中的 PTE_COW 页后调用 cow_copy_page：
      引用计数 > 1：分配新页、复制内容、映射为可写（page_insert 同时把旧页的引用计数减 1）；
      引用计数 == 1：别人都已经各自复制或退出了，这一页只剩自己在用，直接恢复 PTE_W、清 PTE_COW，不必复制。
  - 内核代替用户写用户内存（do_wait 写退出码、copy_to_user）时同样可能写到 COW 页，trap.c 对内核态写缺页也先交给 do_pgfault。

*/

/*
cow_copy_page - 让 pgdir 中 la 这一页映射到一个只属于自己的物理页，权限设为 perm。
  - la 当前映射的页引用计数为 1：这一页已经只被自己映射，直接改写页表项的权限（复用，不复制）；
  - 否则分配新页，复制整页内容后用 page_insert 映射（page_insert 发现原来映射的是另一页，会 page_remove 旧映射，
    旧页引用计数减 1；旧页仍被其他进程使用，不会被释放）。
返回 0 成功；la 没有有效映射返回 -E_INVAL；分配失败返回 -E_NO_MEM。
*/
int cow_copy_page(pde_t *pgdir, uintptr_t la, uint32_t perm)
{
    // 只查不建（第三个参数 0）：COW 只处理“已经映射过”的页，没有映射说明调用者传错了地址
    pte_t *ptep = get_pte(pgdir, la, 0);
    if (ptep == NULL || !(*ptep & PTE_V))
    {
        return -E_INVAL;
    }
    // 由页表项得到当前映射的物理页（Page 描述符），page_ref 就是“有几个页表项指向它”
    struct Page *page = pte2page(*ptep);
    if (page_ref(page) == 1)
    {
        // 情况一：只剩我一个在用（别的进程已经各自复制过或者退出了），不需要复制，
        // 直接把这个页表项改成新权限（通常是加回 PTE_W、去掉 PTE_COW）即可。物理页不变，引用计数也不变。
        // 页表项权限变了，CPU 的 TLB 里可能还缓存着旧的“只读”翻译，必须刷新这一页，否则重新执行写指令时还会缺页
        *ptep = pte_create(page2ppn(page), perm);
        tlb_invalidate(pgdir, la);
        return 0;
    }
    // 情况二：还有别人共享这页，不能直接改它，必须复制出自己的私有副本
    struct Page *npage = alloc_page();
    if (npage == NULL)
    {
        return -E_NO_MEM;
    }
    // 内核通过 page2kva 访问两个物理页（直接映射区覆盖全部物理内存），整页 4KiB 复制，不需要切换页表
    memcpy(page2kva(npage), page2kva(page), PGSIZE);
    // page_insert：先给 npage 引用计数 +1；发现 la 原来映射的是另一页，于是 page_remove 掉旧映射，旧页引用计数 -1
    // （旧页还有别人在用，不会被释放；如果被减到 0 才会释放）；最后写入新的页表项并刷新 TLB。
    // 一次调用就同时完成了“换映射、减旧引用、加新引用、刷 TLB”，所以这里不用再手动处理
    int ret = page_insert(pgdir, npage, la, perm);
    if (ret != 0)
    {
        // 映射没建成（建页表时内存不足）：刚分配的页要还回去，否则泄漏
        free_page(npage);
    }
    return ret;
}

/*
do_pgfault - 缺页处理。本实验不做按需调页，唯一需要处理的是“写 COW 页”：
  Pre：cause 为 CAUSE_STORE_PAGE_FAULT，addr 落在 mm 的某个 VM_WRITE 的 vma 内，页表项有效且带 PTE_COW。
  Post：这一页变成本进程私有、可写（PTE_W 置位、PTE_COW 清除），返回 0，出错指令重新执行即可。
  页表项已经可写（例如 TLB 中残留旧的只读翻译）：刷新 TLB 后返回 0。
  其余情况（地址不在 vma 内、vma 不可写、页不存在、不是 COW 页、读/取指缺页）返回 -E_INVAL，由调用者杀进程或 panic。
*/
int do_pgfault(struct mm_struct *mm, uint64_t cause, uintptr_t addr)
{
    // 关卡 1：只处理“写”缺页。读、取指缺页说明地址根本没映射（本实验没有按需调页），不是 COW 能解决的；
    // 内核线程没有 mm，也没有用户地址空间，同样不处理
    if (mm == NULL || cause != CAUSE_STORE_PAGE_FAULT)
    {
        return -E_INVAL;
    }
    // 关卡 2：addr 必须落在某个 vma 内，并且这个 vma 本来就允许写（VM_WRITE）。
    // 这是 COW 的“合法性依据”：COW 只是把“逻辑上可写”的页暂时降成只读，所以逻辑上就不可写的页（代码段、.rodata）
    // 即使页表项是只读，也不会被当成 COW 页放行，写它们仍然是非法访问
    struct vma_struct *vma = find_vma(mm, addr);
    if (vma == NULL || !(vma->vm_flags & VM_WRITE))
    {
        return -E_INVAL;
    }
    // 出错地址向下取整到页首：COW 以页为单位处理
    uintptr_t la = ROUNDDOWN(addr, PGSIZE);
    // 关卡 3：页表项必须有效（COW 页是“映射了但只读”，不是“没映射”）
    pte_t *ptep = get_pte(mm->pgdir, la, 0);
    if (ptep == NULL || !(*ptep & PTE_V))
    {
        return -E_INVAL;
    }
    if (*ptep & PTE_W)
    {
        // 页表项明明已经可写却还报写缺页：说明 TLB 里缓存的是旧的只读翻译（例如另一方刚把这页改成可写）。
        // 刷新这一页的 TLB，让出错指令重新执行时读到新页表项即可，不需要复制
        tlb_invalidate(mm->pgdir, la);
        return 0;
    }
    // 关卡 4：只读且不带 PTE_COW 的页是真正的只读页（例如 fork 后只读共享的 .rodata 页），写它就是错误
    if (!(*ptep & PTE_COW))
    {
        return -E_INVAL;
    }
    // 真正的 COW 页：保留原来的 R/X/U/V 位（PTE_USER 掩码，同时清掉 PTE_COW 等软件位），加上 PTE_W，
    // 交给 cow_copy_page 按引用计数决定“复制”还是“直接复用”。返回后 trap.c 直接 return，出错的写指令会被重新执行
    return cow_copy_page(mm->pgdir, la, (*ptep & PTE_USER) | PTE_W);
}

/*
Dirty COW（CVE-2016-5195）模拟。

Linux 写 /proc/self/mem 时，内核用 get_user_pages(FOLL_WRITE | FOLL_FORCE) 找到目标页再写，即使映射是只读的私有文件映射：
  1) follow_page_mask(FOLL_WRITE) 发现页表项不可写 → faultin_page 以写方式缺页，打破 COW，得到一个私有副本。
     映射本身只读，所以副本也只读（但置了 dirty），再次 FOLL_WRITE 查找仍然失败；
  2) 为了不死循环，旧代码在 faultin_page 之后把 FOLL_WRITE 去掉（“已经 COW 过了，按只读查找就行”），回到 1) 重新查找；
  3) 在 1) 与重新查找之间，另一个线程 madvise(MADV_DONTNEED) 把私有副本丢掉；重新查找时缺页映射回去的是页缓存里的
     原始文件页，而查找已经不要求可写，于是内核把数据写进了只读文件对应的原始页——普通用户可以改写 /etc/passwd 之类的文件。
修复（commit 19be0eaffa3a）：不再去掉 FOLL_WRITE，而是加 FOLL_COW；只读页表项只有在“FOLL_COW 且 dirty”时才被认为是
已经打破过 COW 的私有副本（can_follow_write_pte），原始页没有 dirty 位，于是会重新打破 COW 得到新的私有副本。

ucore 中的对应关系：
  - “只读文件页”= fork 后父子只读共享的页（例如用户程序 .rodata 中的数组），子进程绝不应能改动父进程看到的内容；
  - /proc/self/mem 写 = COW_CMD_FORCE_WRITE；
  - 竞争的另一线程 = COW_FW_RACE：ucore 没有同一地址空间的多线程，所以在“打破 COW”与“重新查找”之间确定性地插入一次
    cow_race_zap，效果与 madvise 丢掉私有副本后重新缺页相同：页表项重新指向原始共享页，权限恢复为原来的只读。
*/

// 模拟另一线程的 madvise(MADV_DONTNEED) + 随后的读缺页：丢掉私有副本，页表项恢复成原始页 orig 和原来的权限
static void cow_race_zap(pde_t *pgdir, uintptr_t la, struct Page *orig, uint32_t orig_perm)
{
    // orig 此时仍被其他进程映射（引用计数 >= 1），page_insert 先加它的引用，再移除私有副本（引用归零被释放）。
    // 结果：页表项又指回原始共享页，权限也是 fork 之后的样子（只读，可能带 PTE_COW），好像私有副本从未存在过
    page_insert(pgdir, orig, la, orig_perm);
}

// 对应 Linux 的 can_follow_write_pte：页表项可写，或者（修复版）已经打破过 COW 且是带 dirty 的私有副本
static bool cow_can_follow_write(pte_t pte, bool foll_cow)
{
    // 两种情况认为“这一页已经可以写了”：
    //   1) 页表项可写（PTE_W）：本来就是私有可写页，或者可写 vma 里刚打破 COW 得到的页；
    //   2) 修复版：调用者带了 foll_cow（“我已经打破过一次 COW”），并且这页带 PTE_D（dirty，打破 COW 时置的）、不带 PTE_COW。
    //      只读 vma 里打破 COW 得到的私有副本永远不可写，所以不能靠 PTE_W 判断，只能靠 dirty 位识别“这是我的私有副本”；
    //      原始共享页没有 dirty 位，所以竞争把页表项换回原始页后，这里会判为 false，从而重新打破 COW
    return (pte & PTE_W) || (foll_cow && (pte & PTE_D) && !(pte & PTE_COW));
}

/*
cow_force_write - 绕过写权限把一个字节写进当前进程 addr 处（模拟 /proc/self/mem 写入）。
  - 只要求 addr 落在某个 vma 内；只读 vma 也照写，但写进的是本进程的私有副本（只读 + dirty），不影响共享的原始页。
  - flags & COW_FW_BUGGY：打破 COW 后去掉“写”意图（漏洞逻辑）；否则用 foll_cow + dirty 判断（修复逻辑）。
  - flags & COW_FW_RACE：第一次打破 COW 之后插入一次 cow_race_zap。
返回 0 成功，-E_INVAL 地址非法，-E_NO_MEM 分配失败。
*/
static int cow_force_write(struct mm_struct *mm, uintptr_t addr, uint8_t val, uint32_t flags)
{
    // 只要求地址在某个 vma 内，不要求 VM_WRITE：这正是“强制写”（FOLL_FORCE）和普通用户写的区别
    struct vma_struct *vma = find_vma(mm, addr);
    if (vma == NULL)
    {
        return -E_INVAL;
    }
    uintptr_t la = ROUNDDOWN(addr, PGSIZE);
    bool buggy = (flags & COW_FW_BUGGY) != 0, race = (flags & COW_FW_RACE) != 0;
    // 下面两个变量对应 Linux get_user_pages 的 flags：
    //   foll_write：“我要写”，查页表时要求页可写；漏洞版会在打破 COW 之后把它清掉
    //   foll_cow：修复版新增的 FOLL_COW，表示“我已经打破过 COW”
    bool foll_write = 1, foll_cow = 0;
    pte_t *ptep;
    // 循环就是 Linux 里 get_user_pages 的“查页表 → 不满足就缺页 → 重新查”的 retry 循环。
    // 三种走法：
    //   无竞争：第 0 轮打破 COW，第 1 轮查到可写页退出；
    //   漏洞版 + 竞争：第 0 轮打破 COW，竞争把页表项换回原始页，第 1 轮因 foll_write 已清掉直接 break，写到了共享的原始页（Dirty COW）；
    //   修复版 + 竞争：第 0 轮打破 COW，竞争换回原始页，第 1 轮发现原始页没有 dirty 位，再打破一次，第 2 轮才退出
    for (int round = 0; ; round++)
    {
        if (round > 3) // 正常最多两轮（修复版遇到竞争时三轮），防御性上限
        {
            return -E_INVAL;
        }
        // follow_page：重新查找页表项
        ptep = get_pte(mm->pgdir, la, 0);
        if (ptep == NULL || !(*ptep & PTE_V))
        {
            return -E_INVAL;
        }
        if (!foll_write || cow_can_follow_write(*ptep, foll_cow))
        {
            break; // 找到了可以写的页
        }
        // faultin_page(FAULT_FLAG_WRITE)：打破 COW。可写 vma 得到可写的私有页；只读 vma 得到只读 + dirty 的私有副本
        // orig / orig_perm：记下打破 COW 之前映射的原始页和权限（含 PTE_COW），供竞争注入时“恢复现场”使用
        struct Page *orig = pte2page(*ptep);
        uint32_t orig_perm = *ptep & (PTE_USER | PTE_COW);
        // 新页权限从 PTE_USER 取（会清掉 PTE_COW 等软件位）
        uint32_t perm = *ptep & PTE_USER;
        if (vma->vm_flags & VM_WRITE)
        {
            perm |= PTE_W;
        }
        else
        {
            perm = (perm & ~PTE_W) | PTE_D;
        }
        // 复用同一个 cow_copy_page：引用计数 > 1 复制出私有副本；== 1 就地改权限
        int ret = cow_copy_page(mm->pgdir, la, perm);
        if (ret != 0)
        {
            return ret;
        }
        if (buggy)
        {
            foll_write = 0; // 漏洞：认为 COW 已完成，之后按只读查找
        }
        else
        {
            foll_cow = 1; // 修复：只接受打破 COW 后得到的 dirty 私有副本
        }
        // 竞争注入点：正好落在“打破 COW 之后、重新查页表之前”的窗口，只注入一次。
        // 条件 pte2page(*ptep) != orig：确实得到了新的私有副本才有东西可丢（引用计数为 1 就地复用的情况没有副本，不注入）
        if (race && pte2page(*ptep) != orig)
        {
            race = 0;
            cow_race_zap(mm->pgdir, la, orig, orig_perm);
        }
    }
    // 内核通过直接映射写物理页，不经过用户页表的权限检查（所以即使页表项只读也能写进去）。
    // 写的是 ptep 此刻指向的那个物理页：正常情况是自己的私有副本；漏洞版 + 竞争时是共享的原始页，这就是 Dirty COW
    uint8_t *kva = (uint8_t *)page2kva(pte2page(*ptep)) + (addr - la);
    *kva = val;
    return 0;
}

// do_cowctl - SYS_cowctl 的实现，cmd 的含义见 libs/cowctl.h
int do_cowctl(int cmd, uintptr_t addr, uintptr_t arg, uint32_t flags)
{
    // 编译期检查：用户程序用的 COW_PTE_* 常量（libs/cowctl.h）必须和内核的 PTE_* 一致，否则用户看到的权限位会错位
    static_assert(COW_PTE_W == PTE_W && COW_PTE_D == PTE_D && COW_PTE_COW == PTE_COW);
    struct mm_struct *mm = current->mm; // 所有命令都作用于调用者自己的地址空间
    switch (cmd)
    {
    case COW_CMD_ENABLED:
        return COW_ENABLED; // 编译开关的值：1 = make COW=1（默认），0 = fork 整页复制
    case COW_CMD_NR_FREE:
        return (int)nr_free_pages(); // 空闲物理页数：测试用它比较 fork 前后占用了多少页
    case COW_CMD_QUERY:
    {
        // 查询 addr 所在页的映射：物理地址、权限位、引用计数，让用户程序“看见”页表（用户态本来看不到）
        if (mm == NULL || find_vma(mm, addr) == NULL)
        {
            return -E_INVAL;
        }
        pte_t *ptep = get_pte(mm->pgdir, ROUNDDOWN(addr, PGSIZE), 0);
        if (ptep == NULL || !(*ptep & PTE_V))
        {
            return -E_INVAL;
        }
        struct cow_pte_info info;
        info.pa = PTE_ADDR(*ptep);   // 页表项里的物理页号换算成物理地址
        info.flags = *ptep & 0x3FF;  // 低 10 位：V/R/W/X/U/G/A/D 和两个软件位（bit 8 就是 PTE_COW）
        info.ref = page_ref(pte2page(*ptep)); // 有几个页表项映射这个物理页，COW 状态的关键量
        // copy_to_user 在内核态写用户内存；目标若是 COW 页，会经 trap.c 的内核态写缺页分支先打破 COW
        if (!copy_to_user(mm, (void *)arg, &info, sizeof(info)))
        {
            return -E_INVAL;
        }
        return 0;
    }
    case COW_CMD_FORCE_WRITE:
        // 模拟写 /proc/self/mem：arg 是要写入的字节，flags 选择漏洞逻辑 / 竞争注入，见 cow_force_write
        if (mm == NULL)
        {
            return -E_INVAL;
        }
        return cow_force_write(mm, addr, (uint8_t)arg, flags);
    }
    return -E_INVAL;
}
