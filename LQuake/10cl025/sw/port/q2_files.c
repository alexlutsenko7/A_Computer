/* q2_files.c -- LQuake: the C library's file calls for Quake II, through the ESP32's mailbox */
/* */
/* Files are in the SD card's folder QUAKE2 (paths as the game gives them, "./" taken off). A file read is */
/* read with MBOX_OP_READ_AT: a large read (DIRECT_MIN and more) exactly as asked, straight into the caller's */
/* memory; a small one through a piece of CACHE bytes kept in a buffer of the open file. Quake II's fread is */
/* lq_fread (q2fix.h): it goes past the C library's 1 KB buffer, so a whole lump is one request. A file */
/* written is collected in memory and written whole at its close (MBOX_OP_WRITE). Delete and the folder's */
/* list (q2_list, for Sys_FindFirst) are requests of their own. Descriptors 0 .. 2 are the console; the */
/* heap (_sbrk) runs from HEAP_START to HEAP_STOP. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/time.h>
#include "lquake.h"

/* the C library's fread for the console's streams (q2fix.h gives every other caller lq_fread) */
#undef fread

/* files open at once, the first descriptor of a file */
#define MAX_FILES 8
#define FD_FIRST 3
/* a read piece; the first size of a write buffer */
#define CACHE 16384u
/* a read of this many bytes or more goes straight into the caller's memory */
#define DIRECT_MIN 4096u
/* file sizes remembered (the same pak is opened for every file in it) */
#define SIZES 16u
/* the low address bits of a word */
#define WORD_MASK 3u
/* a byte's place in a word, bits per byte */
#define BYTE1 1u
#define BYTE2 2u
#define BYTE3 3u
#define BYTE_BITS 8u
/* the console's descriptors (standard output, error) */
#define FD_STDOUT 1
#define FD_STDERR 2
/* the mailbox's words, its path, the file buffer (all through SDRAM_UNCACHED) */
#define BOX ((volatile uint32_t *)(SDRAM_UNCACHED | MBOX_BASE))
#define BOX_NAME ((volatile uint8_t *)(SDRAM_UNCACHED | MBOX_BASE | MBOX_NAME))
#define XFER ((volatile uint8_t *)(SDRAM_UNCACHED | XFER_BASE))
#define XFER32 ((volatile uint32_t *)(SDRAM_UNCACHED | XFER_BASE))
#define WORD_BYTES 4u
/* microseconds in a second */
#define US_PER_S 1000000u
/* yes / no; the C library's failure */
#define YES 1
#define NO 0
#define FAIL (-1)

/* an open file: in use, written, its path, size, position; the read piece; the write buffer */
typedef struct
{
    int32_t i32_used;
    int32_t i32_wr;
    char ac_name[MBOX_NAME_MAX];
    uint32_t ui32_size;
    uint32_t ui32_pos;
    uint8_t *pui8_cache;
    uint32_t ui32_c_off;
    uint32_t ui32_c_len;
    uint8_t *pui8_wbuf;
    uint32_t ui32_wcap;
} qf_t;

/* the open files */
static qf_t g_as_files[MAX_FILES];
/* the remembered file sizes: the names, the sizes, the place for the next one */
static char g_aac_size_name[SIZES][MBOX_NAME_MAX];
static uint32_t g_aui32_size[SIZES];
static uint32_t g_ui32_size_next = 0;
/* the heap's end */
static char *g_pc_brk = (char *)HEAP_START;

/* one request to the ESP32 and its answer: the result; the bytes done and the size (or the word back) */
static int32_t box(uint32_t ui32_op, const char *pc_name, uint32_t ui32_arg, uint32_t ui32_len, uint32_t *pui32_got,
                   uint32_t *pui32_size)
{
/* local variables */
    uint32_t ui32_index;
    int32_t i32_result;

/* start values */
    ui32_index = 0;
    i32_result = MBOX_EIO;
/* the path, NUL padded */
    for (ui32_index = 0; ui32_index < MBOX_NAME_MAX; ui32_index++)
    {
        BOX_NAME[ui32_index] = 0;
    }
    for (ui32_index = 0; (ui32_index < (MBOX_NAME_MAX - 1u)) && (pc_name[ui32_index] != '\0'); ui32_index++)
    {
        BOX_NAME[ui32_index] = (uint8_t)pc_name[ui32_index];
    }
/* the request's words, then the request bit; the ESP32 clears it when it has answered */
    BOX[MBOX_OP / WORD_BYTES] = ui32_op;
    BOX[MBOX_LEN / WORD_BYTES] = ui32_len;
    BOX[MBOX_ARG / WORD_BYTES] = ui32_arg;
    BOX[MBOX_RESULT / WORD_BYTES] = (uint32_t)MBOX_EIO;
    IO_REG(R_MBOX) = MBOX_PENDING;
    while ((IO_REG(R_MBOX) & MBOX_PENDING) != 0u)
    {
    }
/* the answer */
    *pui32_got = BOX[MBOX_LEN / WORD_BYTES];
    *pui32_size = BOX[MBOX_ARG / WORD_BYTES];
    i32_result = (int32_t)BOX[MBOX_RESULT / WORD_BYTES];
    return i32_result;
}

