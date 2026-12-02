#ifndef __KERN_MM_VMM_H__
#define __KERN_MM_VMM_H__

#include <defs.h>
#include <list.h>
#include <memlayout.h>
#include <sync.h>

/*
vmm.h 概览：虚拟内存管理（Virtual Memory Management）的数据结构与接口，由两层数据结构组成：
  vma_struct  一段连续的、合法的虚拟地址区间 [vm_start, vm_end)，带读/写/执行等权限；
  mm_struct   一个地址空间：把属于同一个进程的所有 vma 串成一条按起始地址排序的链表，并指向该进程的页表根 pgdir。
它们描述的是“这个进程**应该**能访问哪些地址”（策略层）；页表（pmm.c 的 get_pte/page_insert 等）描述的是
“**现在实际**映射了哪些地址”（机制层）。合法但还没有页表项的地址，访问时触发缺页，再由缺页处理程序查 vma 判断是否合法并补建映射。

    proc_struct ──mm──▶ mm_struct ──mmap_list──▶ vma ⇄ vma ⇄ vma …（按 vm_start 升序）
                          │                      每个 vma: [vm_start, vm_end) + vm_flags
                          └──pgdir──▶ 页表根（硬件实际使用的映射）

内核线程没有用户地址空间，proc->mm 为 NULL；只有用户进程才有 mm_struct（lab5 起使用）。
*/

// pre define
struct mm_struct;

// the virtual continuous memory area(vma), [vm_start, vm_end),
// addr belong to a vma means  vma.vm_start<= addr <vma.vm_end
// 一段连续的虚拟地址区间（例如代码段、数据段、堆、用户栈各是一个 vma），区间是左闭右开。
// 同一个 mm 里的 vma 互不重叠，按 vm_start 从小到大排在链表上。
struct vma_struct
{
    struct mm_struct *vm_mm; // the set of vma using the same PDT  所属的地址空间；vma_create 不设置，insert_vma_struct 插入时才填
    uintptr_t vm_start;      // start addr of vma  区间起点（含）
    uintptr_t vm_end;        // end addr of vma, not include the vm_end itself  区间终点（不含）
    uint32_t vm_flags;       // flags of vma  权限和属性，取 VM_READ / VM_WRITE / VM_EXEC / VM_STACK 的组合
    list_entry_t list_link;  // linear list link which sorted by start addr of vma  挂到 mm->mmap_list 上的链表节点
};

// 从链表节点 le 反推出它所在的 vma_struct（container_of 的写法，与 le2page、le2proc 同理）
#define le2vma(le, member) \
    to_struct((le), struct vma_struct, member)

// vm_flags 的取值（按位或组合）：
#define VM_READ 0x00000001  // 可读
#define VM_WRITE 0x00000002 // 可写
#define VM_EXEC 0x00000004  // 可执行
#define VM_STACK 0x00000008 // 这是用户栈。user_mem_check 对栈的写入有额外限制（栈区间最低的一页不允许内核代用户写入）

// the control struct for a set of vma using the same PDT
// 一个地址空间的管理结构：对应一个进程（或共享同一地址空间的一组线程）的全部用户虚拟内存。
struct mm_struct
{
    list_entry_t mmap_list;        // linear list link which sorted by start addr of vma  vma 链表的头（哨兵），链上的 vma 按 vm_start 升序
    struct vma_struct *mmap_cache; // current accessed vma, used for speed purpose  最近一次 find_vma 命中的 vma，利用访问的局部性加速查找
    pde_t *pgdir;                  // the PDT of these vma  这个地址空间的页表根（内核虚拟地址）；对应 proc->pgdir 里保存的是它的物理地址
    int map_count;                 // the count of these vma  链表上 vma 的个数
    void *sm_priv;                 // the private data for swap manager  页面换出管理器的私有数据，本实验未使用
    int mm_count;                  // the number ofprocess which shared the mm  共享这个 mm 的进程/线程个数（引用计数），mm_destroy 要求它为 0
    lock_t mm_lock;                // mutex for using dup_mmap fun to duplicat the mm  复制 mm（dup_mmap）时用的互斥锁
};

