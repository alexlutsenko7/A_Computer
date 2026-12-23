/* amiga.cpp -- LAmiga (Amiga 1200, the Minimig-AGA core in LAmiga/10cl025): the ESP32 does for the core */
/* what the MiST's ARM controller does, over the core's SPI ports (amiga_spi, rtl/am_spi.v): */
/* */
/* userio (chip select AMIGA_SEL_USERIO; the first byte of a transfer is a command): */
/*   08 r          reset control: r = [2] CPU held, [1] CPU reset, [0] chipset reset */
/*   04 c          chipset: [4] AGA, [3] ECS, [2] A1000, [1] NTSC, [0] turbo */
/*   14 c          CPU: [3] fast Kickstart, [2] cache, [1:0] 0 = 68000, 1 = 68010, 3 = 68020 */
/*   24 m          memory: [6] HRTmon, [5:4] fast (0 none .. 3 = 24 MB), [3:2] slow, [1:0] chip (3 = 2 MB) */
/*   34 v          video (filters, scan lines: 0), 44 f  floppy: [3:2] drives - 1, [0] fast */
/*   54 h          hard disk, 64 j  joysticks (0) */
/*   1C a0 a1 a2 a3, d...   memory write from address a (low byte first), data as 16-bit words, high */
/*                 byte first (the Kickstart; the CPU is held meanwhile) */
/*   88 -> b m n x the core's version */
/* The settings are taken by the core while its reset is on. */
/* */
/* Paula (chip select AMIGA_SEL_PAULA; 16-bit words): every transfer starts with three status words: */
/*   word 0 = {drive[1:0], drives[1:0], IDE data, IDE command, track write, track read, track[7:0]}, */
/*   word 1 = the disk sync word, word 2 = DMA length (read) or {write DMA on, fifo fill} (write); */
/*   the word received first is a command: 0 = floppy (and only a floppy transfer starts the Amiga's */
/*   disk DMA, so the status is read often), 0x10mm = disks present / writable. */
/*   From word 3 on, a read sends track data into Paula's FIFO, a write takes it out. */
/* A floppy track is sent as the Amiga's own format: 11 sectors of 1088 bytes (MFM, the clock bits */
/* worked out here) and a gap, sector after sector as long as the disk DMA asks; a written track is */
/* collected, its sectors found by their sync words, decoded and written into the ADF file. */
/* An answer to a byte comes back in the same transfer, so the status is read in a transfer of its */
/* own and the data follow in the next one (a DMA that ended between the two ignores them). */
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include "hw.h"
#include "amiga.h"
#include "fat.h"
#include "util.h"

/* flags */
#define YES 1
/* bytes of a sector and of the status part of a Paula transfer */
#define SECTOR_BYTES 512u
#define STATUS_BYTES 6u
/* Paula's status byte 0: track read, track write, the drive in its top bits */
#define ST_RDTRK 0x01u
#define ST_WRTRK 0x02u
/* the hard disk's controller (Gayle) has a command for us / a sector the CPU wrote */
#define ST_IDECMD 0x04u
#define ST_IDEDAT 0x08u
#define ST_DRIVE_SHIFT 6
#define ST_DRIVE_MASK 0x03u
/* places in the status: track, sync high / low, word 2 high / low */
#define ST_TRACK 1
#define ST_SYNC_HI 2
#define ST_SYNC_LO 3
#define ST_W2_HI 4
#define ST_W2_LO 5
/* word 2 while writing: the write DMA runs, the fifo's fill (12 bits) */
#define W2_DMA 0x8000u
#define W2_FILL_MASK 0x0FFFu
/* the disk status command word's first byte; bit of drive n: present, writable at n + 4 */
#define CMD_DISKS 0x10u
#define DISK_WP_SHIFT 4
/* floppy format: sectors per track, bytes of a sector's MFM, of the track (with the gap) */
#define SECTORS 11u
#define MFM_SECTOR 1088u
#define MFM_TRACK 12668u
/* tracks of an ADF: at most (84 cylinders, 2 sides) */
#define TRACKS_MAX 168u
/* bytes of a track in the file */
#define TRACK_FILE_BYTES (SECTORS * SECTOR_BYTES)
/* the AmigaDOS sync word, and the sync words some copy protections set that the drive cannot */
/* reproduce (as the MiST firmware: Wiz'n'Liz, North & South) */
#define SYNC_DOS 0x4489u
#define SYNC_BAD1 0x8914u
#define SYNC_BAD2 0xA144u
/* MFM: the data bits of a byte (odd / even halves), a byte of zero data bits with clocks */
#define MFM_DATA 0x55u
#define MFM_ZERO 0xAAu
/* the sector header: format byte; bytes of the preamble, info, label, checksum (each half) */
#define FMT_DOS 0xFFu
#define PRE_BYTES 4u
#define INFO_BYTES 4u
#define LABEL_BYTES 16u
#define SUM_BYTES 4u
/* what follows the sync words of a sector in a written track */
#define AFTER_SYNC 1080u
/* places in it */
#define WS_INFO_ODD 0u
#define WS_INFO_EVEN 4u
#define WS_DATA_ODD 56u
#define WS_DATA_EVEN 568u
#define WS_DSUM_EVEN 52u
/* the checksums' places, what they cover (the MFM bytes after the sync), the bits counted */
#define WS_HSUM_ODD 40u
#define WS_HSUM_EVEN 44u
#define WS_DSUM_ODD 48u
#define WS_HEADER_LEN 40u
#define WS_DATA_LEN 1024u
#define MFM_MASK32 0x55555555u
/* the bytes of a big-endian long */
#define LB_0 0
#define LB_1 1
#define LB_2 2
#define LB_3 3
/* info longword bytes: format, track, sector */
#define INFO_TRACK 1
#define INFO_SECTOR 2
/* the written track buffer */
#define WBUF_BYTES 16384u
/* largest piece of a written track read in one transfer (words) */
#define WR_PIECE_WORDS 1800u
/* bytes per word, bits per byte */
#define WORD_BYTES 2u
#define BYTE_BITS 8
/* userio commands */
#define OSD_RST 0x08u
#define OSD_CHIP 0x04u
#define OSD_CPU 0x14u
#define OSD_MEM 0x24u
#define OSD_VID 0x34u
#define OSD_FLP 0x44u
#define OSD_HDD 0x54u
#define OSD_JOY 0x64u
#define OSD_WR 0x1Cu
#define OSD_VERSION 0x88u
/* reset control bits */
#define RST_USR 0x01u
#define RST_CPU 0x02u
#define RST_HLT 0x04u
/* after a reset the core holds its own system reset for 4 frames (minimig_syscontrol.v), and with it the */
/* FIFO of the memory writes (userio_osd.v): writes in that time are lost. Wait this long first (ms) */
#define RESET_WAIT_MS 250u
/* Paula forgets the disks at every reset of the Amiga (also the Kickstart's own and the keyboard's, which the */
/* ESP32 does not see): they are told again this often (ms) */
#define DISKS_EVERY_MS 1000u
/* the settings: AGA PAL; 68020 (CPU type 3: the core's 68020 is "68010 + 68020", bit 0 gives it the 68010's */
/* exception frames with their format word; type 2 has 68000 frames, which the Kickstart's Supervisor() code cannot */
/* return through); bit 2 = turbo chip RAM (minimig.v turbochipram: the CPU reaches chip RAM without waiting for */
/* the chipset's 16-bit slots, as a real A1200's 68020 with its 32-bit chip bus; without it demos timed for the */
/* A1200 overrun the frame, e.g. the AGA Point of Sale demo's star field); 2 MB chip RAM + 24 MB fast RAM */
/* (setting 0x33; "amiga mem 3" = chip RAM only); two drives, normal speed */
#define CFG_CHIP 0x10u
#define CFG_CPU 0x07u
#define CFG_MEM 0x33u
#define CFG_FLP 0x04u
/* floppy writes into the ADF files: on (tested on the board, 2026-12-23); "amiga fwrite off" protects every disk */
#define CFG_FWRITE true
/* the Kickstart's places in the Amiga's memory, the vector table */
#define KICK_F8 0x00F80000u
#define KICK_FC 0x00FC0000u
#define KICK_E0 0x00E00000u
#define VECTORS 0x00000000u
#define VECTOR_BYTES 1024u
/* Kickstart sizes: 256 KB, 512 KB, 1 MB; an Amiga Forever ROM has an 11-byte header */
#define KICK_256K 0x40000u
#define KICK_512K 0x80000u
#define KICK_1M 0x100000u
#define AF_HEADER 11u
/* the largest ROM.KEY taken */
#define KEY_MAX 4096u
/* tries of a memory write when the link dropped a byte (a piece is sent again whole: it has its address) */
#define MEM_TRIES 4
/* bytes of a memory write's piece, and of its command (command + 4 address bytes) */
#define MEM_PIECE 2048u
#define MEM_CMD 5u
/* shift of the address bytes */
#define SHIFT_8 8
#define SHIFT_16 16
#define SHIFT_24 24
/* a memory write's address byte places */
#define MA_0 1
#define MA_1 2
#define MA_2 3
#define MA_3 4
/* the version answer's bytes (after the command) */
#define VER_BYTES 5u
/* console line */
#define LINE_BUF 200
/* console requests */
#define CON_STATUS 1
#define CON_RESET 2
#define CON_TEST 3
#define CON_WATCH 4
#define CON_DBG 5
#define CON_MEM 6
#define CON_TEST2 7
#define CON_INSERT 8
#define CON_CPU 9
#define CON_KICK 10
#define CON_HDF 12
#define CON_MKHDF 13
#define CON_EJECT 16
#define CON_MKADF 17
#define CON_CHIP 18
#define CON_CLEAR 19
/* chip RAM: its start, its size (2 MB) */
#define CHIP_START 0x00000000u
#define CHIP_BYTES 0x00200000u
/* "kick" before the file name */
#define KICK_ARG 4
/* "cpu" before its argument */
#define CPU_ARG 3
/* "ins" before the file name */
#define INS_ARG 3
/* the checksum test program's length (bytes, even) */
#define TEST2_BYTES 108u
/* "mem" before its argument */
#define MEM_ARG 3
/* "chip" before its argument */
#define CHIP_ARG 4
/* hexadecimal digits: value of 'A', base */
#define HEX_A 10u
#define HEX_BASE 16u
/* "amiga dbg": debug words 1..5 (rtl/LAmiga.v, machine word bits [7:4]), the address sampled this often */
#define DBG_FIRST 1u
#define DBG_LAST 15u
/* the instruction fetch address word */
#define DBG_FETCH 6u
#define DBG_SHIFT 4
#define DBG_ADDR_SAMPLES 8
/* "amiga watch": samples of the power LED and the time between them */
#define WATCH_N 40
#define WATCH_MS 100u
/* the test program's length (bytes, even) */
#define TEST_BYTES 64u
/* MSTAT (rtl/LAmiga.v): [31] power LED, [30:24] frames, [23:0] the last mouse frame */
#define MS_LED 0x80000000u
#define MS_FRAMES_SHIFT 24
#define MS_FRAMES_MASK 0x7Fu
#define MS_MOUSE_MASK 0x00FFFFFFu
/* longword helpers */
#define LONG_BYTES 4u

/* ---- the hard disk (Gayle IDE, master drive; the MiST firmware's protocol on Paula's SPI port) ---- */
/* transfers: command byte, a byte, two status words, then the data */
#define IDE_REGS_RD 0x80u
#define IDE_REGS_WR 0x90u
#define IDE_DATA_WR 0xA0u
#define IDE_DATA_RD 0xB0u
#define IDE_STATUS_WR 0xF0u
/* the status written to Gayle: command done, interrupt, data for the CPU, data from the CPU, error */
#define IDS_END 0x80u
#define IDS_IRQ 0x10u
#define IDS_RDY 0x08u
#define IDS_REQ 0x04u
#define IDS_ERR 0x01u
/* the task file: data, error, sector count, sector, cylinder low / high, device / head, command */
#define TF_N 8
#define TF_ERR 1
#define TF_COUNT 2
#define TF_SECTOR 3
#define TF_CYL_LO 4
#define TF_CYL_HI 5
#define TF_DH 6
#define TF_CMD 7
/* device / head: the slave drive, LBA addressing, the head, the bits kept in answers */
#define DH_SLAVE 0x10u
#define DH_LBA 0x40u
#define DH_HEAD 0x0Fu
#define DH_KEEP 0xF0u
/* ATA commands (RECALIBRATE is a group of 16) */
#define ATA_NOP 0x00u
#define ATA_RESET 0x08u
#define ATA_RECAL 0x10u
#define ATA_GROUP 0xF0u
#define ATA_READ 0x20u
#define ATA_READ1 0x21u
#define ATA_WRITE 0x30u
#define ATA_WRITE1 0x31u
#define ATA_VERIFY 0x40u
#define ATA_VERIFY1 0x41u
#define ATA_DIAG 0x90u
#define ATA_INIT 0x91u
#define ATA_READ_MULTI 0xC4u
#define ATA_WRITE_MULTI 0xC5u
#define ATA_SET_MULTI 0xC6u
#define ATA_IDENTIFY 0xECu
/* the error register: command aborted; diagnostic passed */
#define ATA_ABORT 0x04u
#define DIAG_OK 0x01u
/* READ / WRITE MULTIPLE: sectors per block at most; a sector count of 0 means 256 */
#define MULTI_MAX 16u
#define COUNT_ZERO 256u
/* LBA in the task file: bits 27:24 in the head, 23:8 the cylinder, 7:0 the sector */
#define LBA_HEAD_SHIFT 24
#define LBA_CYL_SHIFT 8
#define LBA_SECTOR_MASK 0xFFu
#define CYL_MASK 0xFFFFu
/* IDENTIFY DEVICE: its words and values */
#define ID_WORDS 256u
#define ID_GENERAL 0
#define ID_CYLS 1
#define ID_HEADS 3
#define ID_SPT 6
#define ID_SERIAL 10
#define ID_FW 23
#define ID_MODEL 27
#define ID_MULTI 47
#define ID_CAPS 49
#define ID_VALID 53
#define ID_CUR_CYLS 54
#define ID_CUR_HEADS 55
#define ID_CUR_SPT 56
#define ID_CUR_CAP 57
#define ID_LBA_CAP 60
#define ID_FIXED 0x0040u
#define ID_MULTI_VAL 0x8010u
#define ID_LBA_OK 0x0200u
#define ID_VALID_VAL 0x0001u
#define WORD_MASK 0xFFFFu
/* waiting for the CPU to empty / fill Gayle's buffer: at most */
#define IDE_WAIT_MS 3000u
/* the hard disk setting: Gayle on, the master drive there */
#define HDD_GAYLE 0x01u
#define HDD_MASTER 0x02u
/* the geometry WinUAE gives a hard disk image (the MiST firmware's rule) */
#define GEO_SPT_N 3
#define GEO_SPT_A 63u
#define GEO_SPT_B 127u
#define GEO_SPT_C 255u
#define GEO_HEAD_MIN 4u
#define GEO_HEAD_MAX 16u
#define GEO_HEAD_WIDE 5u
#define GEO_SMALL 1048576u
#define GEO_CYL_SMALL 1023u
#define GEO_CYL_A 16383u
#define GEO_CYL_B 32767u
#define GEO_CYL_MAX 65535u
/* "amiga mkhdf [MB]": a new empty image AMIGA/HARDDISK.HDF; zeros at its start (the partition table's place) */
#define MKHDF_NAME11 "HARDDISKHDF"
#define MKHDF_ZERO_BYTES 65536u
#define MB_BYTES 0x100000u
#define MKHDF_MB_MIN 16u
#define MKHDF_MB_MAX 4000u
#define MKHDF_MB_DEFAULT 512u
#define HDF_ARG 3
/* the hard disk images' extension */
#define HDF_EXT "HDF"
#define MKHDF_ARG 5
/* "amiga mkadf": a blank (unformatted, all zeros) floppy image AMIGA/BLANK.ADF of 80 cylinders x 2 sides */
#define MKADF_NAME11 "BLANK   ADF"
#define MKADF_TRACKS 160u
#define DEC_BASE 10u
/* the partition table (RDB) in sector 0, as the Amiga is shown it (the MiST firmware's rule): its flags 0x12 */
/* (last LUN, disk ID valid), its checksum (the block's longs sum to 0) changed by as much */
#define RDB_ID_0 'R'
#define RDB_ID_1 'D'
#define RDB_ID_2 'S'
#define RDB_ID_3 'K'
#define RDB_SUM_OFF 8u
#define RDB_FLAGS_OFF 20u
#define RDB_FLAGS_SHOWN 0x12u
/* the last ATA commands kept for the console: {command, count, device / head, sector} and the cylinder */
#define HD_LOG_N 8u
/* IDENTIFY texts: serial number, firmware, model (characters) */
#define SERIAL_TEXT_LEN 20u
#define FW_TEXT_LEN 8u
#define MODEL_TEXT_LEN 40u
#define MASK_DATA32 0x55555555u