/* the path without leading "./" */
static const char *clean(const char *pc_path)
{
    while ((pc_path[0] == '.') && (pc_path[1] == '/'))
    {
        pc_path += 2;
    }
    return pc_path;
}

/* a file's size: remembered, or asked for (and then remembered); the request's result */
static int32_t size_of(const char *pc_name, uint32_t *pui32_size)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_got;
    int32_t i32_result;

/* start values */
    ui32_index = 0;
    ui32_got = 0;
    i32_result = MBOX_ENOFILE;
    for (ui32_index = 0; (ui32_index < SIZES) && (i32_result != MBOX_OK); ui32_index++)
    {
        if ((g_aac_size_name[ui32_index][0] != '\0') && (strcmp(g_aac_size_name[ui32_index], pc_name) == 0))
        {
/* known */
            *pui32_size = g_aui32_size[ui32_index];
            i32_result = MBOX_OK;
        }
    }
    if (i32_result != MBOX_OK)
    {
/* asked for, and kept when the file is there */
        i32_result = box(MBOX_OP_READ_AT, pc_name, 0, 0, &ui32_got, pui32_size);
        if (i32_result == MBOX_OK)
        {
            strncpy(g_aac_size_name[g_ui32_size_next], pc_name, MBOX_NAME_MAX - 1u);
            g_aui32_size[g_ui32_size_next] = *pui32_size;
            g_ui32_size_next = (g_ui32_size_next + 1u) % SIZES;
        }
    }
    return i32_result;
}

/* a file written or deleted: its size is no longer known */
static void size_forget(const char *pc_name)
{
/* local variables */
    uint32_t ui32_index;

/* start values */
    ui32_index = 0;
    for (ui32_index = 0; ui32_index < SIZES; ui32_index++)
    {
        if (strcmp(g_aac_size_name[ui32_index], pc_name) == 0)
        {
/* forgotten */
            g_aac_size_name[ui32_index][0] = '\0';
        }
    }
}

/* bytes of the file buffer (uncached) into memory: whole words read, one access per four bytes */
static void copy_in(uint8_t *pui8_dst, uint32_t ui32_len)
{
/* local variables */
    uint32_t ui32_words;
    uint32_t ui32_index;
    uint32_t ui32_word;

/* start values */
    ui32_words = ui32_len / WORD_BYTES;
    ui32_index = 0;
    ui32_word = 0;
/* an aligned destination: word for word */
    if (((uintptr_t)pui8_dst & WORD_MASK) == 0u)
    {
        for (ui32_index = 0; ui32_index < ui32_words; ui32_index++)
        {
            ((uint32_t *)pui8_dst)[ui32_index] = XFER32[ui32_index];
        }
    }
/* else each word's four bytes (little endian) */
    else
    {
        for (ui32_index = 0; ui32_index < ui32_words; ui32_index++)
        {
            ui32_word = XFER32[ui32_index];
            pui8_dst[ui32_index * WORD_BYTES] = (uint8_t)ui32_word;
            pui8_dst[(ui32_index * WORD_BYTES) + BYTE1] = (uint8_t)(ui32_word >> BYTE_BITS);
/* the upper half */
            pui8_dst[(ui32_index * WORD_BYTES) + BYTE2] = (uint8_t)(ui32_word >> (BYTE2 * BYTE_BITS));
            pui8_dst[(ui32_index * WORD_BYTES) + BYTE3] = (uint8_t)(ui32_word >> (BYTE3 * BYTE_BITS));
        }
    }
/* the last bytes */
    for (ui32_index = ui32_words * WORD_BYTES; ui32_index < ui32_len; ui32_index++)
    {
        pui8_dst[ui32_index] = XFER[ui32_index];
    }
}

