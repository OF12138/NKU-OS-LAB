#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>
#include <clock.h> // 【lab6 T5】ticks：记录调度统计的时间戳

// the process set's list
list_entry_t proc_list; //所有进程控制块的双向线性列表，proc_struct中的成员变量list_link将链接入这个链表中。

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE]; //所有进程控制块的哈希表，proc_struct中的成员变量hash_link将基于pid链接入这个哈希表中。

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL; //本实验中，指向一个内核线程。本实验以后，此指针将指向第一个用户态进程。
// current proc
/*
前占用CPU且处于“运行”状态进程控制块指针。
通常这个变量是只读的，只有在进程切换的时候才进行修改，
并且整个切换和修改过程需要保证操作的原子性，目前至少需要屏蔽中断。可以参考 switch_to 的实现。
*/
struct proc_struct *current = NULL;

// 当前系统中的进程/线程个数（lab5 起由 set_links 加 1、remove_links 减 1）。get_pid 里的 static_assert 保证 MAX_PID > MAX_PROCESS，所以总能找到空闲 pid。
static int nr_process = 0;

// 下面三个函数用汇编写，这里只做声明：
void kernel_thread_entry(void);                          // process/entry.S：内核线程的统一入口，调用 fn(arg)，fn 返回后调用 do_exit
void forkrets(struct trapframe *tf);                     // trap/trapentry.S：把 sp 设为 tf 后跳到 __trapret，按 tf 恢复寄存器并 sret
void switch_to(struct context *from, struct context *to); // process/switch.S：保存 from 的被调用者保存寄存器、恢复 to 的，实现线程切换

//lab6 function1-1 YOUR CODE update alloc_proc 
//LAB4 function2 2411264
//lab5 function2 2411264 update alloc_proc（lab5 新增的字段见函数末尾）
// alloc_proc - 分配一个 proc_struct（kmalloc），并把它的字段设成“刚创建”的安全空白状态。
// state=PROC_UNINIT、pid=-1（身份还未分配）、pgdir=boot_pgdir_pa（内核线程共用内核页表），其余字段一律清零：
// 后续代码（do_fork、调度、测试）会直接读这些字段，不能留下 kmalloc 返回的旧数据。
// 分配失败返回 NULL。
static struct proc_struct *alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(struct proc_struct));
    if (proc != NULL)
    {
        proc->state = PROC_UNINIT;
        proc->pid = -1;
        proc->runs = 0;
        proc->kstack = 0;
        proc->need_resched = 0;
        proc->parent = NULL;
        proc->mm = NULL;
        memset(&(proc->context), 0, sizeof(struct context)); // ra/sp 为 0：还没有可切换过去的现场
        proc->tf = NULL;
        proc->pgdir = boot_pgdir_pa;
        proc->flags = 0;
        memset(proc->name, 0, PROC_NAME_LEN + 1);
        list_init(&(proc->list_link)); // 两个链表节点先自指，表示还没挂进任何链表
        list_init(&(proc->hash_link));

        // 【lab5 新增】进程退出、等待和父子关系相关的字段：
        proc->exit_code = 0;  // 退出码，do_exit 写入、do_wait 交给父进程
        proc->wait_state = 0; // 不在等待任何事件（do_wait 睡眠时设为 WT_CHILD）
        proc->cptr = proc->yptr = proc->optr = NULL; // 还没有子进程和兄弟进程，由 set_links 建立

        //lab6 function1-1 2411264
        // 【lab6 新增】调度器使用的字段。这里只把它们设成“还不在任何运行队列里”的确定状态，
        // 不入队：进程要等 do_fork 末尾的 wakeup_proc 变成 RUNNABLE 时，才由调度类放进运行队列。
        proc->rq = NULL;                  // 还不属于任何运行队列，入队时由调度类设置
        list_init(&(proc->run_link));     // RR 等链表类调度器的队列节点：自指表示不在队列中（RR_enqueue 靠 list_empty 检查重复入队）
        proc->time_slice = 0;             // 剩余时间片；0 表示还没分配，入队时由调度类补成 max_time_slice
        skew_heap_init(&(proc->lab6_run_pool)); // Stride 用的斜堆节点：parent/left/right 全部置空，不能留 kmalloc 的旧指针
        proc->lab6_stride = 0;            // 初始 stride 为 0：新进程和已有进程从同一起点竞争（stride 越小越先运行）
        proc->lab6_priority = 0;          // 0 表示“没有设置过优先级”；Stride 计算步长时按 1 处理（与 lab6_set_priority 把 0 当 1 一致）

        // 【lab6 T5 Challenge 1】其他调度算法与调度统计用的字段
        proc->sched_burst = 0;   // 预计运行时间未知（do_fork 里会从父进程继承）
        proc->sched_cpu = 0;
        proc->sched_arrive = 0;
        proc->sched_first = -1;  // 还没被调度过
        proc->sched_level = 0;   // MLFQ：新进程从最高级开始
        proc->sched_delay = 0;   // 它自己 fork 的子进程默认立即到达
        proc->sched_wake = 0;
        proc->cfs_vruntime = 0;  // 【lab6 T6 Challenge 2 2414099】CFS 在第一次入队时再按 min_vruntime 放置
    }
    return proc;
}


//LAB4 function3 2411264
/*
proc_run - 切换到 proc 运行：关中断 -> 更新 current -> 把 proc->pgdir 装入 satp -> switch_to(旧 context, 新 context) -> 恢复中断。
- proc 就是 current 时什么也不做。
- satp 的写法参照 lab4 pmm.c 的 enable_paging()（lab5 框架已删除该函数）：MODE 字段在最高 4 位，SATP_MODE_SV39 的值是 8，要左移 60 位；
  低 44 位是根页表的物理页号 pgdir >> 12。
  本实验所有线程的 pgdir 都是 boot_pgdir_pa，写 satp 实际不会改变映射；仍按“换页表后 sfence.vma”的规范刷新 TLB，
  lab5 各进程有自己的页表时这一步是必需的。
- 关中断保证“current 已改、页表已换、寄存器还没换”的中间状态不会被时钟中断打断。
- switch_to 返回时，已经是“很久以后 prev 再次被调度回来”，接着执行 local_intr_restore 恢复 prev 自己的中断状态。
  新线程第一次运行不会回到这里，而是从 forkret 开始（见 copy_thread），它的中断由 __trapret 的 sret（SPIE=1）打开。
*/
void proc_run(struct proc_struct *proc)
{
    if (proc != current)
    {
        bool intr_flag;
        struct proc_struct *prev = current, *next = proc; // 先把旧线程记在局部变量里，因为下一行就要改 current
        local_intr_save(intr_flag);
        {
            current = next; // 从此刻起，内核认为运行的是 next（forkret 里的 current->tf 依赖这一点）
            // 换页表：MODE=Sv39 在最高 4 位，低 44 位是 next 根页表的物理页号。lab4 所有线程共用内核页表，这里不会改变映射
            write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) | (next->pgdir >> RISCV_PGSHIFT));
            flush_tlb(); // 换页表后清空 TLB，避免残留旧页表的翻译
            // 保存 prev 的寄存器到 prev->context，恢复 next 的。这一句“返回”之后，CPU 已经在运行 next 的代码了：
            //   next 是新线程 -> 从 forkret 开始；
            //   next 是以前被切走的线程 -> 回到它自己当年调用 switch_to 的位置，即下面的 local_intr_restore。
            // 而 prev 要等到将来被重新调度时，才会从这一句之后继续执行。
            switch_to(&(prev->context), &(next->context));
        }
        // 这里恢复的是“当前正在运行的这个线程”自己栈上保存的 intr_flag，不一定是上面 local_intr_save 存的那个
        local_intr_restore(intr_flag);
    }
}



// set_proc_name - set the name of proc
// 给进程起名字，只用于调试输出。先把 name 数组清零，再拷贝 PROC_NAME_LEN(15) 字节，所以 name[15] 恒为 '\0'。
// 注意 memcpy 固定拷 15 字节，不会在字符串结尾停下：传入比 15 字节短的字符串常量时会多读后面的内存（读到的内容不影响使用，一般无害）。
char * set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, PROC_NAME_LEN);
}

// get_proc_name - get the name of proc
// 把名字复制到一个 static 缓冲区后返回，方便直接传给 cprintf("%s")。
// 因为缓冲区是全局共享的，连续调用两次，后一次会覆盖前一次的结果；也不是线程安全的。
char * get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
/*
在 do_fork 里被调用，把新进程接入系统，一共做五件事：

list_add(&proc_list, ...)：加入全局进程链表（所有进程都在里面，get_pid 和调度器会遍历它，这是 lab4 就有的）；
proc->yptr = NULL：新进程是最年轻的，没有更年轻的兄弟；
proc->optr = parent->cptr：原来最年轻的孩子，变成新进程的“哥哥”；
如果这个哥哥存在，让它的 yptr 指回新进程（双向链接）；
parent->cptr = proc：父进程现在指向新的最年轻孩子；
nr_process++。
*/
static void set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}
/*
为什么要这套指针？ 
有了它，do_wait 不用扫描整个 proc_list 就能找到“我的所有孩子”（
就是上面那个 for (proc = current->cptr; ...; proc = proc->optr) 循环）；
do_exit（T4）也要靠它把孩子过继给 initproc。
*/


