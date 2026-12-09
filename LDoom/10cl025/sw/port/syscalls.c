/* syscalls.c -- LDoom: the C library's (newlib's) connection to the machine */
/* */
/* Output on descriptors 1 and 2 goes to the text screen and the debug register; files go to */
/* ldoom_files.c; the heap runs from the end of the program up to HEAP_END. */
#include <stdint.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/time.h>
/* the port */
#include "ldoom.h"

/* the console's descriptors */
#define FD_STDIN 0
#define FD_STDOUT 1
#define FD_STDERR 2
/* microseconds per second */
#define US_PER_S 1000000u
/* the heap's alignment */
#define HEAP_ALIGN 15u
/* waiting for the restart */
#define HALT 1u
/* minus one */
#define MINUS_ONE (-1)
/* one */
#define ONE_I 1

/* the end of the program (link.ld) */
extern char _end[];
/* the heap's current end */
static char *g_pc_brk = NULL;
/* the CPU waits here for the restart it asked for */
static volatile uint32_t g_ui32_halt = HALT;

/* the heap grows (malloc) */
void *_sbrk(ptrdiff_t i32_incr)
{
/* local variables */
    char *pc_old;
    void *p_result;

/* start values */
    if (g_pc_brk == NULL)
    {
        g_pc_brk = (char *)(((uintptr_t)_end + HEAP_ALIGN) & ~(uintptr_t)HEAP_ALIGN);
    }
    pc_old = g_pc_brk;
/* the old end is the new block */
    p_result = (void *)MINUS_ONE;
/* within the heap's room */
    if ((uintptr_t)(g_pc_brk + i32_incr) <= HEAP_END)
    {
        g_pc_brk += i32_incr;
        p_result = pc_old;
    }
/* no room */
    else
    {
        errno = ENOMEM;
    }
    return p_result;
}

/* write(): the console or a file */
int _write(int i32_fd, const void *p_buf, size_t ui32_len)
{
/* local variables */
    const char *pc_buf;
    size_t ui32_index;
    int32_t i32_result;

/* start values */
    pc_buf = (const char *)p_buf;
    ui32_index = 0;
    i32_result = (int32_t)ui32_len;
/* the console: the text screen and the debug register */
    if ((i32_fd == FD_STDOUT) || (i32_fd == FD_STDERR))
    {
        for (ui32_index = 0; ui32_index < ui32_len; ui32_index++)
        {
            IO_REG(R_DEBUG) = (uint8_t)pc_buf[ui32_index];
/* both */
            con_putc(pc_buf[ui32_index]);
        }
    }
    else
    {
        i32_result = files_write_fd(i32_fd, (const uint8_t *)p_buf, (uint32_t)ui32_len);
    }
/* bytes written or -1 */
    return (int)i32_result;
}

/* read(): files only */
int _read(int i32_fd, void *p_buf, size_t ui32_len)
{
/* local variables */
    int32_t i32_result;

/* start values */
    i32_result = files_read_fd(i32_fd, (uint8_t *)p_buf, (uint32_t)ui32_len);
    return (int)i32_result;
}

/* open() */
int _open(const char *pc_path, int i32_flags, int i32_mode)
{
/* local variables */
    int32_t i32_result;

/* start values */
    (void)i32_mode;
    i32_result = files_open(pc_path, i32_flags);
    return (int)i32_result;
}

/* close() */
int _close(int i32_fd)
{
/* local variables */
    int32_t i32_result;

/* start values */
    i32_result = files_close(i32_fd);
    return (int)i32_result;
}

/* lseek() */
off_t _lseek(int i32_fd, off_t i32_offset, int i32_whence)
{
/* local variables */
    int32_t i32_result;

/* start values */
    i32_result = files_lseek(i32_fd, (int32_t)i32_offset, i32_whence);
    return (off_t)i32_result;
}

/* fstat(): the console is a character device, a file has its length */
int _fstat(int i32_fd, struct stat *ps_stat)
{
/* local variables */
    int32_t i32_size;
    int32_t i32_result;

/* start values */
    i32_size = 0;
    i32_result = 0;
    ps_stat->st_size = 0;
/* the console: a character device */
    ps_stat->st_mode = S_IFCHR;
/* a file */
    if (i32_fd > FD_STDERR)
    {
        i32_size = files_size(i32_fd);
        if (i32_size < 0)
        {
/* not open */
            errno = EBADF;
            i32_result = MINUS_ONE;
        }
        else
        {
/* a regular file */
            ps_stat->st_mode = S_IFREG;
/* a file of that length */
            ps_stat->st_size = i32_size;
        }
    }
    return (int)i32_result;
}

/* isatty(): the console only */
int _isatty(int i32_fd)
{
/* local variables */
    int32_t i32_result;

/* start values */
    i32_result = ((i32_fd == FD_STDIN) || (i32_fd == FD_STDOUT) || (i32_fd == FD_STDERR)) ? ONE_I : 0;
    return (int)i32_result;
}

/* the time of day: the time since the start */
int _gettimeofday(struct timeval *ps_tv, void *p_tz)
{
/* local variables */
    uint64_t ui64_us;

/* start values */
    ui64_us = time_us();
    (void)p_tz;
    ps_tv->tv_sec = (time_t)(ui64_us / US_PER_S);
/* the microseconds */
    ps_tv->tv_usec = (suseconds_t)(ui64_us % US_PER_S);
    return 0;
}

/* exit(): the program starts again */
void _exit(int i32_code)
{
    (void)i32_code;
    IO_REG(R_CTRL) = CTRL_RESTART;
/* the restart */
    while (g_ui32_halt == HALT)
    {
    }
/* the restart comes first */
    __builtin_unreachable();
}

/* no processes, no signals, no links */
int _kill(int i32_pid, int i32_sig)
{
    (void)i32_pid;
    (void)i32_sig;
/* no signals */
    errno = EINVAL;
    return MINUS_ONE;
}

/* the one process */
int _getpid(void)
{
    return ONE_I;
}

/* files are not deleted from here */
int _unlink(const char *pc_path)
{
    (void)pc_path;
    errno = ENOENT;
/* -1: not deleted */
    return MINUS_ONE;
}

/* no links */
int _link(const char *pc_old, const char *pc_new)
{
    (void)pc_old;
    (void)pc_new;
/* no links */
    errno = EMLINK;
    return MINUS_ONE;
}

/* stat() by name: not offered */
int _stat(const char *pc_path, struct stat *ps_stat)
{
    (void)pc_path;
    (void)ps_stat;
/* no file information by name */
    errno = ENOENT;
    return MINUS_ONE;
}

/* mkdir(): folders are the card's (Doom asks for one only with -cdrom) */
int mkdir(const char *pc_path, mode_t ui32_mode)
{
    (void)pc_path;
    (void)ui32_mode;
/* no folders */
    errno = EACCES;
    return MINUS_ONE;
}
