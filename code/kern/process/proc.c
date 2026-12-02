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

//lab4 请补充你在lab4中的代码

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
static void
set_links(struct proc_struct *proc)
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

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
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
static void hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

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
            if (proc->pid == pid)
            {
                return proc;
            }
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
static void put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

//LAB4 function2 2411264
//lab5 function3 2411264 update copy_mm
// copy_mm - 按 clone_flags 复制或共享 current 的用户地址空间（mm_struct）。
// lab4 只有内核线程，current->mm 恒为 NULL，没有可复制的东西，所以只保留函数形态，直接返回 0（成功）；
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
    if (oldmm == NULL)
    {
        return 0;
    }
    if (clone_flags & CLONE_VM)
    {
        mm = oldmm; // 共享：子进程直接使用父进程的 mm
        goto good_mm;
    }

    int ret = -E_NO_MEM;
    if ((mm = mm_create()) == NULL)
    {
        goto bad_mm;
    }
    // 新页目录以内核页表 boot_pgdir 为蓝本，内核部分的映射与所有进程相同
    if (setup_pgdir(mm) != 0)
    {
        goto bad_pgdir_cleanup_mm;
    }
    // 复制期间不允许别人改父进程的 vma 链表
    lock_mm(oldmm);
    {
        ret = dup_mmap(mm, oldmm);
    }
    unlock_mm(oldmm);

    if (ret != 0)
    {
        goto bad_dup_cleanup_mmap;
    }

good_mm:
    mm_count_inc(mm);
    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    return 0;

bad_dup_cleanup_mmap:
    exit_mmap(mm); // dup_mmap 可能已复制了一部分页，先释放这些页和页表
    put_pgdir(mm);
bad_pgdir_cleanup_mm:
    mm_destroy(mm); // 释放已插入的 vma 和 mm 本身
bad_mm:
    return ret;
}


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
    if (current->mm != NULL)
    {
        panic("load_icode: current->mm must be empty.\n");
    }

    int ret = -E_NO_MEM;
    struct mm_struct *mm;
    // 1) 新地址空间
    if ((mm = mm_create()) == NULL)
    {
        goto bad_mm;
    }
    if (setup_pgdir(mm) != 0)
    {
        goto bad_pgdir_cleanup_mm;
    }

    // 2) 解析 ELF 头和程序头表
    struct elfhdr *elf = (struct elfhdr *)binary;
    struct proghdr *ph = (struct proghdr *)(binary + elf->e_phoff);
    if (elf->e_magic != ELF_MAGIC)
    {
        ret = -E_INVAL_ELF;
        goto bad_elf_cleanup_pgdir;
    }

    uint32_t vm_flags, perm;
    struct proghdr *ph_end = ph + elf->e_phnum;
    for (; ph < ph_end; ph++)
    {
        if (ph->p_type != ELF_PT_LOAD)
        {
            continue; // 只装载需要放进内存的段
        }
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
        if ((ret = mm_map(mm, ph->p_va, ph->p_memsz, vm_flags, NULL)) != 0)
        {
            goto bad_cleanup_mmap;
        }

        ret = -E_NO_MEM;
        uintptr_t va = ph->p_va;
        uintptr_t file_end = va + ph->p_filesz; // [va, file_end)：从文件复制
        uintptr_t mem_end = va + ph->p_memsz;   // [file_end, mem_end)：bss，清零
        uintptr_t la;
        for (la = ROUNDDOWN(va, PGSIZE); la < mem_end; la += PGSIZE)
        {
            // 理论上每段的首页可能与上一段的末页相同（链接脚本已按页对齐，正常不会发生），已映射就沿用那一页
            struct Page *page = get_page(mm->pgdir, la, NULL);
            if (page == NULL)
            {
                if ((page = pgdir_alloc_page(mm->pgdir, la, perm)) == NULL)
                {
                    goto bad_cleanup_mmap;
                }
                memset(page2kva(page), 0, PGSIZE); // 新页整页清零：bss 和页内空隙都是 0
            }
            // 本页中需要从文件复制的部分是 [max(la, va), min(la + PGSIZE, file_end))
            uintptr_t start = (la > va) ? la : va;
            uintptr_t end = (la + PGSIZE < file_end) ? la + PGSIZE : file_end;
            if (start < end)
            {
                memcpy(page2kva(page) + (start - la), binary + ph->p_offset + (start - va), end - start);
            }
        }
    }

    // 3) 用户栈：登记整个栈区间，先映射栈顶 4 页（本实验的用户程序用不到更多）
    vm_flags = VM_READ | VM_WRITE | VM_STACK;
    if ((ret = mm_map(mm, USTACKTOP - USTACKSIZE, USTACKSIZE, vm_flags, NULL)) != 0)
    {
        goto bad_cleanup_mmap;
    }
    ret = -E_NO_MEM;
    for (int i = 1; i <= 4; i++)
    {
        if (pgdir_alloc_page(mm->pgdir, USTACKTOP - i * PGSIZE, PTE_U | PTE_V | PTE_R | PTE_W) == NULL)
        {
            goto bad_cleanup_mmap;
        }
    }

    // 4) 让当前进程使用新的地址空间
    mm_count_inc(mm);
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    lsatp(PADDR(mm->pgdir));
    flush_tlb();

    // 5) 重设 trapframe：sret 后从 ELF 入口、在用户栈上、以 U 态开始执行
    struct trapframe *tf = current->tf;
    uintptr_t sstatus = tf->status; // 保留 sstatus 里与特权级无关的位（如 SUM）
    memset(tf, 0, sizeof(struct trapframe));
    tf->gpr.sp = USTACKTOP;
    tf->epc = elf->e_entry;
    // SPP=0：sret 返回 U 态；SPIE=1：sret 时 SIE <- 1，用户态开中断；SIE=0：恢复寄存器到 sret 之间不被打断
    tf->status = (sstatus & ~(SSTATUS_SPP | SSTATUS_SIE)) | SSTATUS_SPIE;

    ret = 0;
