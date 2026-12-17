#include <vmm.h>
#include <sync.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <error.h>
#include <pmm.h>
#include <riscv.h>
#include <kmalloc.h>
#include <cow.h>

/*
  vmm design include two parts: mm_struct (mm) & vma_struct (vma)
  mm is the memory manager for the set of continuous virtual memory
  area which have the same PDT. vma is a continuous virtual memory area.
  There a linear link list for vma & a redblack link list for vma in mm.
---------------
  mm related functions:
   golbal functions
     struct mm_struct * mm_create(void)
     void mm_destroy(struct mm_struct *mm)
     int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr)
--------------
  vma related functions:
   global functions
     struct vma_struct * vma_create (uintptr_t vm_start, uintptr_t vm_end,...)
     void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
     struct vma_struct * find_vma(struct mm_struct *mm, uintptr_t addr)
   local functions
     inline void check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
---------------
   check correctness functions
     void check_vmm(void);
     void check_vma_struct(void);
     void check_pgfault(void);
*/

/*
【中文导读】vmm.c 实现 vmm.h 里两个数据结构的操作：
  vma_struct：一段连续的合法虚拟地址区间；  mm_struct：一个地址空间，持有按起始地址排序的 vma 链表和页表根 pgdir。
本文件的函数分三组：
  1) vma / mm 的创建、查找、插入、销毁：mm_create、vma_create、find_vma、insert_vma_struct、mm_destroy；
  2) 用户地址空间的接口：mm_map（登记一段合法区间）、exit_mmap（释放用户映射）、user_mem_check / copy_from_user / copy_to_user（内核访问用户内存前的检查）；
  3) 初始化与自检：vmm_init、check_vmm、check_vma_struct。
lab4 阶段只有内核线程（proc->mm 为 NULL），除自检外，这里的函数还没有被真正用到；lab5 的用户进程创建、fork、exec、系统调用访问用户内存才会用上。
注意区分两个层次：vma 只记录“这段地址是合法的、权限是什么”，并不代表已经映射了物理页；页表项由 pmm.c 的 page_insert / get_pte 等建立。
*/

static void check_vmm(void);
static void check_vma_struct(void);

// mm_create -  alloc a mm_struct & initialize it.
// 创建一个空的地址空间：kmalloc 一个 mm_struct，vma 链表为空（自指的空链表）、vma 个数为 0、
// pgdir 先置 NULL（页表根由之后的流程分配后再填入）、共享计数 mm_count 为 0、互斥锁初始化为未锁。
// 分配失败返回 NULL。
struct mm_struct *
mm_create(void)
{
    struct mm_struct *mm = kmalloc(sizeof(struct mm_struct));

    if (mm != NULL)
    {
        list_init(&(mm->mmap_list));
        mm->mmap_cache = NULL;
        mm->pgdir = NULL;
        mm->map_count = 0;

        mm->sm_priv = NULL;

        set_mm_count(mm, 0);
        lock_init(&(mm->mm_lock));
    }
    return mm;
}

// vma_create - alloc a vma_struct & initialize it. (addr range: vm_start~vm_end)
// 创建一个 vma：kmalloc 一个 vma_struct，填入区间 [vm_start, vm_end) 和权限 vm_flags，分配失败返回 NULL。
// 注意：这里只是造出结构体，没有挂进任何 mm 的链表，vm_mm 也还没设置——要靠 insert_vma_struct 插入后才完整。
struct vma_struct *
vma_create(uintptr_t vm_start, uintptr_t vm_end, uint32_t vm_flags)
{
    struct vma_struct *vma = kmalloc(sizeof(struct vma_struct));

    if (vma != NULL)
    {
        vma->vm_start = vm_start;
        vma->vm_end = vm_end;
        vma->vm_flags = vm_flags;
    }
    return vma;
}