/* a small file of the card whole into a buffer (lq_load.c's list): the bytes, or FAIL */
int32_t file_get(const char *pc_name, char *pc_buf, uint32_t ui32_max)
{
/* local variables */
    uint32_t ui32_got;
    uint32_t ui32_size;
    int32_t i32_result;

/* start values */
    ui32_got = 0;
    ui32_size = 0;
    i32_result = FAIL;
    if (box(MBOX_OP_READ_AT, pc_name, 0, ui32_max, &ui32_got, &ui32_size) == MBOX_OK)
    {
/* the bytes out of the file buffer */
        copy_in((uint8_t *)pc_buf, ui32_got);
        i32_result = (int32_t)ui32_got;
    }
    return i32_result;
}

/* a small file to the card (a new one; an old one of the name goes): 0, or FAIL */
int32_t file_put(const char *pc_name, const char *pc_buf, uint32_t ui32_len)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_got;
    uint32_t ui32_size;
    int32_t i32_result;

/* start values */
    ui32_index = 0;
    ui32_got = 0;
    ui32_size = 0;
    i32_result = FAIL;
/* the bytes into the file buffer, then the request */
    for (ui32_index = 0; ui32_index < ui32_len; ui32_index++)
    {
        XFER[ui32_index] = (uint8_t)pc_buf[ui32_index];
    }
    size_forget(pc_name);
    if (box(MBOX_OP_WRITE, pc_name, 0, ui32_len, &ui32_got, &ui32_size) == MBOX_OK)
    {
        i32_result = 0;
    }
    return i32_result;
}

/* an open file of a descriptor, or NULL */
static qf_t *of(int i_fd)
{
/* local variables */
    qf_t *ps_file;

/* start values */
    ps_file = NULL;
    if ((i_fd >= FD_FIRST) && (i_fd < (FD_FIRST + MAX_FILES)) && (g_as_files[i_fd - FD_FIRST].i32_used != NO))
    {
        ps_file = &g_as_files[i_fd - FD_FIRST];
    }
    return ps_file;
}

/* the heap grows */
void *_sbrk(ptrdiff_t i_incr)
{
/* local variables */
    char *pc_old;

/* start values */
    pc_old = g_pc_brk;
    if ((uintptr_t)(g_pc_brk + i_incr) > HEAP_STOP)
    {
        errno = ENOMEM;
        pc_old = (char *)FAIL;
    }
    else
    {
        g_pc_brk += i_incr;
    }
    return pc_old;
}

/* is there such a file (its size asked for) */
int access(const char *pc_path, int i_mode)
{
/* local variables */
    uint32_t ui32_size;
    int i_result;

/* start values */
    ui32_size = 0;
    (void)i_mode;
    i_result = (size_of(clean(pc_path), &ui32_size) == MBOX_OK) ? 0 : FAIL;
    return i_result;
}

/* open: a read (the file must be there: its size) or a write (collected until the close) */
int _open(const char *pc_path, int i_flags, int i_mode)
{
/* local variables */
    qf_t *ps_file;
    uint32_t ui32_size;
    int i_index;
    int i_fd;

/* start values */
    ps_file = NULL;
    ui32_size = 0;
    i_index = 0;
    i_fd = FAIL;
    (void)i_mode;
/* a free place */
    for (i_index = 0; (i_index < MAX_FILES) && (ps_file == NULL); i_index++)
    {
        if (g_as_files[i_index].i32_used == NO)
        {
            ps_file = &g_as_files[i_index];
            i_fd = FD_FIRST + i_index;
        }
    }
    if (ps_file == NULL)
    {
        errno = EMFILE;
    }
    else
    {
        memset(ps_file, 0, sizeof(*ps_file));
        strncpy(ps_file->ac_name, clean(pc_path), MBOX_NAME_MAX - 1u);
        if ((i_flags & O_ACCMODE) != O_RDONLY)
        {
/* a write: its buffer */
            ps_file->i32_wr = YES;
            ps_file->ui32_wcap = CACHE;
            ps_file->pui8_wbuf = (uint8_t *)malloc(CACHE);
            ps_file->i32_used = YES;
        }
        else if (size_of(ps_file->ac_name, &ui32_size) != MBOX_OK)
        {
/* no such file */
            errno = ENOENT;
            i_fd = FAIL;
        }
        else
        {
/* a read: its size, its piece buffer */
            ps_file->ui32_size = ui32_size;
            ps_file->pui8_cache = (uint8_t *)malloc(CACHE);
            ps_file->i32_used = YES;
        }
    }
    return i_fd;
}