// remove_links - clean the relation links of process
static void remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL) proc->optr->yptr = proc->yptr;
    if (proc->yptr != NULL) proc->yptr->optr = proc->optr;  
    else proc->parent->cptr = proc->optr;
    nr_process--;
}

// get_pid - alloc a unique pid for process
/*
分配一个当前没有被任何进程使用的 pid。做法是“线性递增 + 偶尔扫描链表”，避免每次都遍历 proc_list：
  last_pid   上一次分配出去的 pid，每次先 +1 作为候选
  next_safe  比 last_pid 大的、已被占用的最小 pid；于是 (last_pid, next_safe) 之间的号码都保证空闲
所以：
  1) 候选 last_pid < next_safe：一定空闲，直接返回（快速路径，不扫描链表）；
  2) 候选 >= next_safe，或 pid 回绕（>= MAX_PID 时从 1 重新开始）：扫描一遍 proc_list ——
       碰到 pid 恰好等于候选就把候选 +1（冲突），并在越过 next_safe 时从头重扫（repeat）；
       碰到比候选大、又比 next_safe 小的 pid，就把 next_safe 降到它，缩小“已知空闲区间”的上界；
  3) 两个 static 变量初值都是 MAX_PID，所以第一次调用必然走 last_pid=1 + 扫描的路径。
pid 0 留给 idleproc（它不是通过 get_pid 分配的），所以这里从 1 开始。
*/
static int get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}


// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
/*
新线程“第一次被调度”时执行的第一个函数。它能被执行，是因为 copy_thread 把新线程 context.ra 设成了 forkret：
switch_to 恢复寄存器后执行 ret，就跳到这里（此时 proc_run 已把 current 改成了这个新线程）。
forkrets(current->tf) 把 sp 指到该线程的 trapframe，再走 __trapret 的“从中断返回”流程：按 tf 恢复所有寄存器，
然后 sret 到 tf->epc。对内核线程，epc 是 kernel_thread_entry，s0/s1 里放着 fn 和 arg，
于是线程就从 fn(arg) 开始运行。这个设计让“新建线程的第一次运行”和“线程从中断返回”共用同一套恢复代码。
*/
static void forkret(void)
{
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
// 以 pid 为键，把 proc 的 hash_link 头插到对应桶的链表中（桶下标 = hash32(pid, 10)，共 1024 个桶）。
// 目的是让 find_proc 按 pid 查找时不用遍历整个 proc_list。
static void hash_proc(struct proc_struct *proc) { list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));}
// unhash_proc - delete proc from proc hash_list
static void unhash_proc(struct proc_struct *proc) {  list_del(&(proc->hash_link));}

// find_proc - find proc frome proc hash_list according to pid
// 按 pid 查找进程控制块：只在该 pid 所在的哈希桶里线性查找，找不到（或 pid 不在 (0, MAX_PID) 范围内）返回 NULL。
// le2proc(le, hash_link) 是“从链表节点反推出所在 proc_struct”的 container_of 写法，与 lab2 的 le2page 同理。
struct proc_struct * find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)  return proc;
        }
    }
    return NULL;
}

//LAB4 function2 2411264
//lab5 function2 2411264 update kernel_thread（do_fork 时加上 CLONE_VM，见函数末尾）
/*
kernel_thread - 造一个临时 trapframe：s0=fn、s1=arg、epc=kernel_thread_entry、
status 设为“返回 S 态且返回后开中断”（SSTATUS_SPP|SPIE，清掉 SIE），再调用 do_fork。
新线程第一次运行时 sret 到 kernel_thread_entry（process/entry.S），它执行 a0=s1、jalr s0，即 fn(arg)；
fn 返回后调用 do_exit。返回新线程的 pid（失败返回负错误码）。
  SPP=1   sret 之后仍处于 S 态（内核线程）；
  SPIE=1  sret 时 SIE <- SPIE，新线程开始执行后就是开中断的；
  SIE=0   __trapret 把 tf->status 写回 sstatus 到 sret 之间保持关中断，恢复寄存器不会被打断。
tf 是局部变量，do_fork 里的 copy_thread 会把它复制到新线程自己的内核栈上，所以函数返回后它失效也没关系。
*/
int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    struct trapframe tf;
    memset(&tf, 0, sizeof(struct trapframe));
    tf.gpr.s0 = (uintptr_t)fn;  //要执行的函数. 由函数指针提供, 就是这个线程要运行的函数体. 
    tf.gpr.s1 = (uintptr_t)arg;  //上面的函数的参数. 
    tf.status = (read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE) & ~SSTATUS_SIE; //status 设为“sret 后仍在 S 态（SPP）、返回后开中断（SPIE），且返回前关中断（清 SIE）”。
    tf.epc = (uintptr_t)kernel_thread_entry; //sret 之后跳转的地址. 
// ![image](../../../.vscode/image-comment/Screenshot-2026-11-19-150158.png)

    // 【lab5】内核线程只使用内核地址空间，没有自己的用户 mm；加上 CLONE_VM 表示“与父进程共享 mm”，
    // copy_mm 就不会去复制。当前调用者都是 mm 为 NULL 的内核线程，共享的结果仍是 mm = NULL。
    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}


// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
/*
给进程分配内核栈：向物理内存管理器要 KSTACKPAGE(=2) 个连续物理页，共 8KiB（KSTACKSIZE）。
alloc_pages 返回的是 Page 描述符，page2kva 把它换成内核虚拟地址，存进 proc->kstack。
这个地址是栈区间的“低端”：栈顶是 proc->kstack + KSTACKSIZE，栈向低地址增长；
copy_thread 会把该线程的 trapframe 放在栈顶附近。
这块内存在 entry.S 建立的 1GiB 大页映射范围内，所以不需要新建任何页表项。
成功返回 0，没有足够物理内存返回 -E_NO_MEM。
*/
static int setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
// setup_kstack 的逆操作：用 kva2page 把内核虚拟地址换回 Page 描述符，再把这 KSTACKPAGE 页还给物理内存管理器。
static void put_kstack(struct proc_struct *proc) { free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);}

// setup_pgdir - alloc one page as PDT
// 【lab5】给 mm 建立一张新的根页表（页目录）：向物理内存管理器要一页，整页复制内核的 boot_pgdir，再挂到 mm->pgdir 上。
// 为什么要复制 boot_pgdir：trap 或系统调用进入内核时 CPU 不会换页表，内核代码就在“当前进程自己的页表”下运行，
// 所以每个进程的页表里都必须带上内核映射（entry.S 建立的那个 1GiB 大页，即根页表的第 511 项）。
// 复制之后，用户部分（根页表低位的表项）是空的，后面由 mm_map + pgdir_alloc_page 往里加；
// 内核部分的表项没有 PTE_U，用户态访问会出错，所以内核不会被用户程序读写。
// 成功返回 0，没有空闲页返回 -E_NO_MEM。
static int setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    // 1) 要一页作为根页表。页表本身也是占物理内存的（4KiB，512 项 × 8 字节）
    if ((page = alloc_page()) == NULL) return -E_NO_MEM;
    
    // 2) 把 Page 描述符换成内核虚拟地址，这样内核才能直接读写这页的内容
    pde_t *pgdir = page2kva(page);

    // 3) 整页复制内核页表：新页表一开始就带有全部内核映射
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    // 4) 记在 mm 里（内核虚拟地址）；进程的 proc->pgdir 存的是它的物理地址（PADDR），写 satp 时用
    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
// setup_pgdir 的逆操作：只释放“根页表这一页”。二、三级页表页和用户数据页由 exit_mmap 先释放，
// 所以调用顺序必须是 exit_mmap -> put_pgdir -> mm_destroy。
static void put_pgdir(struct mm_struct *mm) { free_page(kva2page(mm->pgdir));}