/* one floppy drive */
typedef struct
{
/* an image is in it, it may be written */
    bool b_in;
    bool b_wp;
/* its tracks */
    uint32_t ui32_tracks;
/* the track sent last and its next sector */
    int32_t i32_track_prev;
    uint32_t ui32_next_sector;
/* the file */
    FFILE s_file;
    char ac_name[NAME_BUF_LEN];
} drive_t;

/* the hard disk */
typedef struct
{
/* an image is attached, it may not be written */
    bool b_in;
    bool b_wp;
/* its geometry (cylinders, heads, sectors per track) and its sectors in it */
    uint32_t ui32_cyls;
    uint32_t ui32_heads;
    uint32_t ui32_spt;
    uint32_t ui32_total;
/* READ / WRITE MULTIPLE: sectors per block */
    uint32_t ui32_multi;
/* the file */
    FFILE s_file;
    char ac_name[NAME_BUF_LEN];
} hdisk_t;

/* a search in a folder */
typedef struct
{
/* looking for: an 8.3 name (NULL: the first file with the extension), a folder */
    const char *pc_name11;
    const char *pc_ext;
    int32_t i32_dir;
/* found */
    int32_t i32_found;
    uint32_t ui32_clus;
    uint32_t ui32_size;
} afind_t;

/* sectors per track tried for a hard disk image's geometry, in this order */
static const uint32_t g_aui32_geo_spt[GEO_SPT_N] = { GEO_SPT_A, GEO_SPT_B, GEO_SPT_C };
/* the drives */
static drive_t g_as_drive[AMIGA_DRIVES];
/* the hard disk; its sector buffer; sectors read and written (console) */
static hdisk_t g_s_hd;
static uint8_t g_aui8_hd_sec[SECTOR_BYTES];
static uint32_t g_ui32_hd_reads;
static uint32_t g_ui32_hd_writes;
/* the last ATA commands (console): task file registers 7, 2, 6, 3 as one word, the cylinder; the next place */
static uint32_t g_aui32_hd_log[HD_LOG_N];
static uint32_t g_aui32_hd_log_cyl[HD_LOG_N];
static uint32_t g_ui32_hd_log_i;
/* the hard disk image to use (long name in the folder AMIGA; empty = the first .HDF) */
static char g_ac_hdf_name[NAME_BUF_LEN];
/* "amiga mkhdf MB": the size asked for; the new file being written */
static volatile uint32_t g_ui32_con_mb;
static FWFILE g_s_fw_hdf;
/* transfer buffers (PSRAM), the written track */
static uint8_t *g_pui8_tx;
static uint8_t *g_pui8_rx;
static uint8_t *g_pui8_wbuf;
/* the written track: bytes collected, its drive and track */
static uint32_t g_ui32_wlen;
static int32_t g_i32_wdrive;
static int32_t g_i32_wtrack;
static bool g_b_writing;
/* the folder AMIGA; a Kickstart is loaded */
static uint32_t g_ui32_folder;
static bool g_b_kick;
/* sectors sent and written, for the console */
static uint32_t g_ui32_sent;
static uint32_t g_ui32_written;
/* written sectors refused (a checksum wrong) */
static uint32_t g_ui32_wbad;
/* floppy writes into the ADF files (CFG_FWRITE, "amiga fwrite on|off"); while off the Amiga sees every disk */
/* write-protected; a read-only file stays write-protected either way */
static volatile bool g_b_fwrite = CFG_FWRITE;
/* the console's request for the loader's task (the link is the loader task's): 0 none */
static volatile int32_t g_i32_con_req;
/* when the disks were told to Paula last (TIMER) */
static uint32_t g_ui32_disks_time;
/* for the console: Paula's last status (6 bytes as one word pair), the last track served and its drive */
static uint32_t g_ui32_last_st;
static uint32_t g_ui32_last_st2;
static int32_t g_i32_last_track = -YES;
/* "amiga mem HH": the memory setting asked for; the memory setting used at the next start */
static volatile uint32_t g_ui32_con_mem;
static uint32_t g_ui32_cfg_mem = CFG_MEM;
/* "amiga cpu HH": the CPU setting asked for; the CPU setting used */
static volatile uint32_t g_ui32_con_cpu;
static uint32_t g_ui32_cfg_cpu = CFG_CPU;
/* "amiga chip HH": the chipset setting asked for; the chipset setting used */
static volatile uint32_t g_ui32_con_chip;
static uint32_t g_ui32_cfg_chip = CFG_CHIP;
/* "amiga ins NAME": the file asked for (in the folder AMIGA) */
static char g_ac_con_name[NAME_BUF_LEN];
/* "amiga kick NAME": the Kickstart file to use (long name in the folder AMIGA; empty = KICK.ROM / the first .ROM) */
static char g_ac_kick_name[NAME_BUF_LEN];

/* the console's request (below) */
static void console_do(int32_t i32_req);

/* "amiga sum": a 68000 program at F80000 that checksums the Kickstart from F80080 to its end (the program */
/* itself is not in the sum) and compares it with the value the PC computed for kick.a1200.46.143 (3.1.4): */
/* the power LED on and steady = the CPU reads every word right, blinking = it does not */
static const uint8_t g_aui8_sum_rom[TEST2_BYTES] = {
    0x11, 0x14, 0x4E, 0xF9, 0x00, 0xF8, 0x00, 0x08, 0x13, 0xFC, 0x00, 0x03, 0x00, 0xBF, 0xE2, 0x01,
    0x13, 0xFC, 0x00, 0x03, 0x00, 0xBF, 0xE0, 0x01, 0x41, 0xF9, 0x00, 0xF8, 0x00, 0x80, 0x20, 0x3C,
    0x00, 0x01, 0xFF, 0xE0, 0x72, 0x00, 0xD2, 0x98, 0x64, 0x02, 0x52, 0x81, 0x53, 0x80, 0x66, 0xF6,
    0x0C, 0x81, 0x42, 0x59, 0x2E, 0x24, 0x66, 0x00, 0x00, 0x0C, 0x13, 0xFC, 0x00, 0x01, 0x00, 0xBF,
    0xE0, 0x01, 0x60, 0xFE, 0x13, 0xFC, 0x00, 0x03, 0x00, 0xBF, 0xE0, 0x01, 0x22, 0x3C, 0x00, 0x01,
    0x00, 0x00, 0x53, 0x81, 0x66, 0xFC, 0x13, 0xFC, 0x00, 0x01, 0x00, 0xBF, 0xE0, 0x01, 0x22, 0x3C,
    0x00, 0x01, 0x00, 0x00, 0x53, 0x81, 0x66, 0xFC, 0x60, 0xDA, 0x4E, 0x71 };

/* "amiga test": a 68000 program in place of the Kickstart (no Kickstart is needed to try the machine): */
/* it blinks the power LED (CIA-A port A bit 1) several times a second, which MSTAT shows; reset vectors, */
/* then: move.b #3,$BFE201 / loop: move.b #3,$BFE001 / delay / move.b #1,$BFE001 / delay / bra loop */
static const uint8_t g_aui8_test_rom[TEST_BYTES] = {
    0x11, 0x14, 0x4E, 0xF9, 0x00, 0xF8, 0x00, 0x08, 0x13, 0xFC, 0x00, 0x03, 0x00, 0xBF, 0xE2, 0x01,
    0x13, 0xFC, 0x00, 0x03, 0x00, 0xBF, 0xE0, 0x01, 0x22, 0x3C, 0x00, 0x01, 0x00, 0x00, 0x53, 0x81,
    0x66, 0xFC, 0x13, 0xFC, 0x00, 0x01, 0x00, 0xBF, 0xE0, 0x01, 0x22, 0x3C, 0x00, 0x01, 0x00, 0x00,
    0x53, 0x81, 0x66, 0xFC, 0x60, 0xDA, 0x4E, 0x71, 0x4E, 0x71, 0x4E, 0x71, 0x4E, 0x71, 0x4E, 0x71 };

/* the buffers, at the first use */
static int32_t buffers(void)
{
/* local variables */
    int32_t i32_result;

/* start values */
    i32_result = AMIGA_OK;
    if (g_pui8_tx == NULL)
    {
        g_pui8_tx = (uint8_t *)malloc(AMIGA_SPI_MAX);
        g_pui8_rx = (uint8_t *)malloc(AMIGA_SPI_MAX);
        g_pui8_wbuf = (uint8_t *)malloc(WBUF_BYTES);
    }
/* all three or none */
    if ((g_pui8_tx == NULL) || (g_pui8_rx == NULL) || (g_pui8_wbuf == NULL))
    {
        i32_result = AMIGA_EMEM;
    }
    return i32_result;
}

/* one userio command with one data byte */
static void osd_cmd8(uint8_t ui8_cmd, uint8_t ui8_data)
{
/* local variables */
    uint8_t aui8_tx[WORD_BYTES];

/* the command, the byte */
    aui8_tx[0] = ui8_cmd;
    aui8_tx[YES] = ui8_data;
    (void)amiga_spi(AMIGA_SEL_USERIO, aui8_tx, NULL, WORD_BYTES);
}

/* wait (the loader's clock) */
static void wait_ms(uint32_t ui32_ms)
{
/* local variables */
    uint32_t ui32_start;

/* start values */
    ui32_start = TIMER;
    while ((TIMER - ui32_start) < (ui32_ms * CLK_PER_MS))
    {
/* a register read over the link lets the other tasks run */
        (void)(uint32_t)KEYS;
    }
}

/* the CPU held and the chipset reset; returns when the core takes memory writes again */
static void hold_cpu(void)
{
    osd_cmd8(OSD_RST, RST_USR | RST_CPU | RST_HLT);
    osd_cmd8(OSD_RST, RST_CPU | RST_HLT);
    wait_ms(RESET_WAIT_MS);
}

/* bytes into the Amiga's memory from ui32_addr on (ui32_count even, at most MEM_PIECE) */
static int32_t mem_write(uint32_t ui32_addr, const uint8_t *pui8_data, uint32_t ui32_count)
{
/* local variables */
    int32_t i32_result;
    int32_t i32_try;

/* the command, the address low byte first, the data */
    g_pui8_tx[0] = OSD_WR;
    g_pui8_tx[MA_0] = (uint8_t)ui32_addr;
    g_pui8_tx[MA_1] = (uint8_t)(ui32_addr >> SHIFT_8);
    g_pui8_tx[MA_2] = (uint8_t)(ui32_addr >> SHIFT_16);
    g_pui8_tx[MA_3] = (uint8_t)(ui32_addr >> SHIFT_24);
    if (pui8_data != NULL)
    {
        u_memcpy(g_pui8_tx + MEM_CMD, pui8_data, ui32_count);
    }
    else
    {
/* zeros */
        u_memset(g_pui8_tx + MEM_CMD, 0, ui32_count);
    }
    i32_result = AMIGA_ELINK;
    for (i32_try = 0; (i32_try < MEM_TRIES) && (i32_result == AMIGA_ELINK); i32_try++)
    {
        i32_result = amiga_spi(AMIGA_SEL_USERIO, g_pui8_tx, NULL, MEM_CMD + ui32_count);
    }
    return i32_result;
}