/* read: from the piece in the buffer; outside it a large read straight into the caller's memory, a small */
/* one through a new piece */
int _read(int i_fd, void *p_buf, size_t ui_len)
{
/* local variables */
    qf_t *ps_file;
    uint8_t *pui8_dst;
    uint32_t ui32_done;
    uint32_t ui32_want;
    uint32_t ui32_n;
    uint32_t ui32_got;
    uint32_t ui32_size;
    int32_t i32_go;
    int i_result;

/* start values */
    ps_file = of(i_fd);
    pui8_dst = (uint8_t *)p_buf;
    ui32_done = 0;
/* nothing yet */
    ui32_want = 0;
    ui32_n = 0;
    ui32_got = 0;
    ui32_size = 0;
    i32_go = YES;
    i_result = FAIL;
    if ((ps_file == NULL) || (ps_file->i32_wr != NO))
    {
        errno = EBADF;
        i32_go = NO;
    }
    while ((i32_go != NO) && (ui32_done < ui_len) && (ps_file->ui32_pos < ps_file->ui32_size))
    {
        ui32_want = (uint32_t)ui_len - ui32_done;
        ui32_n = 0;
/* in the piece: as much of it as is wanted */
        if ((ps_file->ui32_pos >= ps_file->ui32_c_off) && (ps_file->ui32_pos < (ps_file->ui32_c_off + ps_file->ui32_c_len)))
        {
            ui32_n = ps_file->ui32_c_off + ps_file->ui32_c_len - ps_file->ui32_pos;
            if (ui32_n > ui32_want)
            {
                ui32_n = ui32_want;
            }
            memcpy(pui8_dst + ui32_done, ps_file->pui8_cache + (ps_file->ui32_pos - ps_file->ui32_c_off), ui32_n);
        }
/* much wanted: exactly that (at most a file buffer full), straight to the caller */
        else if (ui32_want >= DIRECT_MIN)
        {
            if (ui32_want > XFER_MAX)
            {
                ui32_want = XFER_MAX;
            }
            if (box(MBOX_OP_READ_AT, ps_file->ac_name, ps_file->ui32_pos, ui32_want, &ui32_got, &ui32_size) == MBOX_OK)
            {
                copy_in(pui8_dst + ui32_done, ui32_got);
                ui32_n = ui32_got;
/* counted for the loading bar */
                load_bytes(ui32_got);
            }
            if (ui32_n == 0u)
            {
                i32_go = NO;
            }
        }
/* a little wanted: the piece from the position (taken in the next round) */
        else
        {
            ps_file->ui32_c_off = ps_file->ui32_pos;
            ps_file->ui32_c_len = 0;
            if (box(MBOX_OP_READ_AT, ps_file->ac_name, ps_file->ui32_pos, CACHE, &ui32_got, &ui32_size) == MBOX_OK)
            {
                copy_in(ps_file->pui8_cache, ui32_got);
                ps_file->ui32_c_len = ui32_got;
                load_bytes(ui32_got);
            }
            if (ps_file->ui32_c_len == 0u)
            {
/* nothing came: the end */
                i32_go = NO;
            }
        }
/* the bytes taken */
        ui32_done += ui32_n;
        ps_file->ui32_pos += ui32_n;
    }
    if (ps_file != NULL)
    {
        i_result = (int)ui32_done;
    }
    return i_result;
}