// find_vma - find a vma  (vma->vm_start <= addr <= vma_vm_end)
// 查找包含地址 addr 的 vma，找到返回它，没有任何 vma 包含 addr（或 mm 为 NULL）返回 NULL。
// 判断条件是 vm_start <= addr < vm_end（左闭右开，上面英文注释里写的 <= vm_end 与代码不符，以代码为准）。
// 做法：先看 mm->mmap_cache（上一次命中的 vma）是否仍然包含 addr，命中就直接返回；
// 没命中再从头遍历链表，找到后更新 mmap_cache。程序的访问有局部性，连续访问同一段区间时可以省去遍历。
// 调用者：缺页处理（判断出错地址是否合法）、mm_map（检查是否与已有区间冲突）、user_mem_check。
struct vma_struct *
find_vma(struct mm_struct *mm, uintptr_t addr)
{
    struct vma_struct *vma = NULL;
    if (mm != NULL)
    {
        vma = mm->mmap_cache; // 先试缓存
        if (!(vma != NULL && vma->vm_start <= addr && vma->vm_end > addr))
        {
            // 缓存没命中：遍历链表。mmap_list 是链表头（哨兵），转一圈回到它就说明没找到
            bool found = 0;
            list_entry_t *list = &(mm->mmap_list), *le = list;
            while ((le = list_next(le)) != list)
            {
                vma = le2vma(le, list_link);
                if (vma->vm_start <= addr && addr < vma->vm_end)
                {
                    found = 1;
                    break;
                }
            }
            if (!found)
            {
                vma = NULL;
            }
        }
        if (vma != NULL)
        {
            mm->mmap_cache = vma; // 记下这次命中的 vma，供下次查找使用
        }
    }
    return vma;
}

// check_vma_overlap - check if vma1 overlaps vma2 ?
// 断言相邻的两个 vma（prev 在低地址，next 在高地址）合法且不重叠：各自区间非空（start < end），
// 且 prev 的终点不超过 next 的起点（prev.end <= next.start，允许首尾相接）。
// 不满足直接触发 assert 而不是返回错误码，所以重叠的插入会让内核 panic。
static inline void
check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
{
    assert(prev->vm_start < prev->vm_end);
    assert(prev->vm_end <= next->vm_start);
    assert(next->vm_start < next->vm_end);
}

// insert_vma_struct -insert vma in mm's list link
// 把 vma 插入 mm 的链表，保持链表按 vm_start 升序，并保证相邻 vma 不重叠。步骤：
//   1) 遍历链表，找到最后一个 vm_start <= 新 vma.vm_start 的节点 le_prev（找不到就是链表头），新 vma 插在它后面；
//   2) 用 check_vma_overlap 检查新 vma 与前一个、后一个 vma 是否重叠（重叠会 assert 失败）；
//   3) 设置 vma->vm_mm = mm，用 list_add_after 挂入链表，map_count++。
void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
{
    assert(vma->vm_start < vma->vm_end);
    list_entry_t *list = &(mm->mmap_list);
    list_entry_t *le_prev = list, *le_next;

    list_entry_t *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *mmap_prev = le2vma(le, list_link);
        if (mmap_prev->vm_start > vma->vm_start)
        {
            break; // 遇到第一个比新 vma 起点更大的，插入位置就在它前面
        }
        le_prev = le; // 否则继续往后，le_prev 始终是“最后一个起点不大于新 vma 的节点”
    }

    le_next = list_next(le_prev); // 插入位置之后的那个节点（可能是链表头）

    /* check overlap */
    if (le_prev != list)
    {
        check_vma_overlap(le2vma(le_prev, list_link), vma);
    }
    if (le_next != list)
    {
        check_vma_overlap(vma, le2vma(le_next, list_link));
    }

    vma->vm_mm = mm;
    list_add_after(le_prev, &(vma->list_link));

    mm->map_count++;
}

// mm_destroy - free mm and mm internal fields
// 销毁地址空间的“管理结构”：要求已经没有进程在共享它（mm_count == 0），然后逐个摘下并 kfree 每个 vma，最后 kfree mm 本身。
// 只释放 vma_struct 和 mm_struct 这些内核数据结构，**不释放页表和用户数据页**：
// 那是 exit_mmap（释放映射和页表页）以及释放根页表的工作，销毁进程时要先做它们，最后才调用 mm_destroy。
// （最后一行 mm = NULL 只改了本函数的局部变量，对调用者没有影响。）
void mm_destroy(struct mm_struct *mm)
{
    assert(mm_count(mm) == 0);

    list_entry_t *list = &(mm->mmap_list), *le;
    while ((le = list_next(list)) != list)
    {
        list_del(le);
        kfree(le2vma(le, list_link)); // kfree vma
    }
    kfree(mm); // kfree mm
    mm = NULL;
}

