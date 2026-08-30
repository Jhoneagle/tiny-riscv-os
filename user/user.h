#ifndef USER_H
#define USER_H

/* User-side syscall wrappers (implemented as ecall stubs in usys.S). */
int open(const char *path, int flags);
int read(int fd, void *buf, int n);
int write(int fd, const void *buf, int n);
int close(int fd);
int exit(int code);

#endif /* USER_H */