/* the drives' disks as Paula sees them (present, writable) */
static void disks_status(void)
{
/* local variables */
    uint8_t aui8_tx[WORD_BYTES];
    uint8_t ui8_mask;
    int32_t i32_drive;

/* start values */
    ui8_mask = 0;
    for (i32_drive = 0; i32_drive < AMIGA_DRIVES; i32_drive++)
    {
        if (g_as_drive[i32_drive].b_in)
        {
            ui8_mask |= (uint8_t)(YES << i32_drive);
/* writable */
            if (!g_as_drive[i32_drive].b_wp)
            {
                ui8_mask |= (uint8_t)(YES << (i32_drive + DISK_WP_SHIFT));
            }
        }
    }
/* the command word */
    aui8_tx[0] = CMD_DISKS;
    aui8_tx[YES] = ui8_mask;
    (void)amiga_spi(AMIGA_SEL_PAULA, aui8_tx, NULL, WORD_BYTES);
}

/* folder search callback */
static int32_t find_cb(const DIRENT *ps_entry, void *p_ctx)
{
/* local variables */
    afind_t *ps_find;
    int32_t i32_is_dir;
    int32_t i32_stop;

/* start values */
    ps_find = (afind_t *)p_ctx;
    i32_is_dir = ((ps_entry->ui8_attr & ATTR_DIR) != 0) ? YES : 0;
    i32_stop = 0;
/* by name, or the first file with the extension */
    if (i32_is_dir == ps_find->i32_dir)
    {
        if (((ps_find->pc_name11 != NULL) && (u_memcmp(ps_entry->ac_sname, ps_find->pc_name11, FAT_NAME11_LEN) == 0)) ||
            ((ps_find->pc_name11 == NULL) && (u_stricmp(ps_entry->ac_ext, ps_find->pc_ext) == 0)))
        {
            ps_find->i32_found = YES;
            ps_find->ui32_clus = ps_entry->ui32_clus;
            ps_find->ui32_size = ps_entry->ui32_size;
            i32_stop = YES;
        }
    }
    return i32_stop;
}

/* a file by its long name (case ignored), or the first one with an extension (pc_name NULL); its long name */
typedef struct
{
    const char *pc_name;
    const char *pc_ext;
    int32_t i32_found;
    uint32_t ui32_clus;
    uint32_t ui32_size;
    bool b_ro;
    char ac_found[NAME_BUF_LEN];
} lfind_t;

/* folder search callback by long name */
static int32_t lfind_cb(const DIRENT *ps_entry, void *p_ctx)
{
/* local variables */
    lfind_t *ps_find;
    int32_t i32_stop;

/* start values */
    ps_find = (lfind_t *)p_ctx;
    i32_stop = 0;
    if (((ps_entry->ui8_attr & ATTR_DIR) == 0) &&
        (((ps_find->pc_name != NULL) && (u_stricmp(ps_entry->ac_name, ps_find->pc_name) == 0)) ||
         ((ps_find->pc_name == NULL) && (u_stricmp(ps_entry->ac_ext, ps_find->pc_ext) == 0))))
    {
/* found: its place, size, write protection and long name */
        ps_find->i32_found = YES;
        ps_find->ui32_clus = ps_entry->ui32_clus;
        ps_find->ui32_size = ps_entry->ui32_size;
        ps_find->b_ro = (ps_entry->ui8_attr & ATTR_RO) != 0;
        u_strncpy(ps_find->ac_found, ps_entry->ac_name, NAME_BUF_LEN - YES);
        i32_stop = YES;
    }
    return i32_stop;
}

/* look for an entry in a folder: YES when found (cluster and size set) */
static int32_t find(uint32_t ui32_dir, const char *pc_name11, const char *pc_ext, int32_t i32_dir, uint32_t *pui32_clus,
                    uint32_t *pui32_size)
{
/* local variables */
    afind_t s_find;

/* start values */
    s_find.pc_name11 = pc_name11;
    s_find.pc_ext = pc_ext;
    s_find.i32_dir = i32_dir;
    s_find.i32_found = 0;
    s_find.ui32_clus = 0;
    s_find.ui32_size = 0;
    (void)fat_list(ui32_dir, find_cb, &s_find);
/* the result */
    *pui32_clus = s_find.ui32_clus;
    *pui32_size = s_find.ui32_size;
    return s_find.i32_found;
}

/* the Kickstart file (from its offset, decrypted with the key if there is one) into the Amiga's memory */
/* at ui32_addr, ui32_count bytes */
static int32_t kick_upload(FFILE *ps_file, uint32_t ui32_offset, const uint8_t *pui8_key, uint32_t ui32_key_len,
                           uint32_t ui32_addr, uint32_t ui32_count)
{
/* local variables */
    uint8_t *pui8_data;
    uint32_t ui32_done;
    uint32_t ui32_index;
    int32_t i32_read;
    int32_t i32_result;

/* start values: the data part of the transmit buffer is filled from the file */
    pui8_data = g_pui8_rx;
    ui32_done = 0;
    ui32_index = 0;
    i32_read = 0;
    i32_result = AMIGA_OK;
    ff_seek(ps_file, ui32_offset);
    while ((ui32_done < ui32_count) && (i32_result == AMIGA_OK))
    {
        i32_read = ff_read(ps_file, pui8_data, MEM_PIECE);
        if (i32_read != (int32_t)MEM_PIECE)
        {
            i32_result = AMIGA_EIO;
        }
        else
        {
/* an Amiga Forever ROM: XOR with the key, which starts again at the file's data */
            if (ui32_key_len != 0)
            {
                for (ui32_index = 0; ui32_index < MEM_PIECE; ui32_index++)
                {
                    pui8_data[ui32_index] ^= pui8_key[(ui32_done + ui32_index) % ui32_key_len];
                }
            }
            i32_result = mem_write(ui32_addr + ui32_done, pui8_data, MEM_PIECE);
            ui32_done += MEM_PIECE;
        }
    }
    return i32_result;
}

/* zeros into the Amiga's memory */
static int32_t mem_clear(uint32_t ui32_addr, uint32_t ui32_count)
{
/* local variables */
    uint32_t ui32_done;
    int32_t i32_result;

/* start values */
    ui32_done = 0;
    i32_result = AMIGA_OK;
    while ((ui32_done < ui32_count) && (i32_result == AMIGA_OK))
    {
        i32_result = mem_write(ui32_addr + ui32_done, NULL, MEM_PIECE);
        ui32_done += MEM_PIECE;
    }
    return i32_result;
}

/* the Kickstart from the folder into the Amiga's memory */
static int32_t kick_load(uint32_t ui32_dir)
{
/* local variables */
    FFILE s_rom;
    FFILE s_key;
    uint8_t *pui8_key;
    uint32_t ui32_clus;
    uint32_t ui32_size;
    uint32_t ui32_kclus;
    uint32_t ui32_ksize;
    uint32_t ui32_offset;
    uint32_t ui32_len;
    int32_t i32_result;
    lfind_t s_lf;

/* start values */
    pui8_key = NULL;
    ui32_clus = 0;
    ui32_size = 0;
    ui32_kclus = 0;
    ui32_ksize = 0;
    ui32_offset = 0;
    ui32_len = 0;
    i32_result = AMIGA_OK;
/* the file asked for on the console, else KICK.ROM, else the first .ROM */
    if (g_ac_kick_name[0] != 0)
    {
        s_lf.pc_name = g_ac_kick_name;
        s_lf.pc_ext = NULL;
        s_lf.ac_found[0] = 0;
        s_lf.i32_found = 0;
        s_lf.ui32_clus = 0;
        s_lf.ui32_size = 0;
        s_lf.b_ro = false;
        (void)fat_list(ui32_dir, lfind_cb, &s_lf);
        if (s_lf.i32_found != 0)
        {
            ui32_clus = s_lf.ui32_clus;
            ui32_size = s_lf.ui32_size;
        }
        else
        {
            i32_result = AMIGA_ENOKICK;
        }
    }
    else if (find(ui32_dir, "KICK    ROM", NULL, 0, &ui32_clus, &ui32_size) == 0)
    {
        if (find(ui32_dir, NULL, "ROM", 0, &ui32_clus, &ui32_size) == 0)
        {
            i32_result = AMIGA_ENOKICK;
        }
    }
/* an Amiga Forever ROM: its key */
    if ((i32_result == AMIGA_OK) && ((ui32_size & (KICK_256K - YES)) == AF_HEADER))
    {
        ui32_offset = AF_HEADER;
        if ((find(ui32_dir, "ROM     KEY", NULL, 0, &ui32_kclus, &ui32_ksize) == 0) || (ui32_ksize == 0) ||
            (ui32_ksize > KEY_MAX))
        {
            i32_result = AMIGA_EKICK;
        }
        else
        {
/* the key into memory */
            pui8_key = (uint8_t *)malloc(ui32_ksize);
            ff_open(&s_key, ui32_kclus, ui32_ksize);
            if ((pui8_key == NULL) || (ff_read(&s_key, pui8_key, ui32_ksize) != (int32_t)ui32_ksize))
            {
                i32_result = AMIGA_EIO;
            }
        }
    }
    ui32_len = ui32_size - ui32_offset;
    if ((i32_result == AMIGA_OK) && (ui32_len != KICK_256K) && (ui32_len != KICK_512K) && (ui32_len != KICK_1M))
    {
        i32_result = AMIGA_EKICK;
    }
/* where it goes: 512 KB at F8 and E0, 256 KB at F8 and FC, 1 MB: E0 then F8 (as the MiST firmware) */
    if (i32_result == AMIGA_OK)
    {
        ff_open(&s_rom, ui32_clus, ui32_size);
        if (ui32_len == KICK_512K)
        {
            i32_result = kick_upload(&s_rom, ui32_offset, pui8_key, (pui8_key != NULL) ? ui32_ksize : 0, KICK_F8, KICK_512K);
            if (i32_result == AMIGA_OK)
            {
                i32_result = kick_upload(&s_rom, ui32_offset, pui8_key, (pui8_key != NULL) ? ui32_ksize : 0, KICK_E0, KICK_512K);
            }
        }
        else if (ui32_len == KICK_256K)
        {
/* 256 KB twice */
            i32_result = kick_upload(&s_rom, ui32_offset, pui8_key, (pui8_key != NULL) ? ui32_ksize : 0, KICK_F8, KICK_256K);
            if (i32_result == AMIGA_OK)
            {
                i32_result = kick_upload(&s_rom, ui32_offset, pui8_key, (pui8_key != NULL) ? ui32_ksize : 0, KICK_FC, KICK_256K);
            }
/* no copy at E0 */
            if (i32_result == AMIGA_OK)
            {
                i32_result = mem_clear(KICK_E0, KICK_512K);
            }
        }
        else
        {
/* 1 MB: the first half at E0, the second at F8 */
            i32_result = kick_upload(&s_rom, ui32_offset, pui8_key, (pui8_key != NULL) ? ui32_ksize : 0, KICK_E0, KICK_512K);
            if (i32_result == AMIGA_OK)
            {
                i32_result = kick_upload(&s_rom, ui32_offset + KICK_512K, pui8_key, (pui8_key != NULL) ? ui32_ksize : 0, KICK_F8,
                                         KICK_512K);
            }
        }
    }
/* an empty vector table */
    if (i32_result == AMIGA_OK)
    {
        i32_result = mem_clear(VECTORS, VECTOR_BYTES);
    }
    free(pui8_key);
    return i32_result;
}

/* ---- the hard disk ---- */

/* one hard disk transfer on Paula's port: command byte, its byte, two status words, then ui32_count data bytes */
/* (from pui8_data, or zeros); the core's answers into pui8_rx (may be NULL) */
static int32_t ide_xfer(uint8_t ui8_cmd, uint8_t ui8_arg, const uint8_t *pui8_data, uint32_t ui32_count, uint8_t *pui8_rx)
{
/* local variables */
    int32_t i32_result;

/* start values: the command word and the status words */
    u_memset(g_pui8_tx, 0, STATUS_BYTES);
    g_pui8_tx[0] = ui8_cmd;
    g_pui8_tx[YES] = ui8_arg;
/* the data */
    if (pui8_data != NULL)
    {
        u_memcpy(g_pui8_tx + STATUS_BYTES, pui8_data, ui32_count);
    }
    else
    {
        u_memset(g_pui8_tx + STATUS_BYTES, 0, ui32_count);
    }
    i32_result = amiga_spi(AMIGA_SEL_PAULA, g_pui8_tx, pui8_rx, STATUS_BYTES + ui32_count);
    return i32_result;
}

/* the drive's status into Gayle (IDS_...) */
static void ide_status(uint8_t ui8_status)
{
    (void)ide_xfer(IDE_STATUS_WR, ui8_status, NULL, 0, NULL);
}

/* the task file registers 1..6 into Gayle (register 0 is the data port) */
static void ide_taskfile(uint8_t ui8_err, uint8_t ui8_count, uint8_t ui8_sector, uint32_t ui32_cyl, uint8_t ui8_dh)
{
/* local variables */
    uint8_t aui8_regs[TF_DH * WORD_BYTES + WORD_BYTES];

/* start values: one word per register, the value in its low byte */
    u_memset(aui8_regs, 0, sizeof(aui8_regs));
    aui8_regs[TF_ERR * WORD_BYTES + YES] = ui8_err;
    aui8_regs[TF_COUNT * WORD_BYTES + YES] = ui8_count;
    aui8_regs[TF_SECTOR * WORD_BYTES + YES] = ui8_sector;
/* the cylinder in two registers */
    aui8_regs[TF_CYL_LO * WORD_BYTES + YES] = (uint8_t)ui32_cyl;
    aui8_regs[TF_CYL_HI * WORD_BYTES + YES] = (uint8_t)(ui32_cyl >> SHIFT_8);
    aui8_regs[TF_DH * WORD_BYTES + YES] = ui8_dh;
    (void)ide_xfer(IDE_REGS_WR, 0, aui8_regs, sizeof(aui8_regs), NULL);
}

