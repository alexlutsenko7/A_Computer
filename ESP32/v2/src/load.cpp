/* load.cpp -- a file read ahead in chunks while the caller sends the last chunk on */
/* */
/* On the ESP32 the card (VSPI) and the FPGA link (HSPI) are separate SPI ports, both driven by */
/* waiting loops: a task on the other core reads the next chunks from the card (ff_read) while the */
/* loader's task sends the current one over the link. LOAD_BUFS chunk buffers (in PSRAM: */
/* allocations of 256 bytes and more go there) pass between the two through two counting */
/* semaphores, "free" and "full". Only the reader task touches the card meanwhile. */
/* On the PC (host tests) the same calls read one chunk after the other. */
#include <stdlib.h>
#ifdef ARDUINO
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#endif
/* this module's header, the card */
#include "load.h"
#include "fat.h"

/* chunk buffers on their way */
#define LOAD_BUFS 3u
/* the reader task: stack, priority, core (the loader runs on core 1) */
#define READER_STACK 6144u
#define READER_PRIORITY 1u
#define READER_CORE 0
/* a pause of one tick after each chunk (the core's idle task runs: its watchdog) */
#define READER_PAUSE_TICKS 1u
/* yes / no */
#define YES 1
#define NO 0
/* the next buffer */
#define ONE 1u
/* a reader not yet past its first chunk */
#define LEN_START 1

/* the chunk buffers, the bytes in each (or FAT_EIO) */
static uint8_t *g_apui8_buf[LOAD_BUFS];
static int32_t g_ai32_len[LOAD_BUFS];
/* the file, the bytes still to read */
static FFILE *g_ps_file = NULL;
static uint32_t g_ui32_left = 0;
/* the next buffer handed out; one is held by the caller */
static uint32_t g_ui32_out = 0;
static int32_t g_i32_held = NO;
#ifdef ARDUINO
/* free buffers, filled buffers, the reader has ended; stop the reader */
static SemaphoreHandle_t g_s_free = NULL;
static SemaphoreHandle_t g_s_full = NULL;
static SemaphoreHandle_t g_s_ended = NULL;
static volatile int32_t g_i32_stop = NO;
#endif

/* one chunk into buffer ui32_buf: its bytes, 0 at the end, or FAT_EIO */
static int32_t read_chunk(uint32_t ui32_buf)
{
/* local variables */
    uint32_t ui32_len;
    int32_t i32_result;

/* start values: a chunk, fewer at the end */
    ui32_len = (g_ui32_left < LOAD_CHUNK) ? g_ui32_left : LOAD_CHUNK;
    i32_result = 0;
    if (ui32_len != 0)
    {
        i32_result = ff_read(g_ps_file, g_apui8_buf[ui32_buf], ui32_len);
/* a short read is an error too */
        if ((i32_result >= 0) && ((uint32_t)i32_result != ui32_len))
        {
            i32_result = FAT_EIO;
        }
    }
    if (i32_result > 0)
    {
/* less to go */
        g_ui32_left -= (uint32_t)i32_result;
    }
    return i32_result;
}

#ifdef ARDUINO
/* the reader task: chunks into free buffers until all is read, an error, or the stop */
static void reader_task(void *p_arg)
{
/* local variables */
    uint32_t ui32_buf;
    int32_t i32_len;

/* start values */
    (void)p_arg;
    ui32_buf = 0;
    i32_len = LEN_START;
/* a chunk per free buffer; the last one handed on says 0 (the end) or FAT_EIO */
    while ((i32_len > 0) && (g_i32_stop == NO))
    {
        xSemaphoreTake(g_s_free, portMAX_DELAY);
        if (g_i32_stop == NO)
        {
            i32_len = read_chunk(ui32_buf);
            g_ai32_len[ui32_buf] = i32_len;
/* the buffer is full */
            xSemaphoreGive(g_s_full);
            ui32_buf = (ui32_buf + ONE) % LOAD_BUFS;
            vTaskDelay(READER_PAUSE_TICKS);
        }
    }
/* ended */
    xSemaphoreGive(g_s_ended);
    vTaskDelete(NULL);
}
#endif

