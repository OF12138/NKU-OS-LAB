#include <stdio.h>
#include <ulib.h>
#include <cowctl.h>

/*
【T5 Challenge 1】COW 测试。用 cowctl(COW_CMD_QUERY) 读出页表项和物理页引用计数，逐个检查状态转换：
  1) fork 后父子映射同一物理页，两边都是只读 + PTE_COW，引用计数 2；fork 只分配页表和内核栈，不复制数据页；
  2) 子进程写：缺页复制，得到新的可写私有页，父进程的页和内容不变（共享 → 私有，引用计数 2 → 1）；
  3) 父进程在子进程退出后写：引用计数已经是 1，直接恢复可写，物理页不变（复用，不复制）；
  4) 三方共享（引用计数 3）：一个子进程写后其余两方仍共享（3 → 2）；
  5) 内核态写 COW 页：COW_CMD_QUERY 用 copy_to_user 把结果写进一个仍是 COW 的页，触发内核态写缺页；
  6) 只读页（代码）fork 后只读共享，不带 PTE_COW；
  7) 用户写只读页仍然是非法访问，进程被杀（COW 不能把只读页变成可写）。
*/

#define PGSIZE 4096
#define PAGE_ALIGNED __attribute__((aligned(PGSIZE)))

static volatile int data[PGSIZE / sizeof(int)] PAGE_ALIGNED = {1};  // .data 中独占一页
static struct cow_pte_info out[PGSIZE / sizeof(struct cow_pte_info)] PAGE_ALIGNED = {{1}}; // 内核写回结果用的页
static const int rodata[PGSIZE / sizeof(int)] PAGE_ALIGNED = {7};   // .rodata 中独占一页

static struct cow_pte_info
query(const volatile void *addr)
{
    struct cow_pte_info info;
    int r = cowctl(COW_CMD_QUERY, (const void *)addr, (uintptr_t)&info, 0);
    assert(r == 0);
    return info;
}

static void
show(const char *who, const char *what, struct cow_pte_info i)
{
    cprintf("  [%s] %-22s pa=0x%08lx ref=%d %c%c%c%s\n", who, what, (unsigned long)i.pa, i.ref,
            (i.flags & COW_PTE_R) ? 'r' : '-', (i.flags & COW_PTE_W) ? 'w' : '-',
            (i.flags & COW_PTE_X) ? 'x' : '-', (i.flags & COW_PTE_COW) ? " COW" : "");
}

#define IS_COW(i) (((i).flags & COW_PTE_COW) && !((i).flags & COW_PTE_W))
#define IS_PRIVATE_RW(i) (((i).flags & COW_PTE_W) && !((i).flags & COW_PTE_COW) && (i).ref == 1)

// fork 一个立即退出的子进程，返回 fork 刚返回时父进程看到的空闲页减少量（子进程尚未运行）
static int
fork_cost(void)
{
    int free_before = cowctl(COW_CMD_NR_FREE, 0, 0, 0);
    int pid = fork();
    if (pid == 0) {
        exit(0);
    }
    int free_after = cowctl(COW_CMD_NR_FREE, 0, 0, 0);
    assert(pid > 0 && waitpid(pid, NULL) == 0);
    return free_before - free_after;
}

int
main(void)
{
    cprintf("cowtest: COW=%d, fork used %d pages.\n", cowctl(COW_CMD_ENABLED, 0, 0, 0), fork_cost());
    if (!cowctl(COW_CMD_ENABLED, 0, 0, 0)) {
        cprintf("cowtest: kernel built with COW=0, fork copies pages, skip.\n");
        return 0;
    }
    int pid, code;
    data[0] = 100;
    struct cow_pte_info p0 = query(data);
    show("parent", "before fork", p0);
    assert(IS_PRIVATE_RW(p0));

    // 1) fork 后共享
    if ((pid = fork()) == 0) {
        struct cow_pte_info c = query(data);
        show("child", "after fork", c);
        assert(c.pa == p0.pa && IS_COW(c) && c.ref == 2);

        // 5) 内核态写 COW 页：out 所在页此时仍是 COW 共享页，cowctl 在内核里写它
        struct cow_pte_info o1 = query(out);   // 结果写在栈上
        assert(IS_COW(o1) && o1.ref == 2);
        assert(cowctl(COW_CMD_QUERY, (const void *)data, (uintptr_t)&out[1], 0) == 0);
        struct cow_pte_info o2 = query(out);
        show("child", "out after kernel write", o2);
        assert(o2.pa != o1.pa && IS_PRIVATE_RW(o2) && out[1].pa == p0.pa);
        cprintf("cowtest: kernel-mode write to a COW page ok.\n");

        // 2) 子进程写
        data[0] = 200;
        struct cow_pte_info c2 = query(data);
        show("child", "after child write", c2);
        assert(c2.pa != p0.pa && IS_PRIVATE_RW(c2) && data[0] == 200);
        exit(0);
    }
    assert(waitpid(pid, &code) == 0 && code == 0);
    struct cow_pte_info p1 = query(data);
    show("parent", "after child exit", p1);
    assert(data[0] == 100 && p1.pa == p0.pa && IS_COW(p1) && p1.ref == 1);
    cprintf("cowtest: child write did not affect parent.\n");

    // 3) 引用计数 1 时写：复用原物理页
    data[0] = 101;
    struct cow_pte_info p2 = query(data);
    show("parent", "after parent write", p2);
    assert(p2.pa == p0.pa && IS_PRIVATE_RW(p2));
    cprintf("cowtest: last owner reuses the page without copying.\n");

    // 4) 三方共享：两个子进程，第一个写后退出，第二个等待后检查
    int pids[2];
    for (int k = 0; k < 2; k++) {
        if ((pids[k] = fork()) == 0) {
            struct cow_pte_info c;
            if (k == 0) {
                while ((c = query(data)).ref < 3) yield();   // 等父进程 fork 出第二个子进程
                show("child1", "three-way shared", c);
                assert(c.pa == p0.pa && IS_COW(c));
                data[0] = 300;
                assert(IS_PRIVATE_RW(query(data)));
                exit(0);
            }
            while ((c = query(data)).ref == 3) yield();      // 等第一个子进程写（它复制后引用计数降为 2）
            show("child2", "after sibling write", c);
            assert(c.pa == p0.pa && IS_COW(c) && c.ref == 2 && data[0] == 101);
            exit(0);
        }
    }
    for (int k = 0; k < 2; k++) {
        assert(waitpid(pids[k], &code) == 0 && code == 0);
    }
    assert(data[0] == 101);
    cprintf("cowtest: three-way sharing ok.\n");

    // 6) 只读页只读共享，不带 PTE_COW
    struct cow_pte_info r0 = query(rodata);
    if ((pid = fork()) == 0) {
        struct cow_pte_info r = query(rodata);
        show("child", "rodata after fork", r);
        assert(r.pa == r0.pa && !(r.flags & (COW_PTE_W | COW_PTE_COW)) && r.ref == 2);
        // 7) 写只读页：不是 COW 页，仍按非法访问杀掉
        *(volatile int *)rodata = 8;
        cprintf("cowtest: write to read-only page should not succeed!\n");
        exit(0);
    }
    assert(waitpid(pid, &code) == 0 && code != 0);
    assert(rodata[0] == 7);
    cprintf("cowtest: write to read-only shared page is still a fault.\n");

    cprintf("cowtest pass.\n");
    return 0;
}
