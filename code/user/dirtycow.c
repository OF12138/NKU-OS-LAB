#include <stdio.h>
#include <ulib.h>
#include <cowctl.h>

/*
【T5 Challenge 1】Dirty COW（CVE-2016-5195）模拟。
secret 是 .rodata 中只读的一页，fork 后父子只读共享同一个物理页（相当于 Linux 中只读文件在页缓存里的那一页）。
子进程用 COW_CMD_FORCE_WRITE（相当于写 /proc/self/mem）往自己的 secret 里写一个字节：
正确的结果是只改到子进程自己的私有副本，父进程看到的 secret 不变。
  场景 A：漏洞逻辑，无竞争          → 写进私有副本，父进程不受影响（漏洞需要竞争才会触发）
  场景 B：修复逻辑，注入竞争        → 重新打破 COW，写进新的私有副本，父进程不受影响
  场景 C：漏洞逻辑，注入竞争        → 写进了父子共享的原始只读页，父进程看到的内容被改（Dirty COW 复现）
场景 C 会真的改坏共享页，所以放在最后。
*/

#define PGSIZE 4096
static const char secret[PGSIZE] __attribute__((aligned(PGSIZE))) = "ucore read-only secret";

static char
peek(void)
{
    return *(const volatile char *)secret;
}

// 子进程强制写 secret[0] = 'X'；返回子进程自己看到的 secret[0]（经退出码带回）
static char
child_force_write(uint32_t flags)
{
    int pid, code;
    if ((pid = fork()) == 0) {
        int r = cowctl(COW_CMD_FORCE_WRITE, secret, 'X', flags);
        if (r != 0) {
            exit(-1);
        }
        exit(peek());
    }
    assert(pid > 0 && waitpid(pid, &code) == 0);
    return (char)code;
}

static void
scenario(const char *name, uint32_t flags)
{
    char child_sees = child_force_write(flags);
    char parent_sees = peek();
    cprintf("dirtycow: %-26s child sees '%c', parent sees '%c' -> %s\n", name, child_sees, parent_sees,
            parent_sees == 'u' ? "read-only page intact" : "READ-ONLY PAGE MODIFIED");
}

int
main(void)
{
    struct cow_pte_info info;
    assert(cowctl(COW_CMD_QUERY, secret, (uintptr_t)&info, 0) == 0);
    cprintf("dirtycow: COW=%d, secret = \"%s\" at pa 0x%08lx, flags 0x%03x\n",
            cowctl(COW_CMD_ENABLED, 0, 0, 0), secret, (unsigned long)info.pa, info.flags);

    scenario("A buggy, no race:", COW_FW_BUGGY);
    assert(peek() == 'u');
    scenario("B fixed, race injected:", COW_FW_RACE);
    assert(peek() == 'u');
    scenario("C buggy, race injected:", COW_FW_BUGGY | COW_FW_RACE);
    if (peek() != 'u') {
        cprintf("dirtycow: bug reproduced, secret is now \"%s\"\n", secret);
    }
    cprintf("dirtycow done.\n");
    return 0;
}