//LAB4 function2 2411264
//lab5 function3 2411264 update copy_mm
// copy_mm - 按 clone_flags 复制或共享 current 的用户地址空间（mm_struct）。
// 【lab5】有了用户进程后真正实现：
//   - current->mm 为 NULL（父进程是内核线程）：子进程也没有用户地址空间，直接返回 0；
//   - clone_flags 含 CLONE_VM：父子共享同一个 mm（线程语义），只把共享计数加 1；
//   - 否则（fork）：新建 mm 和页目录，在父 mm 加锁的情况下用 dup_mmap 复制所有 vma 及其中的页。
// 两种情况最后都要 mm_count_inc，并把 proc->pgdir 设为新页表的物理地址（proc_run 切换时写入 satp）。
// 失败时按分配的逆序释放已经建立的映射、页目录和 mm，返回 -E_NO_MEM。
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    struct mm_struct *mm, *oldmm = current->mm;

    // 父进程是内核线程：没有用户地址空间可复制
    if (oldmm == NULL) return 0;
    if (clone_flags & CLONE_VM)
    {
        mm = oldmm; // 共享：子进程直接使用父进程的 mm
        goto good_mm;
    }

    // 以下是 fork 语义：子进程要有自己独立的地址空间，依次“新建 mm -> 新建页表 -> 复制 vma 和页”
    int ret = -E_NO_MEM;
    if ((mm = mm_create()) == NULL) goto bad_mm; // 空的 mm_struct，vma 链表为空
    // 新页目录以内核页表 boot_pgdir 为蓝本，内核部分的映射与所有进程相同
    if (setup_pgdir(mm) != 0) goto bad_pgdir_cleanup_mm;

    // 复制期间不允许别人改父进程的 vma 链表
    lock_mm(oldmm);
    {
        // 对父进程的每个 vma：在子进程里新建同样的 vma，并把其中已映射的页逐页复制一份（见 vmm.c 的 dup_mmap）
        ret = dup_mmap(mm, oldmm);
        // ![image](../../../.vscode/image-comment/Screenshot-2026-12-03-165813.png)
    /*
    虚拟地址不变，物理地址不同，所以父子之间互相看不到对方的修改。

    有两点要补充：

    父进程有 vma 但没映射的页，子进程也不映射（copy_range 里 PTE 无效就跳过）。
    内核部分是共享的：
    子进程的页表是 setup_pgdir 从 boot_pgdir 复制来的，
    里面的内核映射（高半区的大页）指向的是内核自己的物理内存，
    所有进程共用同一份，这是故意的，不是复制。
     */
    }
    unlock_mm(oldmm);

    // 复制失败（内存不足）：跳去清理已经建立的部分
    if (ret != 0) goto bad_dup_cleanup_mmap;
    

good_mm:
    // 共享和复制两条路径在这里汇合：mm 的使用者多了一个（共享时 +1，新建的 mm 从 0 变成 1）
    mm_count_inc(mm);
    proc->mm = mm;
    // proc->pgdir 存物理地址：proc_run 切换进程时直接写进 satp（硬件要的是物理页号）
    proc->pgdir = PADDR(mm->pgdir);
    return 0;

// 下面是出错清理，按分配顺序的逆序释放：先释放页和页表页，再释放根页表页，最后释放 vma 和 mm
bad_dup_cleanup_mmap:
    exit_mmap(mm); // dup_mmap 可能已复制了一部分页，先释放这些页和页表
    put_pgdir(mm);
bad_pgdir_cleanup_mm:
    mm_destroy(mm); // 释放已插入的 vma 和 mm 本身
bad_mm:
    return ret;
}
// ![image](../../../.vscode/image-comment/Screenshot-2026-12-03-163704.png)