/* wait until Paula's status shows the bit (ST_IDECMD: Gayle's buffer is empty again; ST_IDEDAT: a sector */
/* from the CPU is in it): true, or false after IDE_WAIT_MS */
static bool ide_wait(uint8_t ui8_bit)
{
/* local variables */
    uint8_t aui8_tx[WORD_BYTES];
    uint8_t aui8_rx[WORD_BYTES];
    uint32_t ui32_start;
    bool b_seen;

/* start values */
    u_memset(aui8_tx, 0, WORD_BYTES);
    u_memset(aui8_rx, 0, WORD_BYTES);
    ui32_start = TIMER;
    b_seen = false;
    while (!b_seen && ((TIMER - ui32_start) < (IDE_WAIT_MS * CLK_PER_MS)))
    {
/* the first status word only (as the MiST firmware: three words would let a waiting floppy DMA start) */
        if ((amiga_spi(AMIGA_SEL_PAULA, aui8_tx, aui8_rx, WORD_BYTES) == AMIGA_OK) && ((aui8_rx[0] & ui8_bit) != 0))
        {
            b_seen = true;
        }
    }
    return b_seen;
}

/* the geometry of an image of ui32_total sectors (WinUAE's rule, as the MiST firmware) */
static void hd_geometry(uint32_t ui32_total)
{
/* local variables */
    uint32_t ui32_i;
    uint32_t ui32_spt;
    uint32_t ui32_head;
    uint32_t ui32_cyl;
    bool b_found;

/* start values */
    ui32_spt = GEO_SPT_A;
    ui32_head = GEO_HEAD_MIN;
    ui32_cyl = 0;
    b_found = false;
    for (ui32_i = 0; (ui32_i < GEO_SPT_N) && !b_found; ui32_i++)
    {
        ui32_spt = g_aui32_geo_spt[ui32_i];
/* the fewest heads that give few enough cylinders */
        for (ui32_head = GEO_HEAD_MIN; (ui32_head <= GEO_HEAD_MAX) && !b_found; ui32_head++)
        {
            ui32_cyl = ui32_total / (ui32_head * ui32_spt);
            if (ui32_total <= GEO_SMALL)
            {
                b_found = ui32_cyl <= GEO_CYL_SMALL;
            }
            else
            {
/* bigger images */
                b_found = (ui32_cyl < GEO_CYL_A) || ((ui32_cyl < GEO_CYL_B) && (ui32_head >= GEO_HEAD_WIDE)) ||
                          (ui32_cyl <= GEO_CYL_MAX);
            }
            if (b_found)
            {
                g_s_hd.ui32_heads = ui32_head;
            }
        }
    }
/* none fits: the last try */
    if (!b_found)
    {
        g_s_hd.ui32_heads = GEO_HEAD_MAX;
        ui32_cyl = GEO_CYL_MAX;
    }
    g_s_hd.ui32_spt = ui32_spt;
    g_s_hd.ui32_cyls = ui32_cyl;
}

/* the hard disk image from the folder: the one chosen, else the first .HDF; none = no hard disk */
static void hd_open(uint32_t ui32_dir)
{
/* local variables */
    lfind_t s_lf;
    uint32_t ui32_clus;
    uint32_t ui32_size;
    bool b_found;

/* start values */
    ui32_clus = 0;
    ui32_size = 0;
    b_found = false;
    if (g_s_hd.s_file.pui32_map != NULL)
    {
        ff_unmap(&g_s_hd.s_file);
    }
    g_s_hd.b_in = false;
    g_s_hd.b_wp = false;
    g_s_hd.ac_name[0] = 0;
/* by its name, else the first .HDF */
    s_lf.pc_name = (g_ac_hdf_name[0] != 0) ? g_ac_hdf_name : NULL;
    s_lf.pc_ext = HDF_EXT;
    s_lf.i32_found = 0;
    s_lf.ui32_clus = 0;
    s_lf.ui32_size = 0;
    s_lf.b_ro = false;
    s_lf.ac_found[0] = 0;
    (void)fat_list(ui32_dir, lfind_cb, &s_lf);
    b_found = s_lf.i32_found != 0;
    ui32_clus = s_lf.ui32_clus;
    ui32_size = s_lf.ui32_size;
    g_s_hd.b_wp = s_lf.b_ro;
/* the name as the folder has it */
    u_strncpy(g_s_hd.ac_name, s_lf.ac_found, NAME_BUF_LEN - YES);
/* at least one track of the smallest geometry */
    if (b_found && (ui32_size >= (GEO_SPT_A * GEO_HEAD_MIN * SECTOR_BYTES)))
    {
        ff_open(&g_s_hd.s_file, ui32_clus, ui32_size);
        (void)ff_map(&g_s_hd.s_file);
        hd_geometry(ui32_size / SECTOR_BYTES);
        g_s_hd.ui32_total = g_s_hd.ui32_cyls * g_s_hd.ui32_heads * g_s_hd.ui32_spt;
        g_s_hd.ui32_multi = MULTI_MAX;
        g_s_hd.b_in = true;
    }
}

/* one word of the IDENTIFY answer (sent low byte first, as the MiST firmware does) */
static void id_word(uint8_t *pui8_id, uint32_t ui32_word, uint32_t ui32_value)
{
    pui8_id[ui32_word * WORD_BYTES] = (uint8_t)ui32_value;
    pui8_id[(ui32_word * WORD_BYTES) + YES] = (uint8_t)(ui32_value >> SHIFT_8);
}

/* an ATA text into the IDENTIFY answer: two characters per word, the first in the word's high byte */
static void id_text(uint8_t *pui8_id, uint32_t ui32_word, const char *pc_text, uint32_t ui32_len)
{
/* local variables */
    uint32_t ui32_i;
    char ac_pad[MODEL_TEXT_LEN];

/* start values: the text padded with spaces */
    u_memset(ac_pad, ' ', MODEL_TEXT_LEN);
    for (ui32_i = 0; (ui32_i < ui32_len) && (pc_text[ui32_i] != 0); ui32_i++)
    {
        ac_pad[ui32_i] = pc_text[ui32_i];
    }
/* word by word */
    for (ui32_i = 0; ui32_i < ui32_len; ui32_i += WORD_BYTES)
    {
        id_word(pui8_id, ui32_word + (ui32_i / WORD_BYTES), ((uint32_t)(uint8_t)ac_pad[ui32_i] << SHIFT_8) |
                (uint8_t)ac_pad[ui32_i + YES]);
    }
}

/* IDENTIFY DEVICE: the drive's description as one sector of data */
static void hd_identify(const uint8_t *pui8_tf)
{
/* local variables */
    uint8_t *pui8_id;

/* start values */
    pui8_id = g_aui8_hd_sec;
    u_memset(pui8_id, 0, SECTOR_BYTES);
/* a fixed disk; its geometry; serial number, firmware, model */
    id_word(pui8_id, ID_GENERAL, ID_FIXED);
    id_word(pui8_id, ID_CYLS, g_s_hd.ui32_cyls);
    id_word(pui8_id, ID_HEADS, g_s_hd.ui32_heads);
    id_word(pui8_id, ID_SPT, g_s_hd.ui32_spt);
    id_text(pui8_id, ID_SERIAL, "LAMIGA00000000000001", SERIAL_TEXT_LEN);
    id_text(pui8_id, ID_FW, "1.0", FW_TEXT_LEN);
    id_text(pui8_id, ID_MODEL, "LAmiga SD card hard disk", MODEL_TEXT_LEN);
/* READ / WRITE MULTIPLE up to 16 sectors, LBA, the current geometry valid */
    id_word(pui8_id, ID_MULTI, ID_MULTI_VAL);
    id_word(pui8_id, ID_CAPS, ID_LBA_OK);
    id_word(pui8_id, ID_VALID, ID_VALID_VAL);
    id_word(pui8_id, ID_CUR_CYLS, g_s_hd.ui32_cyls);
    id_word(pui8_id, ID_CUR_HEADS, g_s_hd.ui32_heads);
    id_word(pui8_id, ID_CUR_SPT, g_s_hd.ui32_spt);
/* the capacity, twice (current geometry, LBA) */
    id_word(pui8_id, ID_CUR_CAP, g_s_hd.ui32_total & WORD_MASK);
    id_word(pui8_id, ID_CUR_CAP + YES, g_s_hd.ui32_total >> SHIFT_16);
    id_word(pui8_id, ID_LBA_CAP, g_s_hd.ui32_total & WORD_MASK);
    id_word(pui8_id, ID_LBA_CAP + YES, g_s_hd.ui32_total >> SHIFT_16);
/* the task file as after a reset, then the data for the CPU */
    ide_taskfile(0, YES, YES, 0, 0);
    (void)pui8_tf;
    ide_status(IDS_RDY);
    (void)ide_xfer(IDE_DATA_WR, 0, pui8_id, SECTOR_BYTES, NULL);
    ide_status(IDS_END | IDS_IRQ);
}

/* the sector address one further (CHS); the last sector of a command leaves it where it is (as the MiST firmware) */
static void hd_next(uint32_t *pui32_sector, uint32_t *pui32_head, uint32_t *pui32_cyl, uint32_t ui32_left)
{
    if (ui32_left != YES)
    {
        if (*pui32_sector == g_s_hd.ui32_spt)
        {
/* the next track */
            *pui32_sector = YES;
            (*pui32_head)++;
            if (*pui32_head == g_s_hd.ui32_heads)
            {
                *pui32_head = 0;
                (*pui32_cyl)++;
            }
        }
        else
        {
            (*pui32_sector)++;
        }
    }
}

/* the task file's address as a sector number of the image */
static uint32_t hd_lba(const uint8_t *pui8_tf)
{
/* local variables */
    uint32_t ui32_cyl;
    uint32_t ui32_head;
    uint32_t ui32_lba;

/* start values */
    ui32_cyl = pui8_tf[TF_CYL_LO] | ((uint32_t)pui8_tf[TF_CYL_HI] << SHIFT_8);
    ui32_head = pui8_tf[TF_DH] & DH_HEAD;
    if ((pui8_tf[TF_DH] & DH_LBA) != 0)
    {
        ui32_lba = (ui32_head << LBA_HEAD_SHIFT) | (ui32_cyl << LBA_CYL_SHIFT) | pui8_tf[TF_SECTOR];
    }
    else
    {
/* sectors count from 1 */
        ui32_lba = (((ui32_cyl * g_s_hd.ui32_heads) + ui32_head) * g_s_hd.ui32_spt) + pui8_tf[TF_SECTOR] - YES;
    }
    return ui32_lba;
}

/* the task file after a block: the address reached (CHS, or the LBA given) */
static void hd_tf_after(const uint8_t *pui8_tf, uint32_t ui32_sector, uint32_t ui32_head, uint32_t ui32_cyl, uint32_t ui32_lba)
{
    if ((pui8_tf[TF_DH] & DH_LBA) != 0)
    {
        ui32_sector = ui32_lba & LBA_SECTOR_MASK;
        ui32_cyl = (ui32_lba >> LBA_CYL_SHIFT) & CYL_MASK;
        ui32_head = (ui32_lba >> LBA_HEAD_SHIFT) & DH_HEAD;
    }
    ide_taskfile(0, pui8_tf[TF_COUNT], (uint8_t)ui32_sector, ui32_cyl, (uint8_t)((pui8_tf[TF_DH] & DH_KEEP) | ui32_head));
}

/* a long from big-endian bytes */
static uint32_t get_long(const uint8_t *pui8_s)
{
    return ((uint32_t)pui8_s[LB_0] << SHIFT_24) | ((uint32_t)pui8_s[LB_1] << SHIFT_16) | ((uint32_t)pui8_s[LB_2] << SHIFT_8) |
           pui8_s[LB_3];
}

/* a long into big-endian bytes */
static void put_long(uint8_t *pui8_d, uint32_t ui32_value)
{
    pui8_d[LB_0] = (uint8_t)(ui32_value >> SHIFT_24);
    pui8_d[LB_1] = (uint8_t)(ui32_value >> SHIFT_16);
    pui8_d[LB_2] = (uint8_t)(ui32_value >> SHIFT_8);
    pui8_d[LB_3] = (uint8_t)ui32_value;
}

/* sector 0 with a partition table: the flags the Amiga is shown, the checksum kept right */
static void rdb_adjust(uint8_t *pui8_sec)
{
/* local variables */
    uint32_t ui32_flags;
    uint32_t ui32_sum;

/* start values */
    ui32_flags = 0;
    ui32_sum = 0;
    if ((pui8_sec[LB_0] == (uint8_t)RDB_ID_0) && (pui8_sec[LB_1] == (uint8_t)RDB_ID_1) &&
        (pui8_sec[LB_2] == (uint8_t)RDB_ID_2) && (pui8_sec[LB_3] == (uint8_t)RDB_ID_3))
    {
        ui32_flags = get_long(pui8_sec + RDB_FLAGS_OFF);
        ui32_sum = get_long(pui8_sec + RDB_SUM_OFF);
        put_long(pui8_sec + RDB_SUM_OFF, ui32_sum + ui32_flags - RDB_FLAGS_SHOWN);
        put_long(pui8_sec + RDB_FLAGS_OFF, RDB_FLAGS_SHOWN);
    }
}