// mm_map - 在用户地址空间里登记一段新的合法区间（即新增一个 vma），权限为 vm_flags。
// 参数：addr、len 是想映射的起点和长度，函数会把起点向下、终点向上对齐到页边界；
//       vma_store 非空时，把新建的 vma 指针通过它带出去。
// 返回：0 成功；-E_INVAL 区间不在用户地址范围 [USERBASE, USERTOP) 内，或与已有 vma 冲突；-E_NO_MEM vma 分配失败。
// 做法：对齐 -> USER_ACCESS 检查范围 -> find_vma 查冲突 -> vma_create -> insert_vma_struct。
// 注意：它只“登记”这段地址是合法的，不分配物理页，也不建页表项；物理页等到第一次访问触发缺页、
//       或调用者自己 alloc_page + page_insert 时才分配。
// 冲突检查只看包含 start 的那个 vma；其他形式的重叠（比如新区间把某个已有 vma 整个盖住）不会在这里返回错误，
// 而是在 insert_vma_struct 里被 check_vma_overlap 的断言捕获。
int mm_map(struct mm_struct *mm, uintptr_t addr, size_t len, uint32_t vm_flags,
           struct vma_struct **vma_store)
{
    uintptr_t start = ROUNDDOWN(addr, PGSIZE), end = ROUNDUP(addr + len, PGSIZE);
    if (!USER_ACCESS(start, end)) // 必须完全落在用户地址范围内（memlayout.h：USERBASE <= start < end <= USERTOP）
    {
        return -E_INVAL;
    }

    assert(mm != NULL);

    int ret = -E_INVAL;

    struct vma_struct *vma;
    if ((vma = find_vma(mm, start)) != NULL && end > vma->vm_start)
    {
        goto out; // start 落在已有 vma 里，或新区间的末尾侵入了 start 所在 vma，冲突
    }
    ret = -E_NO_MEM;

    if ((vma = vma_create(start, end, vm_flags)) == NULL)
    {
        goto out;
    }
    insert_vma_struct(mm, vma);
    if (vma_store != NULL)
    {
        *vma_store = vma;
    }
    ret = 0;

out:
    return ret;
}

//lab5  请补充你在lab5中的代码
//lab5 function3 2411264
// vmm.h 里声明的 dup_mmap、mm_unmap、get_unmapped_area、mm_brk 在框架中都没有定义；lab5 只需要 dup_mmap（fork 复制地址空间），
// 其余三个本实验用不到，没有实现。
/*
dup_mmap - fork 时把父进程地址空间 from 的内容复制到子进程的新地址空间 to（to 已有页目录、vma 链表为空）。
对 from 的每个 vma：用相同的 [vm_start, vm_end) 和 vm_flags 新建 vma 插入 to（insert_vma_struct 按起点排序，
所以从哪头遍历都能保持顺序，这里沿用 ucore 的写法从链表尾往前遍历），再用 copy_range 把这段区间里已映射的页
逐页复制到 to 的页表中（share = 0：复制内容而不是共享物理页；Challenge 的 COW 会改成共享）。
返回 0 成功；vma 分配失败或复制页时内存不足返回 -E_NO_MEM。失败时已复制的部分由调用者 copy_mm 用 exit_mmap / mm_destroy 清理。
调用者要先给 from 加锁（lock_mm），防止复制过程中 vma 链表被修改。
*/
int dup_mmap(struct mm_struct *to, struct mm_struct *from)
{
    assert(to != NULL && from != NULL);
    // list 是父进程 vma 链表的头（哨兵），le 是遍历用的游标；list_prev 从链表尾往前走，回到 list 时遍历结束
    list_entry_t *list = &(from->mmap_list), *le = list;
    while ((le = list_prev(le)) != list)
    {
        struct vma_struct *vma, *nvma;
        vma = le2vma(le, list_link); // 由链表节点反推出它所在的 vma（父进程的）
        // 第一步：在子进程里新建一个同样范围、同样权限的 vma（“策略层”：子进程也允许访问这段地址）
        nvma = vma_create(vma->vm_start, vma->vm_end, vma->vm_flags);
        if (nvma == NULL)
        {
            return -E_NO_MEM; // 已复制的部分由调用者 copy_mm 清理
        }

        // 挂进子进程的 mm（同时设置 nvma->vm_mm、按起点排序、map_count++）
        insert_vma_struct(to, nvma);

        // 第二步：复制这段地址里已经映射的物理页（“机制层”：真正的页表项和数据页）
        // share = 0：为子进程分配新物理页并复制内容（父子互不影响）；Challenge 的 COW 会改成 share = 1，先共享、写时再复制
        // 【T5 COW】按编译开关选择：COW_ENABLED（make COW=1，默认）时共享物理页、写时复制
        bool share = COW_ENABLED;
        if (copy_range(to->pgdir, from->pgdir, vma->vm_start, vma->vm_end, share) != 0)
        {
            return -E_NO_MEM;
        }
    }
    return 0;
}