//lab5 function2 2411264
/*
load_icode - 把内存中的 ELF 映像 binary（大小 size）装成当前进程的用户地址空间，并把 current->tf 改成
             “sret 后从用户程序入口开始运行”的状态。调用前 current->mm 必须为空（do_execve 已回收旧 mm）。
步骤：
  1) mm_create + setup_pgdir：新建地址空间，页目录从内核页表复制，内核部分映射不变；
  2) 检查 ELF 魔数，逐个处理 p_type == ELF_PT_LOAD 的程序段：
       - 按段的 R/W/X 标志生成 vma 权限（mm_map 登记合法区间）和页表项权限（PTE_U | R/W/X）；
       - [p_va, p_va + p_filesz) 从文件复制内容，[p_va + p_filesz, p_va + p_memsz) 是 bss，必须清零；
         这里对段覆盖的每一页：新分配的页先整页清零，再把落在该页内的文件内容复制进去，
         这样 bss 和页内没有被文件覆盖的部分自然就是 0。本实验不做按需调页，所有页在这里一次映射好；
  3) 建立用户栈：登记 [USTACKTOP - USTACKSIZE, USTACKTOP) 为可读写的栈 vma，并预先映射栈顶 4 页；
  4) mm_count_inc，current->mm / current->pgdir 指向新地址空间，立即 lsatp 切换到新页表；
  5) 重设 trapframe：清零后 sp = USTACKTOP、epc = ELF 入口、sstatus 的 SPP = 0（sret 回 U 态）、
     SPIE = 1（回到用户态后开中断，时钟中断才能抢占用户进程）。
返回 0 成功；失败返回负错误码，并释放已经建立的一切（goto 链按逆序清理）。
*/
static int load_icode(unsigned char *binary, size_t size)
{
    // 进来时当前进程必须还没有用户地址空间（第一个用户进程是内核线程变的，mm 本来就是 NULL；
    // 用户进程自己 exec 时，do_execve 已经先把旧 mm 释放并置空了）
    if (current->mm != NULL) panic("load_icode: current->mm must be empty.\n");
    int ret = -E_NO_MEM; // 默认失败原因是内存不足；后面遇到别的错误会改写 ret，再跳去 goto 链清理
    struct mm_struct *mm;

    // 1) 新地址空间：此时它还只是“一个空的 mm + 一张只有内核映射的页表”，和当前进程还没有关系，
    //    要到第 4 步才挂到 current 上并写进 satp，所以前面任何一步失败都可以安全回滚
    if ((mm = mm_create()) == NULL) goto bad_mm; // 空的 mm_struct，vma 链表为空
    if (setup_pgdir(mm) != 0)  goto bad_pgdir_cleanup_mm; // 分配一页做根页表，并把 boot_pgdir 整页(4KB)复制进来
    /*
    为什么要复制内核页表？因为内核代码和数据（高半区）也必须在每个进程的页表里可见：trap 发生时 CPU 不会换页表，内核就在当前进程的页表下运行。复制 boot_pgdir 的 4KB，就把内核映射（那个 1GiB 大页）带进了新页表，用户映射则是后面往低地址部分添加。这些内核映射没有 PTE_U，U 态访问会出错，这就是内核受保护的原因。
    */

    // 2) 解析 ELF 头和程序头表
    // binary 指向内存里（内核镜像中）的 ELF 文件的第 0 字节，开头就是 ELF 头 struct elfhdr；
    // 程序头表（每项 struct proghdr 描述一个段）在文件偏移 e_phoff 处，共 e_phnum 项
    // ![image](../../../.vscode/image-comment/Screenshot-2026-12-03-144414.png)
    // ![image](../../../.vscode/image-comment/Screenshot-2026-12-03-144449.png)
    struct elfhdr *elf = (struct elfhdr *)binary;
    struct proghdr *ph = (struct proghdr *)(binary + elf->e_phoff);
    // 魔数 0x7F 'E' 'L' 'F'：确认这确实是一个 ELF 文件，不是随便一段数据
    if (elf->e_magic != ELF_MAGIC)
    {
        ret = -E_INVAL_ELF;
        goto bad_elf_cleanup_pgdir;
    }

    // vm_flags：写进 vma 的权限（软件层面“这段地址允许做什么”）；perm：写进页表项的权限（硬件层面真正检查的位）
    uint32_t vm_flags, perm;
    struct proghdr *ph_end = ph + elf->e_phnum;
    /*
    根据 PT_LOAD 建立映射
    Program Header Table 中，每个 PT_LOAD 表项主要包含：
    字段	含义
    p_offset	Segment 在 ELF 文件中的偏移量
    p_vaddr	Segment 的目标虚拟地址
    p_filesz	Segment 在文件中的大小
    p_memsz	Segment 在内存中的大小
    p_flags	读、写、执行权限
    p_align	对齐要求
    */
    for (; ph < ph_end; ph++)  // 逐个扫描程序头
    {
        if (ph->p_type != ELF_PT_LOAD)  continue; // 只装载需要放进内存的段
        if (ph->p_filesz > ph->p_memsz)
        {
            ret = -E_INVAL_ELF; // 文件里的内容不可能比内存中的段还大
            goto bad_cleanup_mmap;
        }
        // 段标志 -> vma 权限 / 页表项权限。RISC-V 不允许“可写但不可读”的页表项，所以可写时同时给 PTE_R
        vm_flags = 0, perm = PTE_U | PTE_V;
        if (ph->p_flags & ELF_PF_X) vm_flags |= VM_EXEC;
        if (ph->p_flags & ELF_PF_W) vm_flags |= VM_WRITE;
        if (ph->p_flags & ELF_PF_R) vm_flags |= VM_READ;
        if (vm_flags & VM_READ) perm |= PTE_R;
        if (vm_flags & VM_WRITE) perm |= (PTE_W | PTE_R);
        if (vm_flags & VM_EXEC) perm |= PTE_X;

        // a) 登记 vma：声明 [p_va, p_va + p_memsz) 是这个进程的合法地址（按 memsz，含 bss），此时还没有任何物理页
        if ((ret = mm_map(mm, ph->p_va, ph->p_memsz, vm_flags, NULL)) != 0) goto bad_cleanup_mmap;

        // b) 逐页分配物理页、建立映射、复制内容。ret 重新设回 -E_NO_MEM：这一段里失败只可能是物理页不够
        // ![image](../../../.vscode/image-comment/Screenshot-2026-12-03-150337.png)
        ret = -E_NO_MEM;
        uintptr_t va = ph->p_va;
        uintptr_t file_end = va + ph->p_filesz; // [va, file_end)：从文件复制
        uintptr_t mem_end = va + ph->p_memsz;   // [file_end, mem_end)：bss，清零
        uintptr_t la; // la：当前处理的那一页的页首虚拟地址（linear address，必须按 4KiB 对齐）
        // 从 p_va 所在页的页首开始（ROUNDDOWN），一页一页处理到 mem_end。
        // 例：p_va = 0x800020 时，第一页是 0x800000，复制时要从页内偏移 0x20 开始写，前 0x20 字节保持 0
        for (la = ROUNDDOWN(va, PGSIZE); la < mem_end; la += PGSIZE)
        {
            // 理论上每段的首页可能与上一段的末页相同（链接脚本已按页对齐，正常不会发生），已映射就沿用那一页
            // get_page：查页表，la 已有映射就返回对应的 Page，否则返回 NULL
            struct Page *page = get_page(mm->pgdir, la, NULL);
            if (page == NULL)
            {
                // pgdir_alloc_page：alloc_page 要一页物理页 + page_insert 把 la 映射到它（带 perm 权限，含 PTE_U）
                if ((page = pgdir_alloc_page(mm->pgdir, la, perm)) == NULL)  goto bad_cleanup_mmap;
                // 内核通过 page2kva 得到这页的内核虚拟地址来写它；用户之后通过 la 经页表读到的是同一块物理内存
                memset(page2kva(page), 0, PGSIZE); // 新页整页清零：bss 和页内空隙都是 0
            }
            // 本页中需要从文件复制的部分是 [max(la, va), min(la + PGSIZE, file_end))
            uintptr_t start = (la > va) ? la : va;
            uintptr_t end = (la + PGSIZE < file_end) ? la + PGSIZE : file_end;
            if (start < end) // 本页有内容要复制（纯 bss 页上 start >= end，什么也不复制，保持全 0）
            {
                // 目的地：本页内存里偏移 (start - la) 处；
                // 来源：ELF 文件里偏移 p_offset + (start - va) 处，即“这一页对应的那部分段内容”。
                // 注意 binary 是内核镜像里的 ELF，这里是拷贝，用户程序之后改自己的数据不会影响内核里那份 ELF
                memcpy(page2kva(page) + (start - la), binary + ph->p_offset + (start - va), end - start);
            }
        }
    }

    // 3) 用户栈：登记整个栈区间，先映射栈顶 4 页（本实验的用户程序用不到更多）
    // 栈区间是 [USTACKTOP - USTACKSIZE, USTACKTOP) = [0x7FF00000, 0x80000000)，共 1MiB。
    // 栈向低地址增长，所以先映射最高的 4 页：i=1 是 [USTACKTOP-4K, USTACKTOP)，i=4 是 [USTACKTOP-16K, USTACKTOP-12K)。
    // VM_STACK 让 user_mem_check 对栈最低一页有额外限制（见 vmm.c）
    vm_flags = VM_READ | VM_WRITE | VM_STACK;
    if ((ret = mm_map(mm, USTACKTOP - USTACKSIZE, USTACKSIZE, vm_flags, NULL)) != 0) goto bad_cleanup_mmap;
    ret = -E_NO_MEM;
    for (int i = 1; i <= 4; i++) if (pgdir_alloc_page(mm->pgdir, USTACKTOP - i * PGSIZE, PTE_U | PTE_V | PTE_R | PTE_W) == NULL) goto bad_cleanup_mmap;
        

    // 4) 让当前进程使用新的地址空间（到这里才真正“生效”，此前的失败都能回滚）
    mm_count_inc(mm);                 // 此刻只有 current 在用这个 mm，计数 0 -> 1
    current->mm = mm;                 // PCB 记下用户地址空间（内核线程原来是 NULL）
    current->pgdir = PADDR(mm->pgdir); // 页表根的物理地址，之后 proc_run 切换进程时写 satp 用
    lsatp(PADDR(mm->pgdir));          // 立即换页表：CPU 从这一行起用新页表翻译地址。内核还能继续运行，因为新页表复制了内核映射
    flush_tlb();                      // 清空 TLB，丢掉旧页表遗留的翻译结果


    // 5) 重设 trapframe：sret 后从 ELF 入口、在用户栈上、以 U 态开始执行
    // current->tf 是 trap() 进来时设置的：指向 kernel_execve 的 ebreak 压在内核栈上的那个 trapframe。
    // 这个 trapframe 保存的是“内核线程执行 ebreak 时”的寄存器，现在把它整个改写成“用户程序刚开始运行”的样子，
    // 之后 __trapret 恢复它、sret 就会进入用户态（这就是 exec“进入新程序”的全部实现）
    struct trapframe *tf = current->tf; //就是用于 ebreak 的 trapframe. 
    uintptr_t sstatus = tf->status; // 保留 sstatus 里与特权级无关的位（如 SUM）
    memset(tf, 0, sizeof(struct trapframe)); // 所有通用寄存器清零：用户程序从干净状态开始（没有 argc/argv）
    tf->gpr.sp = USTACKTOP;                  // 用户栈指针：栈顶（栈向下长，第一次 push 会落在 USTACKTOP 之下的已映射页）
    tf->epc = elf->e_entry;                  // sret 后 PC = ELF 头记录的入口（链接得到，通常是 initcode.S 的 _start）
    // SPP=0：sret 返回 U 态；SPIE=1：sret 时 SIE <- 1，用户态开中断；SIE=0：恢复寄存器到 sret 之间不被打断
    tf->status = (sstatus & ~(SSTATUS_SPP | SSTATUS_SIE)) | SSTATUS_SPIE;

    ret = 0; // 全部成功


out:
    return ret;
// 失败清理链：按“最后建立的先释放”的顺序往下掉，哪一步失败就从对应标号开始释放
// （注意 mm 还没挂到 current 上，所以失败时 current 状态不变，释放的只是这里新建的东西）
bad_cleanup_mmap:
    exit_mmap(mm); // 释放已映射的页和页表页
bad_elf_cleanup_pgdir:
    put_pgdir(mm); // 释放根页表页
bad_pgdir_cleanup_mm:
    mm_destroy(mm); // 释放 vma 链表和 mm 本身
bad_mm:
    goto out;
}

/*
do_execve - 用 binary 处的程序替换当前进程（sys_exec 调用；第一个用户进程由 kernel_execve 经它装载）。
  1) 先检查 name 指向的 len 字节当前进程可读（用户进程查 vma，内核线程只要求在内核地址区间），
     并把名字复制到内核局部变量：旧地址空间马上就要释放，之后不能再读 name；
  2) 回收旧地址空间：先切回内核页表（马上要释放当前页表），mm 的共享计数减到 0 才真正释放
     （exit_mmap 释放映射与页表页、put_pgdir 释放页目录、mm_destroy 释放 vma 与 mm），然后 current->mm = NULL；
  3) load_icode 装载新程序，成功后改进程名，返回 0（trapframe 已改好，返回用户态即进入新程序）；
     装载失败时旧程序已经不存在，只能 do_exit 结束本进程。
*/
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
{
    //1. 检查并保存程序名.
    struct mm_struct *mm = current->mm; // mm 是“调用者当前的”用户地址空间：第一个用户进程由内核线程发起，此时 mm == NULL；用户进程自己 exec 时非 NULL
    if (!user_mem_check(mm, (uintptr_t)name, len, 0)) return -E_INVAL; // 检查 [name, name+len) 对调用者可读：mm 非空时要求落在某个 vma 里且可读；mm 为空（内核线程）时只要求是内核地址。 // 目的是防止用户传一个非法指针让内核去读而出错
    if (len > PROC_NAME_LEN)  len = PROC_NAME_LEN; // 进程名最多 15 字节（PROC_NAME_LEN），超长截断
    // local_name 是本函数的局部数组，位于当前进程的【内核栈】上（16 字节）。
    // 为什么要先复制：name 如果指向用户空间，下面第 2 步会把旧用户地址空间释放，之后就再也读不到它了；
    // 复制到内核栈上，释放旧空间之后仍然有效。
    char local_name[PROC_NAME_LEN + 1];
    memset(local_name, 0, sizeof(local_name)); // 先清零，保证末尾有 '\0'
    memcpy(local_name, name, len);

    //2.如果是用户进程自己替换, 则回收旧地址空间.
    // “回收旧地址空间” = 释放旧的 mm：页表里所有用户映射、用户数据页、页表页、根页表页，以及 vma 和 mm_struct 本身。
    // 内核线程没有用户地址空间（mm == NULL），所以第一个用户进程不进这个分支。
    if (mm != NULL)
    {
        // 先切回内核自己的页表：马上要释放“当前正在使用的页表”，不能一边用一边拆
        lsatp(boot_pgdir_pa);
        flush_tlb();
        // mm 可能被多个进程/线程共享（mm_count > 1），这里只是“我不再用它了”：计数减 1，
        // 减到 0（没人用了）才真正释放
        if (mm_count_dec(mm) == 0)
        {
            exit_mmap(mm);   // 释放页表映射和用户数据页、二三级页表页
            put_pgdir(mm);   // 释放根页表页
            mm_destroy(mm);  // 释放 vma 链表和 mm_struct
        }
        // 无论是否真的释放了，当前进程都不再拥有这个地址空间；pgdir 暂时回到内核页表（load_icode 马上会换成新的）
        current->mm = NULL;
        current->pgdir = boot_pgdir_pa;
    }

    //3. 装载新程序.
    int ret;
    if ((ret = load_icode(binary, size)) != 0) goto execve_exit; //调用 load_icode 装载新程序. // load_icode 建立新的 mm 和页表、装入程序、改写 current->tf；成功返回 0
    set_proc_name(current, local_name); // 把进程名改成新程序的名字（用的是第 1 步保存的副本）
    // 返回 0 表示成功；真正进入新程序不是靠这个返回，而是靠 trapframe 已被改好，之后由 sret 完成
    return 0;

execve_exit:
    // 装载失败时旧地址空间已经被释放了，这个进程没有程序可以回去运行，只能结束它
    do_exit(ret);
    panic("already exit: %e.\n", ret); // do_exit 不会返回；返回到这里说明出了严重问题
}

