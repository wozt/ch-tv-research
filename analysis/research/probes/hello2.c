int printf(const char *, ...);
int open(const char *, int, ...);
int ioctl(int, unsigned long, void *);
int close(int);
int main() {
    int fd = open("/dev/null", 2, 0);
    printf("fd=%d\n", fd);
    ioctl(fd, 0x1234, 0);
    close(fd);
    return 0;
}