// exit_mmap - 释放 mm 里所有 vma 对应的页表映射和页表页（进程退出时用）。要求没有其他进程共享 mm（mm_count == 0）。
// 分两遍扫描 vma 链表：
//   第一遍 unmap_range：把 vma 范围内的每个有效页表项清零、减引用计数，引用降到 0 的数据页还给物理内存管理器；
//   第二遍 exit_range：此时叶子项都清空了，再释放不再需要的二级、三级页表页（页表本身占用的页）。
// 它不释放 vma_struct 和 mm_struct 本身，那是 mm_destroy 的工作；也不释放根页表页。
// （第一遍结束时 le 已经回到链表头，所以第二遍 list_next(le) 又从第一个 vma 重新开始。）
void exit_mmap(struct mm_struct *mm)
{
    assert(mm != NULL && mm_count(mm) == 0);
    pde_t *pgdir = mm->pgdir;
    list_entry_t *list = &(mm->mmap_list), *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        unmap_range(pgdir, vma->vm_start, vma->vm_end);
    }
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        exit_range(pgdir, vma->vm_start, vma->vm_end);
    }
}

// copy_from_user - 内核把用户地址 src 开始的 len 字节复制到内核缓冲区 dst（例如系统调用读取用户传来的参数）。
// 先用 user_mem_check 检查 src 整段都在 mm 的合法 vma 里且可读（writable 为真时要求可写），通过才 memcpy。
// 返回 1 成功，0 表示用户地址不合法、没有复制。内核不能直接信任用户传来的指针，所以必须先检查。
bool copy_from_user(struct mm_struct *mm, void *dst, const void *src, size_t len, bool writable)
{
    if (!user_mem_check(mm, (uintptr_t)src, len, writable))
    {
        return 0;
    }
    memcpy(dst, src, len);
    return 1;
}

// copy_to_user - 内核把内核缓冲区 src 的 len 字节复制到用户地址 dst（例如把系统调用的结果写回用户内存）。
// 先检查 dst 整段都在合法 vma 里且可写，通过才 memcpy。返回 1 成功，0 表示地址不合法。
bool copy_to_user(struct mm_struct *mm, void *dst, const void *src, size_t len)
{
    if (!user_mem_check(mm, (uintptr_t)dst, len, 1))
    {
        return 0;
    }
    memcpy(dst, src, len);
    return 1;
}

// vmm_init - initialize virtual memory management
//          - now just call check_vmm to check correctness of vmm
// 虚拟内存管理的初始化入口（kern_init 里在 proc_init 之前调用）。这里没有全局状态需要初始化，只运行自检 check_vmm。
void vmm_init(void)
{
    check_vmm();
}

// check_vmm - check correctness of vmm
// 自检的总入口：目前只调用 check_vma_struct（check_pgfault 被注释掉了），通过后打印 "check_vmm() succeeded."。
static void
check_vmm(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    check_vma_struct();
    // check_pgfault();

    cprintf("check_vmm() succeeded.\n");
}