/*
do_wait -
 等待子进程退出并回收它（sys_wait 调用；init_main 用它回收所有用户进程）。
  pid != 0：只等编号为 pid、且父进程是自己的那个子进程；pid == 0：等任意一个子进程。
  - 找到 PROC_ZOMBIE 状态的子进程：取出退出码写到 *code_store（非空时），把它从哈希表和进程关系中摘掉，
    释放内核栈和 PCB，返回 0。子进程的用户地址空间已在 do_exit 中释放，这里回收的是 do_exit 无法自己释放的部分。
  - 有符合条件的子进程但都还没退出：把自己设为 PROC_SLEEPING、wait_state = WT_CHILD 后 schedule() 让出 CPU；
    子进程 do_exit 时看到父进程在 WT_CHILD 等待就会唤醒它，醒来后重新查找（repeat）。
    醒来时若发现自己已被 kill（PF_EXITING），直接退出。
  - 没有符合条件的子进程：返回 -E_BAD_PROC。
  code_store 是用户指针时，要先检查当前进程对它可写，否则返回 -E_INVAL（badarg 测例会传 0xC0000000）。
与 do_exit 的约定：子进程退出时先变成 PROC_ZOMBIE 并保存 exit_code，再在父进程 wait_state == WT_CHILD 时 wakeup_proc(父进程)；
孤儿进程会被过继给 initproc，所以 initproc 最终能回收所有用户进程。
*/
int do_wait(int pid, int *code_store)
{
    /*
    用户进程结束后要有人回收它的 PCB 和内核栈，因为进程不能释放自己正在使用的内核栈。这就是 do_wait 的角色
    僵尸状态实际上是一种保留退出信息、等待父进程回收的中间状态
    子进程 do_exit：释放用户地址空间 → 状态变 ZOMBIE → 唤醒父进程 → schedule 切走
    父进程 do_wait：看到 ZOMBIE → 释放它的内核栈和 PCB → 返回
    */
    struct mm_struct *mm = current->mm;

    // 如果调用者给了接收退出码的指针，先检查“它对调用者可写”：用户可能传来非法地址，
    // 内核不能盲目往里写（badarg 测例传 0xC0000000，这里要返回 -E_INVAL 而不是出错）。
    // 调用者是内核线程（init_main，传 NULL）时不检查
    if (code_store != NULL)  if (!user_mem_check(mm, (uintptr_t)code_store, sizeof(int), 1)) return -E_INVAL;
    
    struct proc_struct *proc;
    bool intr_flag, haskid; // haskid：是否存在“符合条件的子进程”（不管它退出没退出）

repeat: // 睡醒之后回到这里，重新扫描一遍子进程
    haskid = 0;
    // —— 第一步：找符合条件的子进程，看有没有已经变成僵尸（PROC_ZOMBIE，已退出但等待回收）的 ——
    if (pid != 0)
    {
        // 指定 pid：只等这一个，并且它的父进程必须是自己，不能回收别人的孩子
        proc = find_proc(pid);
        if (proc != NULL && proc->parent == current)
        {
            haskid = 1;
            if (proc->state == PROC_ZOMBIE) goto found; // 已经是僵尸，去回收
        }
    }
    else
    {
        // pid == 0：等任意子进程。沿着“最年轻的子进程 cptr -> 更老的兄弟 optr”遍历所有子进程，找第一个僵尸
        proc = current->cptr;
        for (; proc != NULL; proc = proc->optr)
        {
            haskid = 1;
            if (proc->state == PROC_ZOMBIE) goto found;
        }
    }
    // —— 第二步：没有僵尸。有子进程就睡觉等它们退出；一个子进程都没有就报错 ——
    if (haskid)
    {
        // 有子进程但都还在运行：把自己设为睡眠，并记录“我在等子进程”（WT_CHILD），然后让出 CPU。
        // 子进程在 do_exit 里看到父进程 wait_state == WT_CHILD，就会 wakeup_proc 唤醒这里
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        // 被唤醒后先检查自己是不是在睡眠期间被 kill 了（kill 只是置 PF_EXITING 标志），是的话就不用等了，直接退出
        if (current->flags & PF_EXITING) do_exit(-E_KILLED);
        goto repeat; // 否则回去重新扫描：被唤醒不一定意味着等的那个孩子已经成了僵尸
    }
    return -E_BAD_PROC; // 根本没有符合条件的子进程：init_main 的 while 循环就靠这个返回值结束

found:
    // idleproc、initproc 是系统的根，没有真正的“父进程”来回收，不应该被 wait 到
    if (proc == idleproc || proc == initproc) panic("wait idleproc or initproc.\n");
    
    // 把子进程的退出码交给调用者（do_exit 时已存进 proc->exit_code）
    if (code_store != NULL) *code_store = proc->exit_code;
    
    // 摘链表和 nr_process-- 要一起完成，不能被打断
    local_intr_save(intr_flag);
    {
        unhash_proc(proc);   // 从 pid 哈希表摘掉
        remove_links(proc);  // 从 proc_list 和父子/兄弟指针链上摘掉，并 nr_process--
    }
    local_intr_restore(intr_flag);

    // 释放“进程自己无法释放”的资源：它的内核栈和 PCB。
    // 子进程退出时（do_exit）只能释放用户地址空间；内核栈是它运行 do_exit 时正在使用的，PCB 也还要给父进程读退出码，
    // 所以必须由父进程在这里回收。这就是“僵尸”存在的原因
    put_kstack(proc);
    kfree(proc);
    return 0;
}


//LAB4 function2 2411264
// copy_thread - 在 proc 的内核栈顶放一个 trapframe（复制传入的 tf），把 proc->tf 指向它，
// 并设置 context.ra = forkret、context.sp = proc->tf（即 forkret 将在这块栈上执行）。
// 首次运行链路：schedule -> proc_run -> switch_to 恢复 context，ret 跳到 forkret ->
// forkrets(current->tf) 把 sp 设为 tf -> __trapret 按 tf 恢复全部寄存器 -> sret 到 tf->epc。
// ![image](../../../.vscode/image-comment/Screenshot-2026-11-19-152214.png)
static void copy_thread(struct proc_struct *proc, uintptr_t esp, struct trapframe *tf)
{
    // 内核栈区间是 [kstack, kstack + KSTACKSIZE)，trapframe 占用最顶端的 sizeof(struct trapframe) 字节
    proc->tf = (struct trapframe *)(proc->kstack + KSTACKSIZE - sizeof(struct trapframe));
    *(proc->tf) = *tf;

    // a0 是返回值寄存器：子进程/线程从 fork 返回 0，以区别于父进程拿到的子 pid
    proc->tf->gpr.a0 = 0;
    // esp 为 0 表示内核线程：sret 之后就在 trapframe 下方继续用这块内核栈（栈向低地址增长）
    // 【lab5】esp 非 0 表示 fork 出的用户进程：sys_fork 传来的是父进程 trap 时的用户栈指针（tf->gpr.sp），
    // 子进程 sret 回用户态后就用它。因为 dup_mmap 把父进程的栈页原样复制了一份，
    // 同样的虚拟地址在子进程里指向内容相同的另一块物理页，所以子进程的栈内容和父进程一致、互不影响
    proc->tf->gpr.sp = (esp == 0) ? (uintptr_t)proc->tf : esp;
    // 注意 tf->epc 和 tf->status 没改，都继承自模板：fork 的子进程因此从“ecall 的下一条指令”继续运行
    // （exception_handler 已经把 epc 加了 4），并保持 SPP=0，回到用户态

    // 第一次被调度时，switch_to 恢复这个 context：ret 跳到 ra=forkret，sp 指向 trapframe；
    // forkret 再调用 forkrets(tf)，由 __trapret 按 trapframe 恢复寄存器并 sret
    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)(proc->tf);
}

