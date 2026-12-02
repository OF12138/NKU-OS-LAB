#include <defs.h>
#include <stdio.h>
#include <syscall.h>

/* *
 * cputch - writes a single character @c to stdout, and it will
 * increace the value of counter pointed by @cnt.
 * */
static void cputch(int c, int *cnt) 
{
    sys_putc(c); // 系统调用
    (*cnt) ++;
}

/* *
 * vcprintf - format a string and writes it to stdout
 *
 * The return value is the number of characters which would be
 * written to stdout.
 *
 * Call this function if you are already dealing with a va_list.
 * Or you probably want cprintf() instead.
 * */
int vcprintf(const char *fmt, va_list ap) 
{
    int cnt = 0;
    vprintfmt((void*)cputch, &cnt, fmt, ap);// 注意这里复用了 vprintfmt, 但是传入了 cputch 函数指针
    return cnt; 
}

/* *
 * cprintf - formats a string and writes it to stdout
 *
 * The return value is the number of characters which would be
 * written to stdout.
 * */
int cprintf(const char *fmt, ...) 
{
    /*
    在用户程序里使用的 cprintf() 也是在 user/libs/stdio.c 里重新实现的。
    和内核里的打印接口相比，它最大的不同是不能直接访问底层控制台，
    而必须通过 sys_putc() 进入内核完成输出。
    之所以要这样做，是因为用户态没有权限直接调用 sbi_console_putchar()。
    用户程序如果想打印字符，只能先通过系统调用进入内核，再由内核帮它完成控制台输出。
    */
    va_list ap;

    va_start(ap, fmt);
    int cnt = vcprintf(fmt, ap);
    va_end(ap);

    return cnt;
}

/* *
 * cputs- writes the string pointed by @str to stdout and
 * appends a newline character.
 * */
int
cputs(const char *str) {
    int cnt = 0;
    char c;
    while ((c = *str ++) != '\0') {
        cputch(c, &cnt);
    }
    cputch('\n', &cnt);
    return cnt;
}