/* Quake II's fread (q2fix.h): a file of the card read at the stream's position straight into the caller's */
/* memory (a lump in one request, not 1 KB at a time), then the stream set behind the bytes; the stream's */
/* own buffer stays a true copy of the file and its idea of the descriptor's position is kept */
size_t lq_fread(void *p_buf, size_t ui_size, size_t ui_count, FILE *ps_stream)
{
/* local variables */
    qf_t *ps_file;
    long l_pos;
    uint32_t ui32_keep;
    int i_got;
    size_t ui_result;

/* start values */
    ps_file = of(fileno(ps_stream));
    l_pos = 0;
    ui32_keep = 0;
    i_got = 0;
    ui_result = 0;
    if ((ps_file == NULL) || (ps_file->i32_wr != NO) || (ui_size == 0u))
    {
/* not a file being read: the C library's way */
        ui_result = fread(p_buf, ui_size, ui_count, ps_stream);
    }
    else
    {
        l_pos = ftell(ps_stream);
        ui32_keep = ps_file->ui32_pos;
        ps_file->ui32_pos = (uint32_t)l_pos;
/* the bytes, then the descriptor's position as the stream knows it */
        i_got = _read(fileno(ps_stream), p_buf, ui_size * ui_count);
        if (i_got < 0)
        {
            i_got = 0;
        }
        ps_file->ui32_pos = ui32_keep;
/* the stream behind the bytes read */
        fseek(ps_stream, l_pos + (long)i_got, SEEK_SET);
        ui_result = (size_t)i_got / ui_size;
    }
    return ui_result;
}

/* write: the console's descriptors to the text screen (and the debug register), a file into its buffer */
int _write(int i_fd, const void *p_buf, size_t ui_len)
{
/* local variables */
    qf_t *ps_file;
    uint8_t *pui8_new;
    size_t ui_index;
    int i_result;

/* start values */
    ps_file = NULL;
    pui8_new = NULL;
    ui_index = 0;
    i_result = (int)ui_len;
    if ((i_fd == FD_STDOUT) || (i_fd == FD_STDERR))
    {
        for (ui_index = 0; ui_index < ui_len; ui_index++)
        {
            IO_REG(R_DEBUG) = ((const uint8_t *)p_buf)[ui_index];
            con_putc(((const char *)p_buf)[ui_index]);
        }
    }
    else
    {
        ps_file = of(i_fd);
        if ((ps_file == NULL) || (ps_file->i32_wr == NO) || (ps_file->pui8_wbuf == NULL))
        {
            errno = EBADF;
            i_result = FAIL;
        }
/* the buffer doubled until the bytes fit */
        while ((i_result != FAIL) && ((ps_file->ui32_pos + ui_len) > ps_file->ui32_wcap))
        {
            pui8_new = (uint8_t *)realloc(ps_file->pui8_wbuf, ps_file->ui32_wcap * 2u);
            if (pui8_new == NULL)
            {
                errno = ENOMEM;
                i_result = FAIL;
            }
            else
            {
                ps_file->pui8_wbuf = pui8_new;
                ps_file->ui32_wcap *= 2u;
            }
        }
        if (i_result != FAIL)
        {
/* in, and the size */
            memcpy(ps_file->pui8_wbuf + ps_file->ui32_pos, p_buf, ui_len);
            ps_file->ui32_pos += (uint32_t)ui_len;
            if (ps_file->ui32_pos > ps_file->ui32_size)
            {
                ps_file->ui32_size = ps_file->ui32_pos;
            }
        }
    }
    return i_result;
}

/* the position */
off_t _lseek(int i_fd, off_t i_off, int i_whence)
{
/* local variables */
    qf_t *ps_file;
    int32_t i32_pos;

/* start values */
    ps_file = of(i_fd);
    i32_pos = FAIL;
    if (ps_file != NULL)
    {
/* from the start, from here, from the end */
        if (i_whence == SEEK_SET)
        {
            i32_pos = (int32_t)i_off;
        }
        else if (i_whence == SEEK_CUR)
        {
            i32_pos = (int32_t)ps_file->ui32_pos + (int32_t)i_off;
        }
        else
        {
            i32_pos = (int32_t)ps_file->ui32_size + (int32_t)i_off;
        }
    }
    if (i32_pos < 0)
    {
        i32_pos = FAIL;
    }
    else
    {
        ps_file->ui32_pos = (uint32_t)i32_pos;
    }
    return (off_t)i32_pos;
}