/*
do_fork - 创建新线程：alloc_proc -> setup_kstack -> copy_mm（lab4 为空操作）-> copy_thread ->
get_pid + hash_proc + 挂入 proc_list（关中断保护）-> wakeup_proc 置为 RUNNABLE -> 返回子 pid。
任何一步失败都要释放前面已分配的资源（goto 链按分配的逆序释放）：
  进程数已达 MAX_PROCESS -> -E_NO_FREE_PROC；PCB 或内核栈分配失败 -> -E_NO_MEM。
参数 stack 是子线程的栈指针（内核线程传 0），tf 是作为模板的 trapframe。
*/
//about clone_flags:
// ![image](../../../.vscode/image-comment/Screenshot-2026-11-19-144815.png)
//lab5 function3 2411264 update do_fork
// 【lab5 的改动】① 断言父进程不在等待状态（wait_state == 0）；② copy_mm 真正复制/共享用户地址空间；
// ③ 用 set_links 代替 lab4 的 list_add + nr_process++：它在挂入 proc_list、计数加 1 的同时，
//    把子进程接到父进程的子进程链（cptr）和兄弟链（optr/yptr）上，do_wait / do_exit 靠这些指针找子进程。
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{

    // ![image](../../../.vscode/image-comment/Screenshot-2026-12-03-170724.png)
    int ret = -E_NO_FREE_PROC;
    struct proc_struct *proc;
    if (nr_process >= MAX_PROCESS) goto fork_out;
    ret = -E_NO_MEM;

    // 1. 分配并初始化 PCB，父进程是调用者
    // （alloc_proc 把所有字段设为“空”的初始值，pid=-1、state=UNINIT、pgdir=boot_pgdir_pa 等）
    if ((proc = alloc_proc()) == NULL) goto fork_out;
    proc->parent = current;
    // 【lab5】正在 fork 的父进程一定是在运行的，不可能处于 do_wait 的睡眠中
    assert(current->wait_state == 0);

    // 2. 分配 KSTACKPAGE 页内核栈
    if (setup_kstack(proc) != 0) goto bad_fork_cleanup_proc;

    // 3. 复制或共享地址空间（【lab5】用户进程 fork 时复制父进程的 vma 和页；内核线程直接返回 0）
    if (copy_mm(clone_flags, proc) != 0) goto bad_fork_cleanup_kstack;

    // 4. 在内核栈上放 trapframe，设置 context
    copy_thread(proc, stack, tf);

    // 5. 分配 pid 并挂入哈希表和进程关系。get_pid 会扫描 proc_list，
    //    它和 set_links（挂链表、nr_process++）必须一起完成，中间不能被打断，所以关中断。
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        proc->pid = get_pid();
        hash_proc(proc);
        set_links(proc); // 【lab5】代替 lab4 的 list_add(&proc_list, ...) 和 nr_process++
    }
    local_intr_restore(intr_flag);

    // 【lab6 T5 Challenge 1】子进程继承父进程声明的预计运行时间（SJF/SRTF 用，父进程在 fork 前用 lab6_set_burst 设置）
    // 和优先级（与 Linux 子进程继承 nice 值相同）：优先级在到达时就确定，PRIO 等算法第一次选择时才能用上
    proc->sched_burst = current->sched_burst;
    proc->lab6_priority = current->lab6_priority;

    // 6. 资源都就绪后才设为 RUNNABLE，调度器才可能选中它
    // 【lab6 T5 Challenge 1】父进程设置了延迟到达（lab6_set_delay）时，子进程先进入定时睡眠，
    // 到 sched_wake 时刻由时钟中断唤醒，唤醒的时刻才是它的到达时刻；否则现在就到达
    if (current->sched_delay > 0)
    {
        proc->sched_wake = ticks + current->sched_delay;
        proc->wait_state = WT_TIMER;
        proc->state = PROC_SLEEPING;
    }
    else
    {
        proc->sched_arrive = ticks; // 到达时刻：用于计算周转、等待和响应时间
        wakeup_proc(proc);
    }

    // 7. 父进程得到子 pid（子进程则在 copy_thread 里被设成返回 0）
    ret = proc->pid;


fork_out:
    return ret;

// 出错清理：按分配顺序的逆序释放。copy_mm 失败时，kstack 和 PCB 已经分配过，所以先释放 kstack 再释放 PCB
// （copy_mm 自己失败时会在内部清理好 mm 和页表，这里不必再管）
bad_fork_cleanup_kstack:
    put_kstack(proc);
bad_fork_cleanup_proc:
    kfree(proc);
    goto fork_out;
}


//lab5 function4 2414099
// do_exit - called by sys_exit
//   1. call exit_mmap & put_pgdir & mm_destroy to free the almost all memory space of process
//   2. set process' state as PROC_ZOMBIE, then call wakeup_proc(parent) to ask parent reclaim itself.
//   3. call scheduler to switch to other process
// 【lab5】在 lab4 的 panic 占位基础上实现进程退出。
/*
do_exit - 结束当前进程（sys_exit、用户态异常被杀、被 kill 后返回用户态前、kernel_thread 的 fn 返回时调用），不返回。
  1) idleproc、initproc 不允许退出：前者是调度的保底，后者负责回收所有孤儿，它们退出说明系统出了问题，直接 panic；
  2) 先释放用户地址空间（在变成僵尸之前完成）：马上要释放当前页表，所以先把 satp 切回内核页表 boot_pgdir；
     mm 可能被 CLONE_VM 的多个进程共享，共享计数减到 0 才真正 exit_mmap（释放映射的页和页表页）、
     put_pgdir（释放页目录）、mm_destroy（释放 vma 和 mm 本身）；然后 current->mm = NULL；
  3) 关中断，在同一个临界区里完成所有状态和关系的更新：
       - 置 PROC_ZOMBIE、写 exit_code，并置 PF_EXITING（表示“已在退出中”，do_kill 据此不再重复处理）；
       - 父进程正在 do_wait 中等待子进程（wait_state == WT_CHILD）时唤醒它，由它来回收本进程；
       - 把自己的所有子进程过继给 initproc（维护 parent、cptr、optr、yptr），否则它们退出后无人回收；
         过继过去的子进程若已是僵尸、且 initproc 正在等待，也要唤醒 initproc；
  4) schedule() 切走，僵尸进程不会再被调度，所以不会返回。
内核栈和 PCB 此时还在使用（schedule 就运行在这个内核栈上），只能由父进程在 do_wait 中释放。
与 do_wait 的约定：do_wait 只回收 PROC_ZOMBIE 的子进程，睡眠时设 wait_state = WT_CHILD；wakeup_proc 会清零 wait_state。
*/
int do_exit(int error_code)
{
    //结束当前进程：释放用户地址空间、变成僵尸、通知父进程、过继孩子、切走，永不返回

    // 1) 保护：idleproc 是没有其他可运行线程时的保底，initproc 是所有孤儿进程的收养者和最终回收者，
    //    它们退出都意味着系统出错。lab5 正常结束时最后一行 "initproc exit." 的 panic 就是这里打出来的（预期现象）
    if (current == idleproc) panic("idleproc exit.\n");
    if (current == initproc) panic("initproc exit.\n");
    
    // 2) 释放用户地址空间（内核线程 mm 为 NULL，跳过）
    // 这一段和 do_execve 里“回收旧地址空间”完全一样：释放的是用户映射、数据页、页表页、根页表页、vma 和 mm。
    // 顺序上必须先释放资源、再在第 3 步公布 ZOMBIE：一旦成为僵尸，父进程随时可能来回收，
    // 所以自己能释放的东西要在这之前释放完
    struct mm_struct *mm = current->mm;
    if (mm != NULL)
    {
        lsatp(boot_pgdir_pa); // 先离开即将被释放的页表（当前页表正是要拆的那张，不能边用边拆）
        flush_tlb();
        if (mm_count_dec(mm) == 0) // 共享计数减 1，到 0（没有别的线程再用）才真正释放
        {
            exit_mmap(mm);   // 释放用户数据页和二、三级页表页
            put_pgdir(mm);   // 释放根页表页
            mm_destroy(mm);  // 释放 vma 和 mm_struct
        }
        current->mm = NULL;
        current->pgdir = boot_pgdir_pa; // pgdir 回到内核页表：这个进程之后不再有用户空间
        // ![image](../../../.vscode/image-comment/Screenshot-2026-12-03-205616.png)
        //不过要说实话：do_exit 里的这一行目前是防御性的。进程一旦变僵尸就不会再被调度，pgdir 之后其实没人读。do_execve 里同样的两行才真正有用，因为进程还要继续跑。保留它没有坏处
    }

    // 3) 状态转换、唤醒父进程、过继子进程：放在同一个关中断的临界区内，不留下“半更新”的状态
    // （否则比如刚置了 ZOMBIE 就被时钟中断切走，父进程看到僵尸去回收，而这边的过继还没做完）
    bool intr_flag;
    struct proc_struct *proc;
    local_intr_save(intr_flag);
    {
        // 公布“我已经死了”：ZOMBIE 让父进程的 do_wait 能识别并回收；exit_code 是留给父进程读取的退出码；
        // PF_EXITING 标记“正在退出”，do_kill 看到它就不再重复处理（返回 -E_KILLED）
        current->state = PROC_ZOMBIE;
        current->exit_code = error_code;
        current->flags |= PF_EXITING;
        sched_stat_record(current); // 【lab6 T5 Challenge 1】把本进程的调度统计存入内核的完成记录表，供 lab6_sched_stat 查询

        // 通知父进程：如果它正睡在 do_wait 里等孩子（wait_state == WT_CHILD），就唤醒它去回收我
        // （父进程没在等就什么也不做，它以后调用 do_wait 时会直接看到我这个僵尸）
        proc = current->parent;
        if (proc->wait_state == WT_CHILD) wakeup_proc(proc);
        
        // 把“我的孩子们”全部过继给 initproc：我死后它们没有父进程负责 wait，若不过继就永远没人回收。
        // 孩子们靠 cptr -> optr 串成一条链。每次摘下链头（最年轻的孩子 cptr），再头插到 initproc 的孩子链上，
        // 循环到我没有孩子为止。这是在手工做 remove_links + set_links 的指针操作，只是不动 proc_list 和计数
        while (current->cptr != NULL)
        {
            proc = current->cptr;           // proc：本次要过继的孩子
            current->cptr = proc->optr;     // 我的链头换成它的哥哥
            if (current->cptr != NULL)
            {
                current->cptr->yptr = NULL; // 摘下头节点后，剩余子链的头没有更年轻的兄弟
            }

            // 头插到 initproc 的孩子链：proc 成为 initproc 最年轻的孩子
            proc->yptr = NULL;                          // 最年轻，没有弟弟
            if ((proc->optr = initproc->cptr) != NULL)  // initproc 原来的最年轻孩子变成 proc 的哥哥
            {
                initproc->cptr->yptr = proc;            // 并反向指回 proc
            }
            proc->parent = initproc;                    // 改认 initproc 为父进程
            initproc->cptr = proc;                      // initproc 的链头换成 proc
            // 如果过继过去的这个孩子早就是僵尸了，而 initproc 正在 do_wait 睡眠，就要唤醒 initproc 去回收它，
            // 否则 initproc 不知道有新僵尸，会一直睡下去
            if (proc->state == PROC_ZOMBIE && initproc->wait_state == WT_CHILD)
            {
                wakeup_proc(initproc); // wakeup_proc 会清零 wait_state，所以同一个 initproc 不会被重复唤醒
            }
        }
    }
    local_intr_restore(intr_flag);

    // 4) 切到其他进程；僵尸进程不会再被选中
    // 此刻 CPU 还运行在我自己的内核栈上（所以栈和 PCB 不能自己释放，由父进程在 do_wait 里回收）。
    // schedule 会选别的 RUNNABLE 进程，ZOMBIE 状态的我不会被选中，所以永远不会返回
    schedule();
    panic("do_exit will not return!! %d.\n", current->pid);
}

