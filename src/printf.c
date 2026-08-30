#include <stdarg.h>
#include <stdint.h>

#include "printf.h"
#include "spinlock.h"
#include "uart.h"

/* Serializes kprintf across harts so concurrent output does not interleave. */
static struct spinlock pr_lock;

void printfinit(void)
{
    initlock(&pr_lock, "pr");
}

static void emit(char c)
{
    if (c == '\n')
        uart_putc('\r');
    uart_putc(c);
}

static void emit_str(const char *s)
{
    if (s == 0)
        s = "(null)";
    for (; *s != '\0'; s++)
        emit(*s);
}

static void emit_uint(uint64_t v, unsigned base, int upper)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char buf[32];
    int i = 0;

    if (v == 0)
        buf[i++] = '0';
    while (v != 0) {
        buf[i++] = digits[v % base];
        v /= base;
    }
    while (i > 0)
        emit(buf[--i]);
}

static void emit_int(int64_t v)
{
    if (v < 0) {
        emit('-');
        emit_uint((uint64_t)(-v), 10, 0);
    } else {
        emit_uint((uint64_t)v, 10, 0);
    }
}

void kprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);

    acquire(&pr_lock);
    for (; *fmt != '\0'; fmt++) {
        if (*fmt != '%') {
            emit(*fmt);
            continue;
        }

        fmt++;
        int is_long = 0;
        if (*fmt == 'l') {
            is_long = 1;
            fmt++;
        }

        switch (*fmt) {
        case 'd':
            emit_int(is_long ? va_arg(ap, int64_t) : va_arg(ap, int));
            break;
        case 'u':
            emit_uint(is_long ? va_arg(ap, uint64_t) : va_arg(ap, unsigned), 10, 0);
            break;
        case 'x':
            emit_uint(is_long ? va_arg(ap, uint64_t) : va_arg(ap, unsigned), 16, 0);
            break;
        case 'p':
            emit_str("0x");
            emit_uint((uint64_t)va_arg(ap, void *), 16, 0);
            break;
        case 'c':
            emit((char)va_arg(ap, int));
            break;
        case 's':
            emit_str(va_arg(ap, const char *));
            break;
        case '%':
            emit('%');
            break;
        case '\0':
            release(&pr_lock);
            va_end(ap);
            return;
        default:
            emit('%');
            emit(*fmt);
            break;
        }
    }

    release(&pr_lock);
    va_end(ap);
}