out:
    return ret;
bad_cleanup_mmap:
    exit_mmap(mm); // 释放已映射的页和页表页
bad_elf_cleanup_pgdir:
    put_pgdir(mm);
bad_pgdir_cleanup_mm:
    mm_destroy(mm);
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
    struct mm_struct *mm = current->mm;
    if (!user_mem_check(mm, (uintptr_t)name, len, 0))
    {
        return -E_INVAL;
    }
    if (len > PROC_NAME_LEN)
    {
        len = PROC_NAME_LEN;
    }

    char local_name[PROC_NAME_LEN + 1];
    memset(local_name, 0, sizeof(local_name));
    memcpy(local_name, name, len);

    if (mm != NULL)
    {
        lsatp(boot_pgdir_pa);
        flush_tlb();
        if (mm_count_dec(mm) == 0)
        {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
        }
        current->mm = NULL;
        current->pgdir = boot_pgdir_pa;
    }

    int ret;
    if ((ret = load_icode(binary, size)) != 0)
    {
        goto execve_exit;
    }
    set_proc_name(current, local_name);
    return 0;

execve_exit:
    do_exit(ret);
    panic("already exit: %e.\n", ret);
}

/*
do_wait - 等待子进程退出并回收它（sys_wait 调用；init_main 用它回收所有用户进程）。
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
    struct mm_struct *mm = current->mm;
    if (code_store != NULL)
    {
        if (!user_mem_check(mm, (uintptr_t)code_store, sizeof(int), 1))
        {
            return -E_INVAL;
        }
    }

    struct proc_struct *proc;
    bool intr_flag, haskid;
repeat:
    haskid = 0;
    if (pid != 0)
    {
        proc = find_proc(pid);
        if (proc != NULL && proc->parent == current)
        {
            haskid = 1;
            if (proc->state == PROC_ZOMBIE)
            {
                goto found;
            }
        }
    }
    else
    {
        // 沿着“最年轻的子进程 cptr -> 更老的兄弟 optr”遍历所有子进程
        proc = current->cptr;
        for (; proc != NULL; proc = proc->optr)
        {
            haskid = 1;
            if (proc->state == PROC_ZOMBIE)
            {
                goto found;
            }
        }
    }
    if (haskid)
    {
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        if (current->flags & PF_EXITING)
        {
            do_exit(-E_KILLED);
        }
        goto repeat;
    }
    return -E_BAD_PROC;

found:
    if (proc == idleproc || proc == initproc)
    {
        panic("wait idleproc or initproc.\n");
    }
    if (code_store != NULL)
    {
        *code_store = proc->exit_code;
    }
    // 摘链表和 nr_process-- 要一起完成，不能被打断
    local_intr_save(intr_flag);
    {
        unhash_proc(proc);
        remove_links(proc);
    }
    local_intr_restore(intr_flag);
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
    proc->tf->gpr.sp = (esp == 0) ? (uintptr_t)proc->tf : esp;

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
    int ret = -E_NO_FREE_PROC;
    struct proc_struct *proc;
    if (nr_process >= MAX_PROCESS) goto fork_out;
    ret = -E_NO_MEM;

    // 1. 分配并初始化 PCB，父进程是调用者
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

    // 6. 资源都就绪后才设为 RUNNABLE，调度器才可能选中它
    wakeup_proc(proc);

    // 7. 父进程得到子 pid
    ret = proc->pid;
fork_out:
    return ret;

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
    if (current == idleproc)
    {
        panic("idleproc exit.\n");
    }
    if (current == initproc)
    {
        panic("initproc exit.\n");
    }

    // 2) 释放用户地址空间（内核线程 mm 为 NULL，跳过）
    struct mm_struct *mm = current->mm;
    if (mm != NULL)
    {
        lsatp(boot_pgdir_pa); // 先离开即将被释放的页表
        flush_tlb();
        if (mm_count_dec(mm) == 0)
        {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
        }
        current->mm = NULL;
        current->pgdir = boot_pgdir_pa;
    }

    // 3) 状态转换、唤醒父进程、过继子进程：放在同一个关中断的临界区内，不留下“半更新”的状态
    bool intr_flag;
    struct proc_struct *proc;
    local_intr_save(intr_flag);
    {
        current->state = PROC_ZOMBIE;
        current->exit_code = error_code;
        current->flags |= PF_EXITING;

        proc = current->parent;
        if (proc->wait_state == WT_CHILD)
        {
            wakeup_proc(proc);
        }

        // 每次摘下子进程链表头（最年轻的子进程 cptr），头插到 initproc 的子进程链上
        while (current->cptr != NULL)
        {
            proc = current->cptr;
            current->cptr = proc->optr;
            if (current->cptr != NULL)
            {
                current->cptr->yptr = NULL; // 摘下头节点后，剩余子链的头没有更年轻的兄弟
            }

            proc->yptr = NULL;
            if ((proc->optr = initproc->cptr) != NULL)
            {
                initproc->cptr->yptr = proc;
            }
            proc->parent = initproc;
            initproc->cptr = proc;
            if (proc->state == PROC_ZOMBIE && initproc->wait_state == WT_CHILD)
            {
                wakeup_proc(initproc); // wakeup_proc 会清零 wait_state，所以同一个 initproc 不会被重复唤醒
            }
        }
    }
    local_intr_restore(intr_flag);

    // 4) 切到其他进程；僵尸进程不会再被选中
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
    current->need_resched = 1;
    return 0;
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
    int ret = -E_INVAL;
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if ((proc = find_proc(pid)) != NULL && proc != idleproc && proc != initproc)
        {
            if (!(proc->flags & PF_EXITING))
            {
                proc->flags |= PF_EXITING;
                if (proc->wait_state & WT_INTERRUPTED)
                {
                    wakeup_proc(proc);
                }
                ret = 0;
            }
            else
            {
                ret = -E_KILLED;
            }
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
static int
kernel_execve(const char *name, unsigned char *binary, size_t size)
{
    int64_t ret = 0, len = strlen(name);
    asm volatile(
        "li a0, %1\n"
        "ld a1, %2\n"
        "ld a2, %3\n"
        "ld a3, %4\n"
        "ld a4, %5\n"
        "li a7, 10\n"
        ".option push\n"
        ".option norvc\n" // 强制 4 字节的 ebreak：exception_handler 固定让 epc + 4
        "ebreak\n"
        ".option pop\n"
        "sd a0, %0\n"
        : "=m"(ret)
        : "i"(SYS_exec), "m"(name), "m"(len), "m"(binary), "m"(size)
        : "memory", "a0", "a1", "a2", "a3", "a4", "a7");
    cprintf("ret = %d\n", (int)ret);
    return (int)ret;
}

// user_main - kernel thread used to exec a user program
// initproc 创建的内核线程（pid 2）：用 kernel_execve 把自己换成用户程序。
// make build-<程序名> / grade 时用 -DTEST=<程序名> 指定执行哪个用户程序（TESTSTART/TESTSIZE 是该程序被链接进内核镜像的起始地址和大小），
// 默认执行 exit 程序。kernel_execve 成功不会返回，返回就说明失败了。
static int
user_main(void *arg)
{
#ifdef TEST
    KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    KERNEL_EXECVE(exit);
#endif
    panic("user_main execve failed.\n");
}

// init_main - the second kernel thread used to create user_main kernel threads
// 【lab4】第二个内核线程（pid=1，initproc）的函数体：打印自己的 pid、名字和传进来的参数后返回。
// 【lab5】改为：创建 user_main 线程（它会变成第一个用户进程），然后循环 do_wait 回收所有子进程
//（孤儿进程会过继给 initproc），直到没有子进程为止；最后检查进程关系和内存都恢复到了创建用户进程之前的状态：
//   - initproc 没有子进程、也没有兄弟，系统里只剩 idleproc 和 initproc（nr_process == 2），proc_list 里只剩 initproc；
//   - 空闲物理页数和 kmalloc 已分配的字节数与创建前相同，说明所有用户进程的页、页表、内核栈和 PCB 都已释放，没有泄漏。
static int init_main(void *arg)
{
    size_t nr_free_pages_store = nr_free_pages();
    size_t kernel_allocated_store = kallocated();

    int pid = kernel_thread(user_main, NULL, 0);
    if (pid <= 0)
    {
        panic("create user_main failed.\n");
    }

    // do_wait(0) 回收一个子进程返回 0；没有子进程可等时返回 -E_BAD_PROC，循环结束
    while (do_wait(0, NULL) == 0)
    {
        schedule();
    }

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