/* close: a written file goes to the card now (whole) */
int _close(int i_fd)
{
/* local variables */
    qf_t *ps_file;
    uint32_t ui32_index;
    uint32_t ui32_got;
    uint32_t ui32_size;
    int i_result;

/* start values */
    ps_file = of(i_fd);
    ui32_index = 0;
    ui32_got = 0;
    ui32_size = 0;
    i_result = FAIL;
    if (ps_file != NULL)
    {
        i_result = 0;
        if ((ps_file->i32_wr != NO) && (ps_file->pui8_wbuf != NULL))
        {
/* the bytes into the file buffer, then the write request (at most XFER_MAX bytes) */
            if (ps_file->ui32_size > XFER_MAX)
            {
                i_result = FAIL;
            }
            else
            {
                for (ui32_index = 0; ui32_index < ps_file->ui32_size; ui32_index++)
                {
                    XFER[ui32_index] = ps_file->pui8_wbuf[ui32_index];
                }
                size_forget(ps_file->ac_name);
                if (box(MBOX_OP_WRITE, ps_file->ac_name, 0, ps_file->ui32_size, &ui32_got, &ui32_size) != MBOX_OK)
                {
                    i_result = FAIL;
                }
            }
        }
/* the buffers back */
        free(ps_file->pui8_cache);
        free(ps_file->pui8_wbuf);
        ps_file->i32_used = NO;
    }
    return i_result;
}

/* a file's size; the console is a character device */
int _fstat(int i_fd, struct stat *ps_st)
{
/* local variables */
    qf_t *ps_file;

/* start values */
    ps_file = of(i_fd);
    memset(ps_st, 0, sizeof(*ps_st));
    ps_st->st_mode = (ps_file != NULL) ? S_IFREG : S_IFCHR;
    if (ps_file != NULL)
    {
        ps_st->st_size = (off_t)ps_file->ui32_size;
    }
    return 0;
}

/* the console's descriptors are terminals */
int _isatty(int i_fd)
{
    return (i_fd < FD_FIRST) ? YES : NO;
}

/* the time since the start */
int _gettimeofday(struct timeval *ps_tv, void *p_tz)
{
/* local variables */
    uint64_t ui64_us;

/* start values */
    ui64_us = time_us();
    (void)p_tz;
    ps_tv->tv_sec = (time_t)(ui64_us / US_PER_S);
    ps_tv->tv_usec = (suseconds_t)(ui64_us % US_PER_S);
    return 0;
}

/* the end: the CPU restarts (the boot ROM copies the program again) */
void _exit(int i_code)
{
    (void)i_code;
    IO_REG(R_CTRL) = CTRL_RESTART;
    for (;;)
    {
    }
}

/* no processes */
int _kill(int i_pid, int i_sig)
{
    (void)i_pid;
    (void)i_sig;
    return FAIL;
}

/* the one process */
int _getpid(void)
{
    return YES;
}

/* delete a file */
int _unlink(const char *pc_path)
{
/* local variables */
    uint32_t ui32_got;
    uint32_t ui32_size;
    int i_result;

/* start values */
    ui32_got = 0;
    ui32_size = 0;
    size_forget(clean(pc_path));
    i_result = (box(MBOX_OP_DELETE, clean(pc_path), 0, 0, &ui32_got, &ui32_size) == MBOX_OK) ? 0 : FAIL;
    return i_result;
}

/* the same, by its other names */
int unlink(const char *pc_path)
{
    return _unlink(pc_path);
}

/* (remove in the C library) */
int remove(const char *pc_path)
{
    return _unlink(pc_path);
}

/* the n-th file of a folder (its name, lower case, into pc_name): 0, or -1 when there is none */
int q2_list(const char *pc_dir, uint32_t ui32_n, char *pc_name, uint32_t ui32_max)
{
/* local variables */
    uint32_t ui32_got;
    uint32_t ui32_size;
    uint32_t ui32_index;
    int i_result;

/* start values */
    ui32_got = 0;
    ui32_size = 0;
    ui32_index = 0;
    i_result = FAIL;
    if (box(MBOX_OP_LIST, clean(pc_dir), ui32_n, 0, &ui32_got, &ui32_size) == MBOX_OK)
    {
/* the name out of the file buffer */
        for (ui32_index = 0; ((ui32_index + 1u) < ui32_max) && (XFER[ui32_index] != 0u); ui32_index++)
        {
            pc_name[ui32_index] = (char)XFER[ui32_index];
        }
        pc_name[ui32_index] = '\0';
        i_result = 0;
    }
    return i_result;
}

/* no links */
int _link(const char *pc_old, const char *pc_new)
{
    (void)pc_old;
    (void)pc_new;
    return FAIL;
}

/* no stat by name */
int _stat(const char *pc_path, struct stat *ps_st)
{
    (void)pc_path;
    (void)ps_st;
    return FAIL;
}

/* folders cannot be made (the card set has them) */
int mkdir(const char *pc_path, mode_t ui_mode)
{
    (void)pc_path;
    (void)ui_mode;
    return 0;
}