/* READ SECTORS / READ MULTIPLE / READ VERIFY */
static void hd_read(const uint8_t *pui8_tf, bool b_multiple, bool b_verify)
{
/* local variables */
    uint32_t ui32_lba;
    uint32_t ui32_left;
    uint32_t ui32_block;
    uint32_t ui32_i;
    uint32_t ui32_sector;
    uint32_t ui32_head;
    uint32_t ui32_cyl;
    bool b_ok;

/* start values */
    ui32_lba = hd_lba(pui8_tf);
    ui32_left = (pui8_tf[TF_COUNT] == 0) ? COUNT_ZERO : pui8_tf[TF_COUNT];
    ui32_block = 0;
    ui32_i = 0;
    ui32_sector = pui8_tf[TF_SECTOR];
    ui32_head = pui8_tf[TF_DH] & DH_HEAD;
    ui32_cyl = pui8_tf[TF_CYL_LO] | ((uint32_t)pui8_tf[TF_CYL_HI] << SHIFT_8);
    b_ok = true;
    while ((ui32_left != 0) && b_ok)
    {
/* this block's sectors */
        ui32_block = YES;
        if (b_multiple && (g_s_hd.ui32_multi > YES))
        {
            ui32_block = (ui32_left < g_s_hd.ui32_multi) ? ui32_left : g_s_hd.ui32_multi;
        }
/* data for the CPU: wait until Gayle's buffer is empty */
        if (!b_verify)
        {
            ide_status(IDS_RDY);
            b_ok = ide_wait(ST_IDECMD);
        }
        if (b_ok)
        {
/* the address after the block, into the task file */
            for (ui32_i = 0; ui32_i < ui32_block; ui32_i++)
            {
                hd_next(&ui32_sector, &ui32_head, &ui32_cyl, ui32_left);
                ui32_left--;
            }
            hd_tf_after(pui8_tf, ui32_sector, ui32_head, ui32_cyl, ui32_lba + ui32_block);
/* the block's data, then the interrupt (after the data: a driver that enables its interrupt only after */
/* writing the command has done so by then; Gayle takes the request only then) */
            if (!b_verify)
            {
                for (ui32_i = 0; ui32_i < ui32_block; ui32_i++)
                {
/* the sector from the image (behind its end: zeros) */
                    ff_seek(&g_s_hd.s_file, (ui32_lba + ui32_i) * SECTOR_BYTES);
                    if (ff_read(&g_s_hd.s_file, g_aui8_hd_sec, SECTOR_BYTES) != (int32_t)SECTOR_BYTES)
                    {
                        u_memset(g_aui8_hd_sec, 0, SECTOR_BYTES);
                    }
/* the partition table as the MiST firmware shows it */
                    if ((ui32_lba + ui32_i) == 0)
                    {
                        rdb_adjust(g_aui8_hd_sec);
                    }
                    (void)ide_xfer(IDE_DATA_WR, 0, g_aui8_hd_sec, SECTOR_BYTES, NULL);
                    g_ui32_hd_reads++;
                }
                ide_status(IDS_IRQ);
            }
            ui32_lba += ui32_block;
        }
    }
/* done (the CPU's reading of the last word ends the command itself); a CPU that did not take the data: error */
    if (!b_ok)
    {
        ide_status(IDS_END | IDS_ERR | IDS_IRQ);
    }
    else if (b_verify)
    {
        ide_status(IDS_END | IDS_IRQ);
    }
    else
    {
        ide_status(IDS_END);
    }
}

/* WRITE SECTORS / WRITE MULTIPLE */
static void hd_write(const uint8_t *pui8_tf, bool b_multiple)
{
/* local variables */
    uint32_t ui32_lba;
    uint32_t ui32_left;
    uint32_t ui32_block;
    uint32_t ui32_i;
    uint32_t ui32_sector;
    uint32_t ui32_head;
    uint32_t ui32_cyl;
    bool b_ok;

/* start values */
    ui32_lba = hd_lba(pui8_tf);
    ui32_left = (pui8_tf[TF_COUNT] == 0) ? COUNT_ZERO : pui8_tf[TF_COUNT];
    ui32_block = 0;
    ui32_i = 0;
    ui32_sector = pui8_tf[TF_SECTOR];
    ui32_head = pui8_tf[TF_DH] & DH_HEAD;
    ui32_cyl = pui8_tf[TF_CYL_LO] | ((uint32_t)pui8_tf[TF_CYL_HI] << SHIFT_8);
    b_ok = true;
/* data from the CPU */
    ide_status(IDS_REQ);
    while ((ui32_left != 0) && b_ok)
    {
        ui32_block = YES;
        if (b_multiple && (g_s_hd.ui32_multi > YES))
        {
            ui32_block = (ui32_left < g_s_hd.ui32_multi) ? ui32_left : g_s_hd.ui32_multi;
        }
        for (ui32_i = 0; (ui32_i < ui32_block) && b_ok; ui32_i++)
        {
/* a sector the CPU wrote into Gayle's buffer */
            b_ok = ide_wait(ST_IDEDAT);
            if (b_ok)
            {
                (void)ide_xfer(IDE_DATA_RD, 0, NULL, SECTOR_BYTES, g_pui8_rx);
/* into the image (not a write-protected one, not behind its end) */
                if (!g_s_hd.b_wp && (ui32_lba < (g_s_hd.s_file.ui32_size / SECTOR_BYTES)))
                {
                    (void)ff_update(&g_s_hd.s_file, ui32_lba * SECTOR_BYTES, g_pui8_rx + STATUS_BYTES, SECTOR_BYTES);
                }
                g_ui32_hd_writes++;
                ui32_lba++;
                hd_next(&ui32_sector, &ui32_head, &ui32_cyl, ui32_left);
                ui32_left--;
            }
        }
/* the block is written */
        if (b_ok)
        {
            hd_tf_after(pui8_tf, ui32_sector, ui32_head, ui32_cyl, ui32_lba);
            ide_status((ui32_left != 0) ? IDS_IRQ : (IDS_END | IDS_IRQ));
        }
    }
    if (!b_ok)
    {
        ide_status(IDS_END | IDS_ERR | IDS_IRQ);
    }
}

/* a command the CPU wrote into Gayle's task file */
static void hd_command(void)
{
/* local variables */
    uint8_t aui8_tf[TF_N];
    uint8_t ui8_cmd;
    uint32_t ui32_i;

/* start values: the task file (one register per word, its value in the low byte) */
    (void)ide_xfer(IDE_REGS_RD, 0, NULL, TF_N * WORD_BYTES, g_pui8_rx);
    for (ui32_i = 0; ui32_i < (uint32_t)TF_N; ui32_i++)
    {
        aui8_tf[ui32_i] = g_pui8_rx[STATUS_BYTES + (ui32_i * WORD_BYTES) + YES];
    }
    ui8_cmd = aui8_tf[TF_CMD];
/* the command into the console's log */
    g_aui32_hd_log[g_ui32_hd_log_i] = ((uint32_t)ui8_cmd << SHIFT_24) | ((uint32_t)aui8_tf[TF_COUNT] << SHIFT_16) |
                                      ((uint32_t)aui8_tf[TF_DH] << SHIFT_8) | aui8_tf[TF_SECTOR];
    g_aui32_hd_log_cyl[g_ui32_hd_log_i] = aui8_tf[TF_CYL_LO] | ((uint32_t)aui8_tf[TF_CYL_HI] << SHIFT_8);
    g_ui32_hd_log_i = (g_ui32_hd_log_i + YES) % HD_LOG_N;
/* only the master drive, when there is an image */
    if (!g_s_hd.b_in || ((aui8_tf[TF_DH] & DH_SLAVE) != 0))
    {
        ide_status(IDS_END | IDS_IRQ | IDS_ERR);
    }
    else if ((ui8_cmd & ATA_GROUP) == ATA_RECAL)
    {
/* back to cylinder 0 */
        ide_taskfile(0, 0, YES, 0, aui8_tf[TF_DH] & DH_KEEP);
        ide_status(IDS_END | IDS_IRQ);
    }
    else if (ui8_cmd == ATA_DIAG)
    {
        ide_taskfile(DIAG_OK, 0, 0, 0, 0);
        ide_status(IDS_END | IDS_IRQ);
    }
    else if (ui8_cmd == ATA_IDENTIFY)
    {
        hd_identify(aui8_tf);
    }
    else if ((ui8_cmd == ATA_INIT) || (ui8_cmd == ATA_NOP))
    {
/* nothing to do: the geometry stays the image's */
        ide_taskfile(0, aui8_tf[TF_COUNT], aui8_tf[TF_SECTOR], aui8_tf[TF_CYL_LO] | ((uint32_t)aui8_tf[TF_CYL_HI] << SHIFT_8),
                     aui8_tf[TF_DH]);
        ide_status(IDS_END | IDS_IRQ);
    }
    else if (ui8_cmd == ATA_SET_MULTI)
    {
/* sectors per block of READ / WRITE MULTIPLE */
        if (aui8_tf[TF_COUNT] > MULTI_MAX)
        {
            ide_status(IDS_END | IDS_ERR | IDS_IRQ);
        }
        else
        {
            g_s_hd.ui32_multi = aui8_tf[TF_COUNT];
            ide_status(IDS_END | IDS_IRQ);
        }
    }
    else if ((ui8_cmd == ATA_READ) || (ui8_cmd == ATA_READ1) || (ui8_cmd == ATA_READ_MULTI))
    {
        hd_read(aui8_tf, ui8_cmd == ATA_READ_MULTI, false);
    }
    else if ((ui8_cmd == ATA_VERIFY) || (ui8_cmd == ATA_VERIFY1))
    {
        hd_read(aui8_tf, false, true);
    }
    else if ((ui8_cmd == ATA_WRITE) || (ui8_cmd == ATA_WRITE1) || (ui8_cmd == ATA_WRITE_MULTI))
    {
        hd_write(aui8_tf, ui8_cmd == ATA_WRITE_MULTI);
    }
    else if (ui8_cmd == ATA_RESET)
    {
        ide_taskfile(0, YES, YES, 0, aui8_tf[TF_DH]);
        ide_status(IDS_END | IDS_IRQ);
    }
    else
    {
/* not known: aborted */
        ide_taskfile(ATA_ABORT, aui8_tf[TF_COUNT], aui8_tf[TF_SECTOR], aui8_tf[TF_CYL_LO] | ((uint32_t)aui8_tf[TF_CYL_HI] << SHIFT_8),
                     aui8_tf[TF_DH]);
        ide_status(IDS_END | IDS_IRQ | IDS_ERR);
    }
}

/* a new image file in the folder AMIGA: ui32_zero bytes of zeros, then taken up to ui32_total bytes without being */
/* written (the card's old data); AMIGA_OK, AMIGA_EARG (it exists already), AMIGA_EIO */
static int32_t img_make(const char *pc_name11, uint32_t ui32_zero, uint32_t ui32_total)
{
/* local variables */
    uint32_t ui32_i;
    int32_t i32_result;

/* start values */
    ui32_i = 0;
    i32_result = AMIGA_OK;
    if (fat_exists(g_ui32_folder, pc_name11) != 0)
    {
        i32_result = AMIGA_EARG;
    }
    else if (fw_create(&g_s_fw_hdf, g_ui32_folder, pc_name11) != FAT_OK)
    {
        i32_result = AMIGA_EIO;
    }
    else
    {
/* the zeros */
        for (ui32_i = 0; (ui32_i < ui32_zero) && (i32_result == AMIGA_OK); ui32_i++)
        {
            if (fw_putc(&g_s_fw_hdf, 0) != FAT_OK)
            {
                i32_result = AMIGA_EIO;
            }
        }
/* the rest only taken */
        if ((i32_result == AMIGA_OK) && (fw_grow(&g_s_fw_hdf, ui32_total) != FAT_OK))
        {
            i32_result = AMIGA_EIO;
        }
        if (i32_result == AMIGA_OK)
        {
            if (fw_close(&g_s_fw_hdf) != FAT_OK)
            {
                i32_result = AMIGA_EIO;
            }
        }
        else
        {
/* a broken file goes */
            (void)fw_discard(&g_s_fw_hdf);
        }
    }
    return i32_result;
}

/* "amiga mkhdf MB": a new empty hard disk image AMIGA/HARDDISK.HDF (zeros where the partition table goes) */
static int32_t hd_make(uint32_t ui32_mb)
{
/* local variables */
    int32_t i32_result;

/* start values */
    i32_result = img_make(MKHDF_NAME11, MKHDF_ZERO_BYTES, ui32_mb * MB_BYTES);
    return i32_result;
}

/* amiga.h */
int32_t amiga_start(void)
{
/* local variables */
    uint32_t ui32_clus;
    uint32_t ui32_size;
    int32_t i32_result;

/* start values */
    ui32_clus = 0;
    ui32_size = 0;
    i32_result = buffers();
/* the CPU and the chipset held in reset */
    if (i32_result == AMIGA_OK)
    {
        hold_cpu();
/* the folder */
        if (find(0, "AMIGA      ", NULL, YES, &ui32_clus, &ui32_size) == 0)
        {
            i32_result = AMIGA_ENODIR;
        }
        else
        {
            g_ui32_folder = ui32_clus;
        }
    }
/* the settings, taken while the reset is on */
    if (i32_result == AMIGA_OK)
    {
        osd_cmd8(OSD_CPU, (uint8_t)g_ui32_cfg_cpu);
        osd_cmd8(OSD_CHIP, (uint8_t)g_ui32_cfg_chip);
        osd_cmd8(OSD_MEM, (uint8_t)g_ui32_cfg_mem);
        osd_cmd8(OSD_VID, 0);
        osd_cmd8(OSD_FLP, CFG_FLP);
/* the hard disk: Gayle and its master drive when there is an image */
        hd_open(g_ui32_folder);
        osd_cmd8(OSD_HDD, g_s_hd.b_in ? (uint8_t)(HDD_GAYLE | HDD_MASTER) : (uint8_t)0);
        osd_cmd8(OSD_JOY, 0);
/* the Kickstart */
        i32_result = kick_load(g_ui32_folder);
    }
/* the Amiga runs: reset on with the CPU free, then everything off */
    if (i32_result == AMIGA_OK)
    {
        g_b_kick = true;
        osd_cmd8(OSD_RST, RST_USR | RST_CPU);
        osd_cmd8(OSD_RST, 0);
        disks_status();
    }
    return i32_result;
}

/* data bits (odd / even halves) to MFM bytes: the clock bit between two zero data bits is 1. */
/* *pui8_last = the previous data bit (bit 0 of the previous MFM byte) */
static uint8_t mfm_byte(uint8_t ui8_data, uint8_t *pui8_last)
{
/* local variables */
    uint8_t ui8_out;
    uint8_t ui8_bit;
    int32_t i32_pos;

/* start values */
    ui8_out = ui8_data & MFM_DATA;
    ui8_bit = 0;
/* the data bits are at 6, 4, 2, 0; a clock at 7, 5, 3, 1 between two zeros */
    for (i32_pos = BYTE_BITS - YES; i32_pos > 0; i32_pos -= WORD_BYTES)
    {
        ui8_bit = (uint8_t)((ui8_out >> (i32_pos - YES)) & YES);
        if ((*pui8_last == 0) && (ui8_bit == 0))
        {
            ui8_out |= (uint8_t)(YES << i32_pos);
        }
        *pui8_last = ui8_bit;
    }
    return ui8_out;
}

