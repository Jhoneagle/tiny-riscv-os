/* First real user program: prove the file syscalls work end-to-end from U-mode.
 * Create a file, write to it, close it, reopen it by name, read it back, and
 * compare. All I/O crosses the user/kernel boundary via ecall. */

#include "fcntl.h"
#include "user.h"

static int slen(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}

static void putstr(const char *s)
{
    write(1, s, slen(s));
}

static int equal(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
}

int main(void)
{
    const char *path = "/hello.txt";
    const char *msg = "persisted through the filesystem\n";
    int mlen = slen(msg);

    int fd = open(path, O_CREATE | O_RDWR);
    if (fd < 0) {
        putstr("fstest: open(create) failed\n");
        return 1;
    }
    int w = write(fd, msg, mlen);
    close(fd);

    fd = open(path, O_RDONLY);
    if (fd < 0) {
        putstr("fstest: reopen failed\n");
        return 1;
    }
    char buf[64];
    int r = read(fd, buf, sizeof(buf));
    close(fd);

    if (w == mlen && r == mlen && equal(buf, msg, mlen))
        putstr("fstest: file round-trip OK\n");
    else
        putstr("fstest: file round-trip FAILED\n");

    return 0;
}