// find_vma - 查找包含地址 addr 的 vma，没有则返回 NULL（vmm.c）
struct vma_struct *find_vma(struct mm_struct *mm, uintptr_t addr);
// vma_create - 分配并初始化一个 vma，区间 [vm_start, vm_end)，权限 vm_flags；此时还没有挂入任何 mm（vmm.c）
struct vma_struct *vma_create(uintptr_t vm_start, uintptr_t vm_end, uint32_t vm_flags);
// insert_vma_struct - 把 vma 按起始地址顺序插入 mm 的链表，并检查与相邻 vma 不重叠（vmm.c）
void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma);

// mm_create - 分配并初始化一个空的地址空间（vmm.c）
struct mm_struct *mm_create(void);
// mm_destroy - 释放 mm 及其所有 vma 结构（不释放页表和物理页）（vmm.c）
void mm_destroy(struct mm_struct *mm);

// vmm_init - 虚拟内存管理初始化，目前只运行自检（vmm.c）
void vmm_init(void);
// mm_map - 在用户地址空间里新增一段 [addr, addr+len) 的合法区间，只建 vma，不分配物理页（vmm.c）
int mm_map(struct mm_struct *mm, uintptr_t addr, size_t len, uint32_t vm_flags,
           struct vma_struct **vma_store);
// 以下四个函数在这里有声明，但 vmm.c 当前没有定义（lab5 按需要补充）：
// mm_unmap：撤销一段区间的 vma 和映射；
int mm_unmap(struct mm_struct *mm, uintptr_t addr, size_t len);
// dup_mmap：把 from 的所有 vma（以及其中的页）复制到 to，fork 时复制地址空间用；
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
// exit_mmap：释放 mm 中所有 vma 对应的页表映射和页表页（vmm.c 有定义）；
void exit_mmap(struct mm_struct *mm);
// get_unmapped_area：在 mm 里找一段长度为 len 的空闲虚拟地址区间；
uintptr_t get_unmapped_area(struct mm_struct *mm, size_t len);
// mm_brk：调整堆的大小。
int mm_brk(struct mm_struct *mm, uintptr_t addr, size_t len);

extern volatile unsigned int pgfault_num; // 缺页次数统计（目前没有定义者）
extern struct mm_struct *check_mm_struct; // 自检时使用的临时 mm（目前没有定义者）

// user_mem_check - 检查地址范围 [start, start+len) 是否都落在 mm 的 vma 里且权限足够（write 为真检查可写，否则检查可读）（vmm.c）
bool user_mem_check(struct mm_struct *mm, uintptr_t start, size_t len, bool write);
// copy_from_user - 先 user_mem_check，通过后把用户地址 src 的 len 字节复制到内核缓冲区 dst；失败返回 0（vmm.c）
bool copy_from_user(struct mm_struct *mm, void *dst, const void *src, size_t len, bool writable);
// copy_to_user - 先检查用户地址 dst 可写，通过后把内核缓冲区 src 的 len 字节复制过去；失败返回 0（vmm.c）
bool copy_to_user(struct mm_struct *mm, void *dst, const void *src, size_t len);

// 下面是对 mm_struct 里 mm_count 和 mm_lock 的小封装：

// mm_count - 读出共享这个 mm 的进程个数
static inline int
mm_count(struct mm_struct *mm)
{
    return mm->mm_count;
}

// set_mm_count - 直接设置共享个数
static inline void
set_mm_count(struct mm_struct *mm, int val)
{
    mm->mm_count = val;
}

// mm_count_inc - 共享个数加 1（又多一个进程/线程使用这个 mm），返回新值
static inline int
mm_count_inc(struct mm_struct *mm)
{
    mm->mm_count += 1;
    return mm->mm_count;
}

// mm_count_dec - 共享个数减 1（一个使用者退出），返回新值；减到 0 才能销毁这个 mm
static inline int
mm_count_dec(struct mm_struct *mm)
{
    mm->mm_count -= 1;
    return mm->mm_count;
}

// lock_mm - 对 mm 加锁（mm 为 NULL，即内核线程时什么也不做）。lock 拿不到时会调用 schedule 让出 CPU，而不是忙等
static inline void
lock_mm(struct mm_struct *mm)
{
    if (mm != NULL)
    {
        lock(&(mm->mm_lock));
    }
}

// unlock_mm - 对 mm 解锁（mm 为 NULL 时什么也不做）
static inline void
unlock_mm(struct mm_struct *mm)
{
    if (mm != NULL)
    {
        unlock(&(mm->mm_lock));
    }
}

#endif /* !__KERN_MM_VMM_H__ */