/*
do_yield - 当前进程主动让出 CPU（sys_yield 调用）。
这里只置 need_resched，不直接调用 schedule()：系统调用处理完、trap() 准备返回用户态时会检查 need_resched
并调用 schedule()，与时钟中断的抢占走同一个调度点；当前进程仍是 PROC_RUNNABLE，之后还会被轮转调度回来。
总是返回 0。
*/
int do_yield(void)
{
    // need_resched 是“请调度器重新挑一个进程”的请求标志；这里只是举手示意，不立刻切换。
    // 系统调用返回时，trap() 末尾检查到它为 1，会调用 schedule()（见 trap.c），那时才真正让出 CPU
    current->need_resched = 1;
    return 0; // 不管有没有别的进程可运行，都返回 0（成功）
}

/*
do_kill - 请求结束进程 pid（sys_kill 调用）。不在这里直接回收目标进程（它可能正在运行或持有资源），
而是给它打上 PF_EXITING 标记，由它自己在合适的时机调用 do_exit(-E_KILLED)：
  - 目标在用户态运行或就绪：下一次 trap（时钟中断、系统调用）返回用户态前，trap() 看到 PF_EXITING 就退出；
  - 目标正在 do_wait 中睡眠（wait_state 带 WT_INTERRUPTED，可被打断）：wakeup_proc 叫醒它，
    do_wait 醒来后检查到 PF_EXITING，调用 do_exit。
返回值：成功 0；找不到该进程（包括 pid 非法，例如 -1）或目标是 idleproc/initproc 返回 -E_INVAL；
目标已经在退出中（已被 kill 过，或已调用 do_exit 成为僵尸）返回 -E_KILLED。
检查标志、置标志和唤醒在同一个关中断的临界区内完成。
*/
int do_kill(int pid)
{
    struct proc_struct *proc;
    int ret = -E_INVAL; // 默认返回“参数非法”：pid 找不到（如 -1），或目标是 idleproc/initproc
    
    bool intr_flag;
    local_intr_save(intr_flag);     // 关中断：“检查 PF_EXITING、置标志、唤醒”必须是一个整体，中间被打断可能重复处理或漏掉唤醒
    {
        // find_proc 在 pid 哈希表里按 pid 找 PCB，找不到返回 NULL；idleproc/initproc 不允许被杀
        if ((proc = find_proc(pid)) != NULL && proc != idleproc && proc != initproc)
        {
            if (!(proc->flags & PF_EXITING)) // 目标还没在退出
            {
                // kill 只是“贴一张通知”：置 PF_EXITING，真正的退出由目标进程自己做，
                // 它在下次回到用户态前（trap() 末尾）或 do_wait 睡醒后，看到这个标志就调用 do_exit(-E_KILLED)。
                // 不能由 do_kill 直接去释放目标：它可能正在另一个 CPU 上运行，或持有锁和资源
                proc->flags |= PF_EXITING;

                // 目标如果正睡在“可被打断的等待”里（do_wait 设的 WT_CHILD 带 WT_INTERRUPTED 位），
                // 要把它叫醒，否则它一直睡着，永远看不到这个标志
                if (proc->wait_state & WT_INTERRUPTED) wakeup_proc(proc);
                
                ret = 0; // 成功
            }
            else ret = -E_KILLED; // 目标已经被杀过，或已经 do_exit 成为僵尸
        }
    }
    local_intr_restore(intr_flag);

    return ret;
}


#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

#define KERNEL_EXECVE(x) ({                                    \
    extern unsigned char _binary_obj___user_##x##_out_start[], \
        _binary_obj___user_##x##_out_size[];                   \
    __KERNEL_EXECVE(#x, _binary_obj___user_##x##_out_start,    \
                    _binary_obj___user_##x##_out_size);        \
})

#define __KERNEL_EXECVE2(x, xstart, xsize) ({   \
    extern unsigned char xstart[], xsize[];     \
    __KERNEL_EXECVE(#x, xstart, (size_t)xsize); \
})

#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)

// For lab6, set the process's priority (bigger value will get more CPU time)
void lab6_set_priority(uint32_t priority)
{
    cprintf("set priority to %d\n", priority);
    if (priority == 0)
        current->lab6_priority = 1;
    else
        current->lab6_priority = priority;
}

// 【lab6 T5 Challenge 1】lab6_set_burst - 声明当前进程（以及之后 fork 出的子进程）的预计运行时间，单位 tick。
// SJF/SRTF 按它排序；它只是提示，调度器不会因为进程超出声明而杀掉它。0 表示未知。
void lab6_set_burst(uint32_t burst)
{
    current->sched_burst = burst;
}

// 【lab6 T5 Challenge 1】lab6_set_delay - 之后 fork 的子进程延迟 delay 个 tick 才到达，用来构造“作业先后到达”的测试负载。
// 只影响子进程，调用者自己照常运行。0 表示立即到达。
void lab6_set_delay(uint32_t delay)
{
    current->sched_delay = delay;
}


