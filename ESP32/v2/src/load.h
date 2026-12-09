/* load.h -- a file read ahead in chunks while the caller sends the last chunk on (load.cpp) */
#ifndef LOAD_H
#define LOAD_H

#include <stdint.h>
#include "fat.h"

/* the largest chunk load_next hands out */
#define LOAD_CHUNK 16384u

/* start reading ui32_count bytes of an open file from its read position: FAT_OK, FAT_EIO (no memory) */
int32_t load_begin(FFILE *ps_file, uint32_t ui32_count);
/* the next chunk: its bytes (0 = all read) or FAT_EIO; *ppui8_data valid until the next call */
int32_t load_next(const uint8_t **ppui8_data);
/* the end (also after an error or before all is read) */
void load_end(void);

#endif