/* the chunk buffers back */
static void free_bufs(void)
{
/* local variables */
    uint32_t ui32_index;

/* start values */
    ui32_index = 0;
    for (ui32_index = 0; ui32_index < LOAD_BUFS; ui32_index++)
    {
/* each buffer */
        free(g_apui8_buf[ui32_index]);
        g_apui8_buf[ui32_index] = NULL;
    }
}

/* start reading ui32_count bytes of an open file from its read position: FAT_OK, FAT_EIO (no memory) */
int32_t load_begin(FFILE *ps_file, uint32_t ui32_count)
{
/* local variables */
    uint32_t ui32_index;
    int32_t i32_result;

/* start values */
    i32_result = FAT_OK;
    g_ps_file = ps_file;
    g_ui32_left = ui32_count;
/* nothing handed out yet */
    g_ui32_out = 0;
    g_i32_held = NO;
    for (ui32_index = 0; ui32_index < LOAD_BUFS; ui32_index++)
    {
/* the buffers */
        g_apui8_buf[ui32_index] = (uint8_t *)malloc(LOAD_CHUNK);
        g_ai32_len[ui32_index] = 0;
        if (g_apui8_buf[ui32_index] == NULL)
        {
            i32_result = FAT_EIO;
        }
    }
#ifdef ARDUINO
/* the semaphores: every buffer free, none full */
    if (i32_result == FAT_OK)
    {
        g_s_free = xSemaphoreCreateCounting(LOAD_BUFS, LOAD_BUFS);
        g_s_full = xSemaphoreCreateCounting(LOAD_BUFS, 0);
        g_s_ended = xSemaphoreCreateBinary();
        g_i32_stop = NO;
        if ((g_s_free == NULL) || (g_s_full == NULL) || (g_s_ended == NULL) ||
            (xTaskCreatePinnedToCore(reader_task, "reader", READER_STACK, NULL, READER_PRIORITY, NULL, READER_CORE) != pdPASS))
        {
/* no reader: nothing started */
            i32_result = FAT_EIO;
        }
    }
    if (i32_result != FAT_OK)
    {
        if (g_s_free != NULL)
        {
            vSemaphoreDelete(g_s_free);
        }
        if (g_s_full != NULL)
        {
/* the semaphores back */
            vSemaphoreDelete(g_s_full);
        }
        if (g_s_ended != NULL)
        {
            vSemaphoreDelete(g_s_ended);
        }
        g_s_free = NULL;
        g_s_full = NULL;
/* none */
        g_s_ended = NULL;
    }
#endif
    if (i32_result != FAT_OK)
    {
        free_bufs();
    }
    return i32_result;
}

/* the next chunk: its bytes (0 = all read) or FAT_EIO; *ppui8_data valid until the next call */
int32_t load_next(const uint8_t **ppui8_data)
{
/* local variables */
    int32_t i32_result;

/* start values */
    i32_result = FAT_EIO;
    *ppui8_data = NULL;
#ifdef ARDUINO
    if (g_s_full != NULL)
    {
/* the chunk held so far is free again */
        if (g_i32_held == YES)
        {
            xSemaphoreGive(g_s_free);
            g_ui32_out = (g_ui32_out + ONE) % LOAD_BUFS;
        }
        xSemaphoreTake(g_s_full, portMAX_DELAY);
/* the next one, filled by the reader */
        i32_result = g_ai32_len[g_ui32_out];
        *ppui8_data = g_apui8_buf[g_ui32_out];
        g_i32_held = YES;
    }
#else
    if (g_apui8_buf[0] != NULL)
    {
/* one buffer, filled now */
        i32_result = read_chunk(0);
        *ppui8_data = g_apui8_buf[0];
    }
#endif
    return i32_result;
}

/* the end (also after an error or before all is read) */
void load_end(void)
{
#ifdef ARDUINO
    if (g_s_full != NULL)
    {
/* the reader stops (a free buffer wakes it if it waits for one) and ends */
        g_i32_stop = YES;
        xSemaphoreGive(g_s_free);
        xSemaphoreTake(g_s_ended, portMAX_DELAY);
        vSemaphoreDelete(g_s_free);
/* the semaphores back */
        vSemaphoreDelete(g_s_full);
        vSemaphoreDelete(g_s_ended);
        g_s_free = NULL;
        g_s_full = NULL;
        g_s_ended = NULL;
    }
#endif
/* the buffers back */
    free_bufs();
    g_ps_file = NULL;
    g_i32_held = NO;
}