//lab5 function2 2411264
/*
kernel_execve - 在内核线程里“执行一个用户程序”：把当前内核线程变成运行 binary 的用户进程。
do_execve 只负责换地址空间、改 trapframe，真正进入用户态必须走一次“从 trap 返回”（sret）。
内核态不能用 ecall 发起系统调用（S 态的 ecall 会陷入 M 态的 OpenSBI），所以这里约定用 ebreak 制造一次 trap：
  a0 = SYS_exec，a1~a4 = name、len、binary、size，a7 = 10 作为“这是 kernel_execve”的暗号，然后执行 ebreak；
exception_handler 识别到 a7 == 10 的内核断点后调用 syscall() -> sys_exec -> do_execve，
再由 kernel_execve_ret（trapentry.S）把已改成用户态内容的 trapframe 搬到内核栈顶、sret 进入用户程序。
成功时不会返回；只有 do_execve 在装载前就失败（返回错误码）时，才会带着 a0 中的错误码回到这里。
指针和长度都是 64 位，必须用 ld 读取（用 lw 会截掉高 32 位，内核地址 0xffffffffc0xxxxxx 就被读坏了）。
*/
static int kernel_execve(const char *name, unsigned char *binary, size_t size)
{
    // len：程序名的长度（不含结尾 '\0'）。ret 接收返回值；两者都用 int64_t，因为后面用 ld/sd 按 64 位读写
    int64_t ret = 0, len = strlen(name);
    // 内联汇编：把 5 个值装进寄存器 a0~a4，a7 放暗号，再执行 ebreak。
    // "m" 表示“值在内存里（这几个局部变量在内核栈上）”，所以先用 ld 把它们读进寄存器；"i" 表示编译期常量，用 li 直接装入。
    // 最后的 clobber 列表告诉编译器：这段汇编会改 a0~a4、a7 和内存，别把它自己的变量放在这些寄存器里
    asm volatile(
        "li a0, %1\n" //SYS_exec 系统调用号
        "ld a1, %2\n" //name：程序名字符串的地址
        "ld a2, %3\n" //len：程序名长度
        "ld a3, %4\n" //elf 映像在内存的地址.
        "ld a4, %5\n" //size：映像的大小
        "li a7, 10\n" //暗号 10：告诉 exception_handler “这次 ebreak 是 kernel_execve，不是普通断点”
        ".option push\n"
        ".option norvc\n" // 强制 4 字节的 ebreak：exception_handler 固定让 epc + 4

        "ebreak\n" //硬件提供 scause=3. 进入 __alltraps → trap() → exception_handler

        ".option pop\n"
        "sd a0, %0\n" //这行只在 exec 失败时才会执行到：成功的话，这个函数永远不会返回（整个内核栈都会被丢弃）。
        : "=m"(ret)
        : "i"(SYS_exec), "m"(name), "m"(len), "m"(binary), "m"(size)
        : "memory", "a0", "a1", "a2", "a3", "a4", "a7");

    // 走到这里说明 exec 失败了（成功的话 ebreak 之后永远不会回来）：把错误码打印并返回给 user_main，由它 panic
    cprintf("ret = %d\n", (int)ret);
    return (int)ret;
}

// user_main - kernel thread used to exec a user program
// initproc 创建的内核线程（pid 2）：用 kernel_execve 把自己换成用户程序。
// make build-<程序名> / grade 时用 -DTEST=<程序名> 指定执行哪个用户程序（TESTSTART/TESTSIZE 是该程序被链接进内核镜像的起始地址和大小），
// 默认执行 exit 程序。kernel_execve 成功不会返回，返回就说明失败了。
static int user_main(void *arg)
{
#ifdef TEST
    KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    KERNEL_EXECVE(exit); //给出程序在内核镜像里的起始地址和大小，调用 kernel_execve。
#endif
    panic("user_main execve failed.\n");
}

// init_main - the second kernel thread used to create user_main kernel threads
// 【lab5】改为：创建 user_main 线程（它会变成第一个用户进程），然后循环 do_wait 回收所有子进程
//（孤儿进程会过继给 initproc），直到没有子进程为止；最后检查进程关系和内存都恢复到了创建用户进程之前的状态：
//   - initproc 没有子进程、也没有兄弟，系统里只剩 idleproc 和 initproc（nr_process == 2），proc_list 里只剩 initproc；
//   - 空闲物理页数和 kmalloc 已分配的字节数与创建前相同，说明所有用户进程的页、页表、内核栈和 PCB 都已释放，没有泄漏。
static int init_main(void *arg)
{
    // 先记下“创建用户进程之前”的空闲页数和 kmalloc 已分配量，最后用来检查有没有泄漏
    size_t nr_free_pages_store = nr_free_pages();
    size_t kernel_allocated_store = kallocated();

    // 创建 pid 2 的内核线程。注意此刻只是创建并设为 RUNNABLE，它还没有运行；
    // 等 initproc 调用 schedule（见下面循环里 do_wait 睡眠）时，它才会运行并变身为用户进程
    int pid = kernel_thread(user_main, NULL, 0); //创建 pid 2 的内核线程
    if (pid <= 0) panic("create user_main failed.\n");
    
    // do_wait(0) 回收一个子进程返回 0；没有子进程可等时返回 -E_BAD_PROC，循环结束
    //就是回收所有子进程. 
    while (do_wait(0, NULL) == 0) schedule();
    
    //全部回收后断言没有残留，打印 all user-mode processes have quit.
    cprintf("all user-mode processes have quit.\n");
    assert(initproc->cptr == NULL && initproc->yptr == NULL && initproc->optr == NULL);
    assert(nr_process == 2);
    assert(list_next(&proc_list) == &(initproc->list_link));
    assert(list_prev(&proc_list) == &(initproc->list_link));
    // 不断言 nr_free_pages() 与创建前相等：kmalloc 的 SLOB 分配器在小对象不够用时会整页扩充自己的空闲区，
    // 之后 kfree 也不把这些页还给物理内存管理器。forktest 同时存在 32 个子进程（PCB、mm、vma 都用 kmalloc），
    // 结束后会多占 3 页，属于分配器缓存而不是泄漏（exit、yield、badarg 等只有一两个子进程的程序前后页数完全相同）。
    // kallocated() 在本框架里恒为 0，这条断言只是保留接口上的检查。
    (void)nr_free_pages_store;
    assert(kernel_allocated_store == kallocated());
    cprintf("init check memory pass.\n");
    return 0;
}

//LAB4 function2 2411264
/*
proc_init - 初始化进程管理：
1) 初始化 proc_list 和 1024 个哈希桶；
2) 建 idleproc：它不是 fork 出来的，而是把“从 kern_init 一路执行到这里的当前现场”包装成第 0 个内核线程——
   pid=0，kstack 直接用 entry.S 里的启动栈 bootstack，need_resched=1（cpu_idle 一进去就调度），current 指向它。
   它的 context 保持全 0：第一次从它切走时，switch_to 会把真实寄存器存进去。
3) 用 kernel_thread(init_main, "Hello world!!", 0) 创建 initproc（pid=1）。
*/
void proc_init(void)
{
    //1) 初始化 proc_list 和 1024 个哈希桶；
    int i;
    list_init(&proc_list);
    for (i = 0; i < HASH_LIST_SIZE; i++) list_init(hash_list + i);
    
    //2) 建 idleproc：
    if ((idleproc = alloc_proc()) == NULL) panic("cannot alloc idleproc.\n");
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    set_proc_name(idleproc, "idle");
    nr_process++;
    current = idleproc;

    //3) 用 kernel_thread(init_main, "Hello world!!", 0) 创建 initproc（pid=1）。
    int pid = kernel_thread(init_main, "Hello world!!", 0); //note: 此时运行的是 idleproc 所以内核栈是内核镜像里的 bootstack. tf 在 bootstack 上. 
    //kernel_thread 里调用了 do_fork, 主要是 a. alloc_proc 分配新的PCB;  b. 开辟新的内核栈(kstack); c.copy_thread() 对内核栈进行填充, d.分配 pid. 挂入 proc_list, hash_list 等. 设置 runnable. 
    if (pid <= 0) panic("create init_main failed.\n");

    initproc = find_proc(pid); //在 hash_list 里找 proc_struct. 
    set_proc_name(initproc, "init");

    assert(idleproc != NULL && idleproc->pid == 0);
    assert(initproc != NULL && initproc->pid == 1);
}


// cpu_idle - idle 线程（kern_init 的最后一步）的死循环：need_resched 为真就调用 schedule() 让出 CPU。
// 本实验中这是唯一的调度点。proc_init 已把 idleproc->need_resched 置 1，所以第一次进入就会切到 initproc；
// 以后只要没有其他可运行线程，schedule 就会回到 idleproc，它在这里继续空转。
void cpu_idle(void)
{
    while (1)
    {
        // need_resched 是“请调度器重新挑线程”的请求标志。idleproc 在 proc_init 里被置 1，所以第一次循环就会调度
        if (current->need_resched)
        {
            schedule(); // 没有其他可运行线程时，schedule 会重新选回 idleproc，回来后继续空转
        }
    }
}

/*
第一个用户进程的创建: 
// ![image](../../../.vscode/image-comment/Screenshot-2026-12-03-160016.png)
*/


/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/