// check_vma_struct - 测试 mm_create、vma_create、insert_vma_struct、find_vma、mm_destroy 的正确性。步骤：
//   1) 建一个 mm；先按“降序”插入 10 个 vma（[5i, 5i+2)，i 从 10 到 1），再按“升序”插入 90 个（i 从 11 到 100），
//      共 100 个，每段长 2、间隔 3，所以不重叠；这样既测了头部插入，也测了尾部插入；
//   2) 顺着链表检查：vma 是否按起点升序排好、区间是否正确；
//   3) 对每个 vma 检查 find_vma：区间内的地址（i、i+1）能找到，区间外的地址（i+2、i+3、i+4）找不到；
//   4) 检查地址 0~4（所有 vma 之前）找不到；
//   5) mm_destroy 释放，打印 "check_vma_struct() succeeded!"。
static void
check_vma_struct(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    struct mm_struct *mm = mm_create();
    assert(mm != NULL);

    int step1 = 10, step2 = step1 * 10;

    int i;
    for (i = step1; i >= 1; i--)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    for (i = step1 + 1; i <= step2; i++)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    list_entry_t *le = list_next(&(mm->mmap_list));

    for (i = 1; i <= step2; i++)
    {
        assert(le != &(mm->mmap_list));
        struct vma_struct *mmap = le2vma(le, list_link);
        assert(mmap->vm_start == i * 5 && mmap->vm_end == i * 5 + 2);
        le = list_next(le);
    }

    for (i = 5; i <= 5 * step2; i += 5)
    {
        struct vma_struct *vma1 = find_vma(mm, i);
        assert(vma1 != NULL);
        struct vma_struct *vma2 = find_vma(mm, i + 1);
        assert(vma2 != NULL);
        struct vma_struct *vma3 = find_vma(mm, i + 2);
        assert(vma3 == NULL);
        struct vma_struct *vma4 = find_vma(mm, i + 3);
        assert(vma4 == NULL);
        struct vma_struct *vma5 = find_vma(mm, i + 4);
        assert(vma5 == NULL);

        assert(vma1->vm_start == i && vma1->vm_end == i + 2);
        assert(vma2->vm_start == i && vma2->vm_end == i + 2);
    }

    for (i = 4; i >= 0; i--)
    {
        struct vma_struct *vma_below_5 = find_vma(mm, i);
        if (vma_below_5 != NULL)
        {
            cprintf("vma_below_5: i %x, start %x, end %x\n", i, vma_below_5->vm_start, vma_below_5->vm_end);
        }
        assert(vma_below_5 == NULL);
    }

    mm_destroy(mm);

    cprintf("check_vma_struct() succeeded!\n");
}

// user_mem_check - 检查地址范围 [addr, addr+len) 是否可以被访问，write 为真时按“写”检查，否则按“读”检查。
// 返回 1 表示可以访问，0 表示不可以。
//   mm 不为 NULL（用户进程）：范围必须在用户地址区间内，并且被一个或多个**连续的** vma 完整覆盖；
//       每个 vma 要有对应的权限（VM_WRITE 或 VM_READ）；若是写用户栈（VM_STACK），还不允许写栈区间最低的一页（相当于保护页）。
//       做法是循环：find_vma(start) 取出覆盖 start 的 vma，检查权限，再把 start 跳到该 vma 的末尾，直到覆盖完整个范围；
//       中间只要有一段没有 vma（地址空洞）就失败。
//   mm 为 NULL（内核线程，没有用户地址空间）：只检查整个范围是否都在内核地址区间内（KERN_ACCESS）。
// 它被 copy_from_user / copy_to_user 调用，用来防止用户传入非法指针让内核访问不该访问的内存。
bool user_mem_check(struct mm_struct *mm, uintptr_t addr, size_t len, bool write)
{
    if (mm != NULL)
    {
        if (!USER_ACCESS(addr, addr + len))
        {
            return 0;
        }
        struct vma_struct *vma;
        uintptr_t start = addr, end = addr + len;
        while (start < end)
        {
            if ((vma = find_vma(mm, start)) == NULL || start < vma->vm_start)
            {
                return 0;
            }
            if (!(vma->vm_flags & ((write) ? VM_WRITE : VM_READ)))
            {
                return 0;
            }
            if (write && (vma->vm_flags & VM_STACK))
            {
                if (start < vma->vm_start + PGSIZE)
                { // check stack start & size
                    return 0;
                }
            }
            start = vma->vm_end;
        }
        return 1;
    }
    return KERN_ACCESS(addr, addr + len);
}