/* bytes as MFM: their odd bits, then their even bits */
static uint32_t mfm_halves(uint8_t *pui8_out, const uint8_t *pui8_in, uint32_t ui32_count, uint8_t *pui8_last)
{
/* local variables */
    uint32_t ui32_index;

/* odd bits first, then even bits */
    for (ui32_index = 0; ui32_index < ui32_count; ui32_index++)
    {
        pui8_out[ui32_index] = mfm_byte((uint8_t)(pui8_in[ui32_index] >> YES), pui8_last);
    }
    for (ui32_index = 0; ui32_index < ui32_count; ui32_index++)
    {
        pui8_out[ui32_count + ui32_index] = mfm_byte(pui8_in[ui32_index], pui8_last);
    }
    return ui32_count * WORD_BYTES;
}

/* the AmigaDOS checksum of bytes (XOR of their odd and even data bits, as longwords) */
static void dos_sum(uint8_t aui8_sum[SUM_BYTES], const uint8_t *pui8_in, uint32_t ui32_count)
{
/* local variables */
    uint32_t ui32_index;
    uint8_t ui8_byte;

/* start values */
    u_memset(aui8_sum, 0, SUM_BYTES);
    for (ui32_index = 0; ui32_index < ui32_count; ui32_index++)
    {
        ui8_byte = pui8_in[ui32_index];
        aui8_sum[ui32_index % SUM_BYTES] ^= (uint8_t)((ui8_byte ^ (ui8_byte >> YES)) & MFM_DATA);
    }
}

/* one sector of a track as MFM into pui8_out: its length */
static uint32_t mfm_sector(uint8_t *pui8_out, const uint8_t *pui8_data, uint32_t ui32_track, uint32_t ui32_sector,
                           uint32_t ui32_sync)
{
/* local variables */
    uint8_t aui8_info[INFO_BYTES];
    uint8_t aui8_label[LABEL_BYTES];
    uint8_t aui8_sum[SUM_BYTES];
    uint8_t aui8_sumx[INFO_BYTES + LABEL_BYTES];
    uint8_t ui8_last;
    uint32_t ui32_len;
    uint32_t ui32_index;

/* start values: the info longword, an empty label */
    aui8_info[0] = FMT_DOS;
    aui8_info[INFO_TRACK] = (uint8_t)ui32_track;
    aui8_info[INFO_SECTOR] = (uint8_t)ui32_sector;
    aui8_info[INFO_SECTOR + YES] = (uint8_t)(SECTORS - ui32_sector);
    u_memset(aui8_label, 0, LABEL_BYTES);
    ui8_last = 0;
    ui32_len = 0;
/* preamble: zero data */
    for (ui32_index = 0; ui32_index < PRE_BYTES; ui32_index++)
    {
        pui8_out[ui32_len] = mfm_byte(0, &ui8_last);
        ui32_len++;
    }
/* two sync words (their missing clock bit is what makes them a sync); data bit 0 of 0x89 is 1 */
    for (ui32_index = 0; ui32_index < WORD_BYTES; ui32_index++)
    {
        pui8_out[ui32_len] = (uint8_t)(ui32_sync >> SHIFT_8);
        pui8_out[ui32_len + YES] = (uint8_t)ui32_sync;
        ui32_len += WORD_BYTES;
    }
    ui8_last = (uint8_t)(ui32_sync & YES);
/* info, label */
    ui32_len += mfm_halves(pui8_out + ui32_len, aui8_info, INFO_BYTES, &ui8_last);
    for (ui32_index = 0; ui32_index < (LABEL_BYTES * WORD_BYTES); ui32_index++)
    {
        pui8_out[ui32_len] = mfm_byte(0, &ui8_last);
        ui32_len++;
    }
/* header checksum (info and label), data checksum */
    u_memcpy(aui8_sumx, aui8_info, INFO_BYTES);
    u_memcpy(aui8_sumx + INFO_BYTES, aui8_label, LABEL_BYTES);
    dos_sum(aui8_sum, aui8_sumx, INFO_BYTES + LABEL_BYTES);
    ui32_len += mfm_halves(pui8_out + ui32_len, aui8_sum, SUM_BYTES, &ui8_last);
    dos_sum(aui8_sum, pui8_data, SECTOR_BYTES);
    ui32_len += mfm_halves(pui8_out + ui32_len, aui8_sum, SUM_BYTES, &ui8_last);
/* the data */
    ui32_len += mfm_halves(pui8_out + ui32_len, pui8_data, SECTOR_BYTES, &ui8_last);
    return ui32_len;
}

/* the disk DMA reads a track: send its next sector (and the gap after the last) */
static void serve_read(int32_t i32_drive, uint32_t ui32_track, uint32_t ui32_sync)
{
/* local variables */
    drive_t *ps_drive;
    uint8_t aui8_sector[SECTOR_BYTES];
    uint8_t ui8_last;
    uint32_t ui32_sector;
    uint32_t ui32_len;
    uint32_t ui32_index;

/* start values */
    ps_drive = &g_as_drive[i32_drive];
    ui8_last = 0;
    ui32_sector = 0;
    ui32_len = STATUS_BYTES;
    if (ps_drive->b_in)
    {
        if (ui32_track >= ps_drive->ui32_tracks)
        {
            ui32_track = ps_drive->ui32_tracks - YES;
        }
/* a new track starts with sector 0, the same track goes on */
        if ((int32_t)ui32_track != ps_drive->i32_track_prev)
        {
            ps_drive->i32_track_prev = (int32_t)ui32_track;
            ps_drive->ui32_next_sector = 0;
        }
        ui32_sector = ps_drive->ui32_next_sector;
/* sync words the drive cannot write */
        if ((ui32_sync == 0) || (ui32_sync == SYNC_BAD1) || (ui32_sync == SYNC_BAD2))
        {
            ui32_sync = SYNC_DOS;
        }
/* the sector from the file */
        ff_seek(&ps_drive->s_file, (ui32_track * TRACK_FILE_BYTES) + (ui32_sector * SECTOR_BYTES));
        if (ff_read(&ps_drive->s_file, aui8_sector, SECTOR_BYTES) != (int32_t)SECTOR_BYTES)
        {
            u_memset(aui8_sector, 0, SECTOR_BYTES);
        }
/* the transfer: three status words (read again, not used), the sector, the gap after the last */
        u_memset(g_pui8_tx, 0, STATUS_BYTES);
        ui32_len += mfm_sector(g_pui8_tx + STATUS_BYTES, aui8_sector, ui32_track, ui32_sector, ui32_sync);
        if (ui32_sector == (SECTORS - YES))
        {
            ui8_last = g_pui8_tx[ui32_len - YES] & YES;
            for (ui32_index = 0; ui32_index < (MFM_TRACK - (SECTORS * MFM_SECTOR)); ui32_index++)
            {
                g_pui8_tx[ui32_len] = mfm_byte(0, &ui8_last);
                ui32_len++;
            }
        }
        (void)amiga_spi(AMIGA_SEL_PAULA, g_pui8_tx, NULL, ui32_len);
        g_ui32_sent++;
        g_i32_last_track = (int32_t)ui32_track;
/* the next one */
        ps_drive->ui32_next_sector = (ui32_sector + YES) % SECTORS;
    }
}

/* a big-endian long of the MFM bytes */
static uint32_t mfm_long(const uint8_t *pui8_s)
{
    return ((uint32_t)pui8_s[LB_0] << SHIFT_24) | ((uint32_t)pui8_s[LB_1] << SHIFT_16) | ((uint32_t)pui8_s[LB_2] << SHIFT_8) |
           pui8_s[LB_3];
}

/* AmigaDOS's checksum of MFM bytes: their longs XORed, the data bits kept */
static uint32_t mfm_xsum(const uint8_t *pui8_s, uint32_t ui32_len)
{
/* local variables */
    uint32_t ui32_i;
    uint32_t ui32_sum;

/* start values */
    ui32_sum = 0;
    for (ui32_i = 0; ui32_i < ui32_len; ui32_i += LONG_BYTES)
    {
        ui32_sum ^= mfm_long(pui8_s + ui32_i);
    }
    return ui32_sum & MFM_MASK32;
}

/* a checksum stored as odd and even bits */
static uint32_t mfm_stored(const uint8_t *pui8_odd, const uint8_t *pui8_even)
{
    return ((mfm_long(pui8_odd) & MFM_MASK32) << YES) | (mfm_long(pui8_even) & MFM_MASK32);
}

/* a written track's sectors, decoded and written into the file */
static void parse_written(void)
{
/* local variables */
    drive_t *ps_drive;
    uint8_t aui8_info[INFO_BYTES];
    uint8_t aui8_data[SECTOR_BYTES];
    uint32_t ui32_pos;
    uint32_t ui32_index;
    uint32_t ui32_track;
    uint32_t ui32_sector;
    uint8_t *pui8_s;

/* start values */
    ps_drive = &g_as_drive[g_i32_wdrive];
    ui32_pos = 0;
    ui32_index = 0;
    ui32_track = 0;
    ui32_sector = 0;
    pui8_s = NULL;
    while ((ui32_pos + WORD_BYTES + AFTER_SYNC) <= g_ui32_wlen)
    {
/* a sync word (one or two); the sector follows the last one */
        if ((g_pui8_wbuf[ui32_pos] == (uint8_t)(SYNC_DOS >> SHIFT_8)) && (g_pui8_wbuf[ui32_pos + YES] == (uint8_t)SYNC_DOS))
        {
            ui32_pos += WORD_BYTES;
            if ((g_pui8_wbuf[ui32_pos] == (uint8_t)(SYNC_DOS >> SHIFT_8)) && (g_pui8_wbuf[ui32_pos + YES] == (uint8_t)SYNC_DOS))
            {
                ui32_pos += WORD_BYTES;
            }
            if ((ui32_pos + AFTER_SYNC) <= g_ui32_wlen)
            {
                pui8_s = g_pui8_wbuf + ui32_pos;
/* the info longword: odd bits, even bits */
                for (ui32_index = 0; ui32_index < INFO_BYTES; ui32_index++)
                {
                    aui8_info[ui32_index] = (uint8_t)(((pui8_s[WS_INFO_ODD + ui32_index] & MFM_DATA) << YES) |
                                                      (pui8_s[WS_INFO_EVEN + ui32_index] & MFM_DATA));
                }
                ui32_track = aui8_info[INFO_TRACK];
                ui32_sector = aui8_info[INFO_SECTOR];
/* the data */
                for (ui32_index = 0; ui32_index < SECTOR_BYTES; ui32_index++)
                {
                    aui8_data[ui32_index] = (uint8_t)(((pui8_s[WS_DATA_ODD + ui32_index] & MFM_DATA) << YES) |
                                                      (pui8_s[WS_DATA_EVEN + ui32_index] & MFM_DATA));
                }
/* a sector of this track into the file, only with both checksums right */
                if ((mfm_xsum(pui8_s, WS_HEADER_LEN) != mfm_stored(pui8_s + WS_HSUM_ODD, pui8_s + WS_HSUM_EVEN)) ||
                    (mfm_xsum(pui8_s + WS_DATA_ODD, WS_DATA_LEN) != mfm_stored(pui8_s + WS_DSUM_ODD, pui8_s + WS_DSUM_EVEN)))
                {
                    g_ui32_wbad++;
                }
                else if ((aui8_info[0] == FMT_DOS) && ((int32_t)ui32_track == g_i32_wtrack) && (ui32_sector < SECTORS) &&
                         !ps_drive->b_wp)
                {
                    (void)ff_update(&ps_drive->s_file, (ui32_track * TRACK_FILE_BYTES) + (ui32_sector * SECTOR_BYTES), aui8_data,
                                    SECTOR_BYTES);
                    g_ui32_written++;
                }
                ui32_pos += AFTER_SYNC;
            }
        }
        else
        {
/* the next word */
            ui32_pos += WORD_BYTES;
        }
    }
/* the next read starts the track again (the file changed) */
    ps_drive->i32_track_prev = -YES;
}

/* the disk DMA writes a track: take what is in Paula's FIFO */
static void serve_write(int32_t i32_drive, uint32_t ui32_track, uint32_t ui32_w2)
{
/* local variables */
    uint32_t ui32_words;
    uint32_t ui32_len;

/* start values: a new written track */
    ui32_words = ui32_w2 & W2_FILL_MASK;
    ui32_len = 0;
    if (!g_b_writing)
    {
        g_b_writing = true;
        g_ui32_wlen = 0;
        g_i32_wdrive = i32_drive;
        g_i32_wtrack = (int32_t)ui32_track;
    }
/* as many words as there are (the FIFO is read as the words go out: never more than it holds) */
    if (ui32_words > WR_PIECE_WORDS)
    {
        ui32_words = WR_PIECE_WORDS;
    }
    if (ui32_words != 0)
    {
        ui32_len = STATUS_BYTES + (ui32_words * WORD_BYTES);
        u_memset(g_pui8_tx, 0, ui32_len);
        (void)amiga_spi(AMIGA_SEL_PAULA, g_pui8_tx, g_pui8_rx, ui32_len);
/* the words after the status, kept while there is room */
        if ((g_ui32_wlen + (ui32_words * WORD_BYTES)) <= WBUF_BYTES)
        {
            u_memcpy(g_pui8_wbuf + g_ui32_wlen, g_pui8_rx + STATUS_BYTES, ui32_words * WORD_BYTES);
            g_ui32_wlen += ui32_words * WORD_BYTES;
        }
    }
}

/* amiga.h */
void amiga_service(void)
{
/* local variables */
    uint8_t aui8_tx[STATUS_BYTES];
    uint8_t aui8_rx[STATUS_BYTES];
    uint32_t ui32_status;
    int32_t i32_drive;

/* start values */
    ui32_status = 0;
    i32_drive = 0;
/* a request from the console */
    if (g_i32_con_req != 0)
    {
        console_do(g_i32_con_req);
        g_i32_con_req = 0;
    }
    if (g_b_kick)
    {
/* the disks again now and then */
        if ((TIMER - g_ui32_disks_time) > (DISKS_EVERY_MS * CLK_PER_MS))
        {
            g_ui32_disks_time = TIMER;
            disks_status();
        }
/* Paula's status (a floppy command: it lets a disk DMA start) */
        u_memset(aui8_tx, 0, STATUS_BYTES);
        if (amiga_spi(AMIGA_SEL_PAULA, aui8_tx, aui8_rx, STATUS_BYTES) == AMIGA_OK)
        {
            ui32_status = aui8_rx[0];
            i32_drive = (int32_t)((ui32_status >> ST_DRIVE_SHIFT) & ST_DRIVE_MASK);
            g_ui32_last_st = ((uint32_t)aui8_rx[0] << SHIFT_24) | ((uint32_t)aui8_rx[ST_TRACK] << SHIFT_16) |
                             ((uint32_t)aui8_rx[ST_SYNC_HI] << SHIFT_8) | aui8_rx[ST_SYNC_LO];
            g_ui32_last_st2 = ((uint32_t)aui8_rx[ST_W2_HI] << SHIFT_8) | aui8_rx[ST_W2_LO];
        }
/* a hard disk command */
        if ((ui32_status & ST_IDECMD) != 0)
        {
            hd_command();
        }
/* a write being collected ends when the write DMA has ended */
        if (g_b_writing && ((ui32_status & ST_WRTRK) == 0))
        {
            g_b_writing = false;
            parse_written();
        }
        if (i32_drive < AMIGA_DRIVES)
        {
/* a track read */
            if ((ui32_status & ST_RDTRK) != 0)
            {
                serve_read(i32_drive, aui8_rx[ST_TRACK], ((uint32_t)aui8_rx[ST_SYNC_HI] << SHIFT_8) | aui8_rx[ST_SYNC_LO]);
            }
/* a track write */
            else if ((ui32_status & ST_WRTRK) != 0)
            {
                serve_write(i32_drive, aui8_rx[ST_TRACK], ((uint32_t)aui8_rx[ST_W2_HI] << SHIFT_8) | aui8_rx[ST_W2_LO]);
            }
            else
            {
/* nothing asked */
            }
        }
    }
}

/* amiga.h */
int32_t amiga_insert(int32_t i32_drive, uint32_t ui32_clus, uint32_t ui32_size, bool b_ro, const char *pc_name)
{
/* local variables */
    drive_t *ps_drive;
    int32_t i32_result;

/* start values */
    ps_drive = NULL;
    i32_result = AMIGA_OK;
/* whole tracks, not too many */
    if ((i32_drive < 0) || (i32_drive >= AMIGA_DRIVES) || (ui32_size == 0) || ((ui32_size % TRACK_FILE_BYTES) != 0) ||
        ((ui32_size / TRACK_FILE_BYTES) > TRACKS_MAX))
    {
        i32_result = AMIGA_EADF;
    }
    else
    {
/* the disk goes out first (the Amiga sees a disk change), then the new one in */
        ps_drive = &g_as_drive[i32_drive];
        amiga_eject(i32_drive);
        ff_open(&ps_drive->s_file, ui32_clus, ui32_size);
        ps_drive->ui32_tracks = ui32_size / TRACK_FILE_BYTES;
        ps_drive->b_wp = b_ro || !g_b_fwrite;
        ps_drive->i32_track_prev = -YES;
        ps_drive->ui32_next_sector = 0;
        u_strncpy(ps_drive->ac_name, pc_name, NAME_BUF_LEN - YES);
        ps_drive->b_in = true;
        disks_status();
    }
    return i32_result;
}

/* amiga.h */
void amiga_eject(int32_t i32_drive)
{
    if ((i32_drive >= 0) && (i32_drive < AMIGA_DRIVES))
    {
        g_as_drive[i32_drive].b_in = false;
        g_as_drive[i32_drive].ac_name[0] = 0;
/* Paula is told */
        if (g_b_kick)
        {
            disks_status();
        }
    }
}

/* amiga.h */
const char *amiga_disk_name(int32_t i32_drive)
{
/* local variables */
    const char *pc_name;

/* start values */
    pc_name = "";
    if ((i32_drive >= 0) && (i32_drive < AMIGA_DRIVES) && g_as_drive[i32_drive].b_in)
    {
        pc_name = g_as_drive[i32_drive].ac_name;
    }
    return pc_name;
}

/* amiga.h */
uint32_t amiga_folder(void)
{
    return g_ui32_folder;
}

/* a number into a line */
static char *put_num(char *pc_dst, const char *pc_label, uint32_t ui32_value)
{
/* local variables */
    char *pc_end;

    pc_end = u_strcpy(pc_dst, pc_label);
    pc_end = u_utoa(pc_end, ui32_value);
    return pc_end;
}

/* a number in hexadecimal (8 digits) into a line */
static char *put_hex(char *pc_dst, const char *pc_label, uint32_t ui32_value)
{
/* local variables */
    char *pc_end;
    int32_t i32_shift;
    uint32_t ui32_digit;

/* start values */
    pc_end = u_strcpy(pc_dst, pc_label);
    ui32_digit = 0;
    for (i32_shift = SHIFT_24 + (BYTE_BITS - (BYTE_BITS / WORD_BYTES)); i32_shift >= 0; i32_shift -= (BYTE_BITS / WORD_BYTES))
    {
        ui32_digit = (ui32_value >> i32_shift) & (((uint32_t)YES << (BYTE_BITS / WORD_BYTES)) - YES);
        *pc_end = (char)((ui32_digit < (uint32_t)(SHIFT_8 + WORD_BYTES)) ? ('0' + ui32_digit) : ('A' + ui32_digit - (SHIFT_8 + WORD_BYTES)));
        pc_end++;
    }
    *pc_end = 0;
    return pc_end;
}

/* the console's request, done in the loader's task */
static void console_do(int32_t i32_req)
{
/* local variables */
    char ac_line[LINE_BUF];
    char *pc_end;
    uint8_t aui8_tx[VER_BYTES];
    uint8_t aui8_rx[VER_BYTES];
    int32_t i32_drive;
    uint32_t ui32_st;
    uint32_t ui32_wait;
    lfind_t s_lf;

/* start values */
    pc_end = ac_line;
    i32_drive = 0;
    ui32_st = 0;
    ui32_wait = 0;
    if (i32_req == CON_TEST)
    {
/* held, set up, the test program in place of the Kickstart, run */
        (void)buffers();
        hold_cpu();
        osd_cmd8(OSD_CPU, CFG_CPU);
        osd_cmd8(OSD_CHIP, CFG_CHIP);
        osd_cmd8(OSD_MEM, CFG_MEM);
        (void)mem_write(KICK_F8, g_aui8_test_rom, TEST_BYTES);
        (void)mem_write(KICK_E0, g_aui8_test_rom, TEST_BYTES);
        (void)mem_clear(VECTORS, VECTOR_BYTES);
        osd_cmd8(OSD_RST, RST_USR | RST_CPU);
        osd_cmd8(OSD_RST, 0);
        log_line("LAmiga: test program running (power LED blinks, see \"amiga\")");
    }
    else if (i32_req == CON_WATCH)
    {
/* the power LED, WATCH_N times WATCH_MS apart, as 0 / 1 */
        pc_end = u_strcpy(ac_line, "LAmiga: power LED ");
        for (i32_drive = 0; i32_drive < WATCH_N; i32_drive++)
        {
            ui32_st = (uint32_t)MCTL;
            *pc_end = ((ui32_st & MS_LED) != 0) ? '1' : '0';
            pc_end++;
            ui32_wait = TIMER;
            while ((TIMER - ui32_wait) < (WATCH_MS * CLK_PER_MS))
            {
/* waiting (the register read lets the other tasks run) */
                (void)(uint32_t)KEYS;
            }
        }
        *pc_end = 0;
        log_line(ac_line);
    }
    else if (i32_req == CON_DBG)
    {
/* the debug words once, then the CPU's address a few times */
        for (ui32_wait = DBG_FIRST; ui32_wait <= DBG_LAST; ui32_wait++)
        {
            MCTL = ui32_wait << DBG_SHIFT;
            pc_end = put_num(ac_line, "LAmiga: dbg ", ui32_wait);
            (void)put_hex(pc_end, " = ", (uint32_t)MCTL);
            log_line(ac_line);
        }
        MCTL = DBG_FETCH << DBG_SHIFT;
        pc_end = u_strcpy(ac_line, "LAmiga: fetch");
        for (i32_drive = 0; i32_drive < DBG_ADDR_SAMPLES; i32_drive++)
        {
            pc_end = put_hex(pc_end, " ", (uint32_t)MCTL);
        }
        log_line(ac_line);
/* back to no chip select; amiga_spi writes its own again */
        MCTL = 0;
        amiga_sel_forget();
    }
    else if (i32_req == CON_TEST2)
    {
/* the Kickstart's copy at E00000 stays; the checksum program in place of its start at F80000 */
        (void)buffers();
        hold_cpu();
        (void)mem_write(KICK_F8, g_aui8_sum_rom, TEST2_BYTES);
        osd_cmd8(OSD_RST, RST_USR | RST_CPU);
        osd_cmd8(OSD_RST, 0);
        log_line("LAmiga: checksum program running (Kickstart 3.1.4 46.143 only) (LED steady = good, blinking = bad; \"amiga watch\")");
    }
    else if (i32_req == CON_INSERT)
    {
/* a floppy image from the folder AMIGA into DF0 */
        s_lf.pc_name = g_ac_con_name;
        s_lf.pc_ext = NULL;
        s_lf.ac_found[0] = 0;
        s_lf.i32_found = 0;
        s_lf.ui32_clus = 0;
        s_lf.ui32_size = 0;
        s_lf.b_ro = false;
        (void)fat_list(g_ui32_folder, lfind_cb, &s_lf);
        if ((s_lf.i32_found != 0) && (amiga_insert(0, s_lf.ui32_clus, s_lf.ui32_size, s_lf.b_ro, g_ac_con_name) == AMIGA_OK))
        {
            pc_end = u_strcpy(ac_line, "LAmiga: DF0 = ");
        }
        else
        {
/* not there, or not a floppy image */
            pc_end = u_strcpy(ac_line, "LAmiga: no floppy image ");
        }
        (void)u_strcpy(pc_end, g_ac_con_name);
        log_line(ac_line);
    }
    else if (i32_req == CON_HDF)
    {
/* another hard disk image (and the Amiga started again) */
        pc_end = put_num(ac_line, "LAmiga: hard disk ", (uint32_t)((amiga_hdf(g_ac_con_name) == AMIGA_OK) ? YES : 0));
        pc_end = u_strcpy(pc_end, " ");
        (void)u_strcpy(pc_end, g_ac_con_name);
        log_line(ac_line);
    }
    else if (i32_req == CON_EJECT)
    {
/* DF0 empty */
        amiga_eject(0);
        log_line("LAmiga: DF0 empty");
    }
    else if (i32_req == CON_MKADF)
    {
/* a blank floppy image: all zeros (the Amiga sees an unformatted disk) */
        i32_drive = img_make(MKADF_NAME11, MKADF_TRACKS * TRACK_FILE_BYTES, MKADF_TRACKS * TRACK_FILE_BYTES);
        if (i32_drive == AMIGA_OK)
        {
            log_line("LAmiga: AMIGA/BLANK.ADF made");
        }
        else if (i32_drive == AMIGA_EARG)
        {
            log_line("LAmiga: AMIGA/BLANK.ADF exists already");
        }
        else
        {
            log_line("LAmiga: BLANK.ADF not made (card full or error)");
        }
    }
    else if (i32_req == CON_MKHDF)
    {
/* a new empty image */
        i32_drive = hd_make(g_ui32_con_mb);
        if (i32_drive == AMIGA_OK)
        {
            pc_end = put_num(ac_line, "LAmiga: AMIGA/HARDDISK.HDF made, MB ", g_ui32_con_mb);
        }
        else if (i32_drive == AMIGA_EARG)
        {
            pc_end = u_strcpy(ac_line, "LAmiga: AMIGA/HARDDISK.HDF exists already");
        }
        else
        {
            pc_end = u_strcpy(ac_line, "LAmiga: HARDDISK.HDF not made (card full or error)");
        }
        log_line(ac_line);
        (void)pc_end;
    }
    else if (i32_req == CON_KICK)
    {
/* the Amiga started again with another Kickstart from the folder */
        u_strncpy(g_ac_kick_name, g_ac_con_name, NAME_BUF_LEN - YES);
        pc_end = put_num(ac_line, "LAmiga: Kickstart ", (uint32_t)(amiga_start() == AMIGA_OK ? YES : 0));
        pc_end = u_strcpy(pc_end, " ");
        (void)u_strcpy(pc_end, g_ac_kick_name);
        log_line(ac_line);
    }
    else if (i32_req == CON_CPU)
    {
/* a new CPU setting, taken during a reset (the Kickstart stays in the SDRAM) */
        g_ui32_cfg_cpu = g_ui32_con_cpu;
        osd_cmd8(OSD_RST, RST_USR | RST_CPU | RST_HLT);
        osd_cmd8(OSD_CPU, (uint8_t)g_ui32_cfg_cpu);
        osd_cmd8(OSD_RST, RST_USR | RST_CPU);
        osd_cmd8(OSD_RST, 0);
        (void)put_hex(ac_line, "LAmiga: CPU setting ", g_ui32_cfg_cpu);
        log_line(ac_line);
    }
    else if (i32_req == CON_CLEAR)
    {
/* chip RAM cleared with the CPU held (the Kickstart stays in the SDRAM), then the Amiga starts */
        ui32_wait = TIMER;
        hold_cpu();
        ui32_st = (uint32_t)mem_clear(CHIP_START, CHIP_BYTES);
        osd_cmd8(OSD_RST, RST_USR | RST_CPU);
        osd_cmd8(OSD_RST, 0);
        pc_end = put_num(ac_line, "LAmiga: chip RAM cleared in ms ", (TIMER - ui32_wait) / CLK_PER_MS);
        (void)put_num(pc_end, ", result ", ui32_st);
        log_line(ac_line);
    }
    else if (i32_req == CON_CHIP)
    {
/* a new chipset setting (PAL / NTSC, AGA / ECS / OCS), taken during a reset (the Kickstart stays in the SDRAM) */
        g_ui32_cfg_chip = g_ui32_con_chip;
        osd_cmd8(OSD_RST, RST_USR | RST_CPU | RST_HLT);
        osd_cmd8(OSD_CHIP, (uint8_t)g_ui32_cfg_chip);
        osd_cmd8(OSD_RST, RST_USR | RST_CPU);
        osd_cmd8(OSD_RST, 0);
        (void)put_hex(ac_line, "LAmiga: chipset setting ", g_ui32_cfg_chip);
        log_line(ac_line);
    }
    else if (i32_req == CON_MEM)
    {
/* a new memory setting, taken during a reset (the Kickstart stays in the SDRAM) */
        g_ui32_cfg_mem = g_ui32_con_mem;
        osd_cmd8(OSD_RST, RST_USR | RST_CPU | RST_HLT);
        osd_cmd8(OSD_MEM, (uint8_t)g_ui32_cfg_mem);
        osd_cmd8(OSD_RST, RST_USR | RST_CPU);
        osd_cmd8(OSD_RST, 0);
        (void)put_hex(ac_line, "LAmiga: memory setting ", g_ui32_cfg_mem);
        log_line(ac_line);
    }
    else if (i32_req == CON_RESET)
    {
/* the Amiga's reset (the CPU free) */
        osd_cmd8(OSD_RST, RST_USR | RST_CPU);
        osd_cmd8(OSD_RST, 0);
        log_line("LAmiga: reset");
    }
    else
    {
/* the core's version */
        u_memset(aui8_tx, 0, VER_BYTES);
        aui8_tx[0] = OSD_VERSION;
        (void)amiga_spi(AMIGA_SEL_USERIO, aui8_tx, aui8_rx, VER_BYTES);
        pc_end = put_num(ac_line, "LAmiga: core version ", aui8_rx[MA_1]);
        pc_end = put_num(pc_end, ".", aui8_rx[MA_2]);
        pc_end = put_num(pc_end, ".", aui8_rx[MA_3]);
        pc_end = put_num(pc_end, " beta ", aui8_rx[MA_0]);
        pc_end = put_num(pc_end, ", Kickstart ", g_b_kick ? YES : 0);
        pc_end = put_num(pc_end, ", link errors ", amiga_spi_errors());
        pc_end = put_num(pc_end, ", sectors sent ", g_ui32_sent);
        pc_end = put_num(pc_end, " written ", g_ui32_written);
        (void)put_num(pc_end, " refused ", g_ui32_wbad);
        log_line(ac_line);
/* the floppy side: last track served, Paula's last status */
        pc_end = put_num(ac_line, "  last track ", (uint32_t)g_i32_last_track);
        pc_end = put_hex(pc_end, ", Paula status ", g_ui32_last_st);
        (void)put_hex(pc_end, " ", g_ui32_last_st2);
        log_line(ac_line);
/* the drives */
        for (i32_drive = 0; i32_drive < AMIGA_DRIVES; i32_drive++)
        {
            pc_end = put_num(ac_line, "  DF", (uint32_t)i32_drive);
            pc_end = u_strcpy(pc_end, ": ");
            (void)u_strcpy(pc_end, g_as_drive[i32_drive].b_in ? g_as_drive[i32_drive].ac_name : "(empty)");
            log_line(ac_line);
        }
/* the hard disk */
        pc_end = u_strcpy(ac_line, "  hard disk: ");
        if (g_s_hd.b_in)
        {
            pc_end = u_strcpy(pc_end, g_s_hd.ac_name);
            pc_end = put_num(pc_end, ", cylinders ", g_s_hd.ui32_cyls);
            pc_end = put_num(pc_end, " heads ", g_s_hd.ui32_heads);
            pc_end = put_num(pc_end, " sectors ", g_s_hd.ui32_spt);
            pc_end = put_num(pc_end, ", read ", g_ui32_hd_reads);
            (void)put_num(pc_end, " written ", g_ui32_hd_writes);
        }
        else
        {
            (void)u_strcpy(pc_end, "(none)");
        }
        log_line(ac_line);
/* its last commands, oldest first: {command, count, device / head, sector} / cylinder */
        pc_end = u_strcpy(ac_line, "  ATA:");
        for (ui32_wait = 0; ui32_wait < HD_LOG_N; ui32_wait++)
        {
            pc_end = put_hex(pc_end, " ", g_aui32_hd_log[(g_ui32_hd_log_i + ui32_wait) % HD_LOG_N]);
            pc_end = put_hex(pc_end, "/", g_aui32_hd_log_cyl[(g_ui32_hd_log_i + ui32_wait) % HD_LOG_N]);
        }
        log_line(ac_line);
/* the machine's state: power LED, frames counted, the last mouse frame {id, data bytes, first byte} */
        ui32_st = (uint32_t)MCTL;
        pc_end = put_num(ac_line, "  power LED ", ((ui32_st & MS_LED) != 0) ? YES : 0);
        pc_end = put_num(pc_end, ", frames ", (ui32_st >> MS_FRAMES_SHIFT) & MS_FRAMES_MASK);
        (void)put_hex(pc_end, ", mouse frame ", ui32_st & MS_MOUSE_MASK);
        log_line(ac_line);
    }
}

/* a hexadecimal number (stops at the first other character) */
static uint32_t hex_value(const char *pc_text)
{
/* local variables */
    uint32_t ui32_value;
    char c_ch;

/* start values */
    ui32_value = 0;
    c_ch = *pc_text;
    while (((c_ch >= '0') && (c_ch <= '9')) || ((c_ch >= 'A') && (c_ch <= 'F')) || ((c_ch >= 'a') && (c_ch <= 'f')))
    {
        if (c_ch <= '9')
        {
            ui32_value = (ui32_value * HEX_BASE) + (uint32_t)(c_ch - '0');
        }
        else
        {
/* a letter, either case */
            ui32_value = (ui32_value * HEX_BASE) + (uint32_t)((c_ch | ' ') - 'a') + HEX_A;
        }
        pc_text++;
        c_ch = *pc_text;
    }
    return ui32_value;
}

/* a decimal number (stops at the first other character) */
static uint32_t dec_value(const char *pc_text)
{
/* local variables */
    uint32_t ui32_value;

/* start values */
    ui32_value = 0;
    while ((*pc_text >= '0') && (*pc_text <= '9'))
    {
        ui32_value = (ui32_value * DEC_BASE) + (uint32_t)(*pc_text - '0');
        pc_text++;
    }
    return ui32_value;
}

/* amiga.h (called from the console's task: only a request is left for the loader's task) */
void amiga_console(const char *pc_arg)
{
    if ((pc_arg != NULL) && (u_stricmp(pc_arg, "reset") == 0))
    {
        g_i32_con_req = CON_RESET;
    }
/* chip RAM cleared, the Amiga started again */
    else if ((pc_arg != NULL) && (u_stricmp(pc_arg, "clear") == 0))
    {
        g_i32_con_req = CON_CLEAR;
    }
/* the test program */
    else if ((pc_arg != NULL) && (u_stricmp(pc_arg, "test") == 0))
    {
        g_i32_con_req = CON_TEST;
    }
/* the power LED sampled */
    else if ((pc_arg != NULL) && (u_stricmp(pc_arg, "watch") == 0))
    {
        g_i32_con_req = CON_WATCH;
    }
/* a memory setting (two hexadecimal digits: [5:4] fast, [3:2] slow, [1:0] chip) */
    else if ((pc_arg != NULL) && (u_strlen(pc_arg) > MEM_ARG) && (pc_arg[0] == 'm') && (pc_arg[YES] == 'e') && (pc_arg[WORD_BYTES] == 'm'))
    {
        g_ui32_con_mem = hex_value(pc_arg + MEM_ARG + YES);
        g_i32_con_req = CON_MEM;
    }
/* a CPU setting (hexadecimal: [3] fast Kickstart, [2] cache, [1:0] 68000 / 68010 / 68020) */
    else if ((pc_arg != NULL) && (u_strlen(pc_arg) > CPU_ARG) && (pc_arg[0] == 'c') && (pc_arg[YES] == 'p') && (pc_arg[WORD_BYTES] == 'u'))
    {
        g_ui32_con_cpu = hex_value(pc_arg + CPU_ARG + YES);
        g_i32_con_req = CON_CPU;
    }
/* a chipset setting (hexadecimal: [4] AGA, [3] ECS, [2] A1000, [1] NTSC, [0] turbo) */
    else if ((pc_arg != NULL) && (u_strlen(pc_arg) > CHIP_ARG) && (pc_arg[0] == 'c') && (pc_arg[YES] == 'h') && (pc_arg[WORD_BYTES] == 'i') &&
             (pc_arg[CHIP_ARG - YES] == 'p'))
    {
        g_ui32_con_chip = hex_value(pc_arg + CHIP_ARG + YES);
        g_i32_con_req = CON_CHIP;
    }
/* another Kickstart (and the Amiga started again) */
    else if ((pc_arg != NULL) && (u_strlen(pc_arg) > KICK_ARG) && (pc_arg[0] == 'k') && (pc_arg[YES] == 'i') && (pc_arg[WORD_BYTES] == 'c') &&
             (pc_arg[KICK_ARG - YES] == 'k'))
    {
        u_strncpy(g_ac_con_name, pc_arg + KICK_ARG + YES, NAME_BUF_LEN - YES);
        g_i32_con_req = CON_KICK;
    }
/* a floppy image into DF0 */
    else if ((pc_arg != NULL) && (u_strlen(pc_arg) > INS_ARG) && (pc_arg[0] == 'i') && (pc_arg[YES] == 'n') && (pc_arg[WORD_BYTES] == 's'))
    {
        u_strncpy(g_ac_con_name, pc_arg + INS_ARG + YES, NAME_BUF_LEN - YES);
        g_i32_con_req = CON_INSERT;
    }
/* a blank floppy image */
    else if ((pc_arg != NULL) && (u_stricmp(pc_arg, "mkadf") == 0))
    {
        g_i32_con_req = CON_MKADF;
    }
/* a new empty hard disk image: "mkhdf" (512 MB) or "mkhdf MB" */
    else if ((pc_arg != NULL) && (u_strlen(pc_arg) >= MKHDF_ARG) && (u_memcmp(pc_arg, "mkhdf", MKHDF_ARG) == 0) &&
             ((pc_arg[MKHDF_ARG] == 0) || (pc_arg[MKHDF_ARG] == ' ')))
    {
        g_ui32_con_mb = (pc_arg[MKHDF_ARG] == 0) ? MKHDF_MB_DEFAULT : dec_value(pc_arg + MKHDF_ARG + YES);
        if ((g_ui32_con_mb >= MKHDF_MB_MIN) && (g_ui32_con_mb <= MKHDF_MB_MAX))
        {
            g_i32_con_req = CON_MKHDF;
        }
        else
        {
            log_line("LAmiga: mkhdf MB (16 to 4000)");
        }
    }
/* another hard disk image (and the Amiga started again) */
    else if ((pc_arg != NULL) && (u_strlen(pc_arg) > HDF_ARG) && (pc_arg[0] == 'h') && (pc_arg[YES] == 'd') && (pc_arg[WORD_BYTES] == 'f') &&
             (pc_arg[HDF_ARG] == ' '))
    {
        u_strncpy(g_ac_con_name, pc_arg + HDF_ARG + YES, NAME_BUF_LEN - YES);
        g_i32_con_req = CON_HDF;
    }
/* the checksum program */
    else if ((pc_arg != NULL) && (u_stricmp(pc_arg, "sum") == 0))
    {
        g_i32_con_req = CON_TEST2;
    }
/* floppy writes on / off (for disks inserted from now on) */
    else if ((pc_arg != NULL) && (u_stricmp(pc_arg, "fwrite on") == 0))
    {
        g_b_fwrite = true;
        log_line("LAmiga: floppy writes on (disks inserted from now on)");
    }
    else if ((pc_arg != NULL) && (u_stricmp(pc_arg, "fwrite off") == 0))
    {
        g_b_fwrite = false;
        log_line("LAmiga: floppy writes off (disks inserted from now on)");
    }
/* DF0 emptied */
    else if ((pc_arg != NULL) && (u_stricmp(pc_arg, "eject") == 0))
    {
        g_i32_con_req = CON_EJECT;
    }
/* the FPGA's debug words */
    else if ((pc_arg != NULL) && (u_stricmp(pc_arg, "dbg") == 0))
    {
        g_i32_con_req = CON_DBG;
    }
    else
    {
/* the state */
        g_i32_con_req = CON_STATUS;
    }
}

/* amiga.h */
int32_t amiga_hdf(const char *pc_name)
{
/* local variables */
    int32_t i32_result;

/* the image chosen, the Amiga started again with it */
    u_strncpy(g_ac_hdf_name, pc_name, NAME_BUF_LEN - YES);
    i32_result = amiga_start();
    if ((i32_result == AMIGA_OK) && !g_s_hd.b_in)
    {
        i32_result = AMIGA_EHDF;
    }
    return i32_result;
}

/* amiga.h */
bool amiga_hdf_in(void)
{
    return g_s_hd.b_in;
}

/* amiga.h */
void amiga_reset(void)
{
/* local variables */
    int32_t i32_drive;

/* no disks, nothing loaded */
    for (i32_drive = 0; i32_drive < AMIGA_DRIVES; i32_drive++)
    {
        g_as_drive[i32_drive].b_in = false;
        g_as_drive[i32_drive].ac_name[0] = 0;
    }
    g_b_kick = false;
    g_b_writing = false;
/* the settings of a new start are the defaults (the console may have changed them) */
    g_ui32_cfg_cpu = CFG_CPU;
    g_ui32_cfg_mem = CFG_MEM;
    g_ui32_cfg_chip = CFG_CHIP;
    g_b_fwrite = CFG_FWRITE;
    g_ac_kick_name[0] = 0;
    g_ac_hdf_name[0] = 0;
    g_s_hd.b_in = false;
    g_ui32_hd_reads = 0;
    g_ui32_hd_writes = 0;
    g_ui32_wlen = 0;
    g_ui32_folder = 0;
    g_ui32_sent = 0;
    g_ui32_written = 0;
    g_ui32_wbad = 0;
}
