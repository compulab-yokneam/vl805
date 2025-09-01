/*
 * Copyright (C) 2020 VLI Corporation. 
 *
 * Module: 
 * vl805.h
 *
 * Author: 
 * YH Liu <yhliu@viacpu.com>
 *
 * Revision History:
 *
 * 20200201 YH Liu          Initial Version.
 *
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <endian.h>
#include <unistd.h>

#include "lib/pci.h"
#include "lib/sysdep.h"

/* case to string marco */
#define MAKE_CASE(code)     case code: return #code;
#define MAKE_CASE_DEFAULT() default: return "unknown";

/* time macro */
#define sleep_ms(x) usleep(1000 * x)

/* bit operation macro */
#define SET_FLAG(Flags, Bit)    ((Flags) |= (Bit))
#define CLEAR_FLAG(Flags, Bit)  ((Flags) &= ~(Bit))
#define TEST_FLAG(Flags, Bit)   (((Flags) & (Bit)) != 0)
#define TEST_FLAGS(Flags, Bit)  (((Flags) & (Bit)) == Bit)

/* print macro */
enum print_level_type {
    prl_none   = 0x00,
    prl_critical,
    prl_fatal,
    prl_error,
    prl_warning,
    prl_information,
    prl_verbose
};

#define PRLOG_FILE "debug.log"   
#define PR_FILE (strrchr(__FILE__, '/') ? strrchr(__FILE__, '/') + 1 : __FILE__)

#define prlog_clear()                                   \
    do {                                                \
        FILE *logfile;                                  \
                                                        \
        logfile = fopen(PRLOG_FILE, "w");               \
        if (!logfile) {                                 \
            break;                                      \
        }                                               \
        fclose(logfile);                                \
    } while(0);

void prlog(
    char *fmt, ...
    );


#define prtrace(fmt, args...)                           \
    do {                                                \
        printf(fmt, ## args);                           \
        prlog(fmt, ## args);                            \
    } while(0)
        
#define prltrace(lvl, fmt, args...)                     \
    do {                                                \
        if (prlevel_std >= lvl) {                       \
            printf(fmt, ## args);                       \
        }                                               \
        if (prlevel_log >= lvl) {                       \
            prlog(fmt, ## args);                        \
        }                                               \
    } while(0)
    


#define prlverb(fmt, args...)                                   \
    do {                                                        \
        prltrace(                                               \
            prl_verbose,                                        \
            "[verb][%-8.8s] %.4d:%-20.20s: "fmt,                \
            PR_FILE, __LINE__, __FUNCTION__, ## args            \
            );                                                  \
    } while(0)
    
#define prlinfo(fmt, args...)                                   \
    do {                                                        \
        prltrace(                                               \
            prl_information,                                    \
            "[info][%-8.8s] %.4d:%-20.20s: "fmt,                \
            PR_FILE, __LINE__, __FUNCTION__, ## args            \
            );                                                  \
    } while(0)

#define prlwarn(fmt, args...)                                   \
    do {                                                        \
        prltrace(                                               \
            prl_warning,                                        \
            "[warn][%-8.8s] %.4d:%-20.20s: "fmt,                \
            PR_FILE, __LINE__, __FUNCTION__, ## args            \
            );                                                  \
    } while(0)
    
#define prlerr(fmt, args...)                                    \
    do {                                                        \
        prltrace(                                               \
            prl_error,                                          \
            "[err ][%-8.8s] %.4d:%-20.20s: "fmt,                \
            PR_FILE, __LINE__, __FUNCTION__, ## args            \
            );                                                  \
    } while(0)           

#define prlfatl(fmt, args...)                                   \
    do {                                                        \
        prltrace(                                               \
            prl_fatal,                                          \
            "[fatl][%-8.8s] %.4d:%-20.20s: "fmt,                \
            PR_FILE, __LINE__, __FUNCTION__, ## args            \
            );                                                  \
    } while(0)

#define prlcrit(fmt, args...)                                   \
    do {                                                        \
        prltrace(                                               \
            prl_critical,                                       \
            "[crit][%-8.8s] %.4d:%-20.20s: "fmt,                \
            PR_FILE, __LINE__, __FUNCTION__, ## args            \
            );                                                  \
    } while(0) 

#define vftrap(x)                                                \
    do {                                                        \
        if (!(x)) {                                             \
            prltrace(                                           \
                prl_fatal,                                      \
                "[trap][%-8.8s] %.4d:%-20.20s: %s\n",           \
                PR_FILE,__LINE__,__FUNCTION__,#x                \
                );                                              \
        }                                                       \
    } while (0) 

/* return status */      
#define RET_SUCCESS                (0)
#define RET_INVALID_PARAMETER      (-1)     /* Invalid argument */
#define RET_NOT_SUPPORTED          (-2)     /* not supported */
#define RET_NO_DEVICE              (-3)     /* No such device */
#define RET_NO_RESOURCE            (-4)     /* No resource */
#define RET_IO_ERROR               (-5)     /* I/O error */
#define RET_RETRY                  (-6)     /* Try again */
#define RET_DEVICE_BUSY            (-7)     /* Device or resource busy */
#define RET_TIMEOUT                (-8)     /* Connection timed out */
#define RET_UNSUCCESSFUL           (-9)     /* unsuccessful */
#define RET_CANCELLED              (-10)    /* cancel */
#define RET_NO_MEMORY              (-11)    /* no memory */
#define RET_INVALID_REQUEST        (-12)    /* bad request */
#define RET_PENDING                (-13)    /* pending */
#define RET_NO_SUCH_FILE           (-14)    /* no such file */
#define RET_EXISTED                (-15)    /* File exists */
#define RET_MISMATCHED             (-16)    /* content mismatch */

/* program options */
#define OPTION_PR_STD               0x0001
#define OPTION_PR_LOG               0x0002
#define OPTION_MASK_PR              0x0003
#define OPTION_EDGE_POS             0x0004
#define OPTION_EDGE_NEG             0x0008
#define OPTION_MASK_EDGE            0x000C

#define OPTION_WRITE_FW             0x0010
#define OPTION_READ_FW              0x0020
#define OPTION_GET_FW_VERSION       0x0040
#define OPTION_MASK_ACTION          0x0070

#define OPTION_FILTER_SLOT          0x0100
#define OPTION_FILTER_ID            0x0200
#define OPTION_MASK_FILTER          0x0300

/* register map */
#define REG_STOP_POLLING    0x4000C
#define REG_PCI2WB_EN       0x40020
#define REG_TX0             0x400D0
#define REG_RX0             0x400E0
#define REG_CTRL            0x400F0
#define REG_STS             0x400F4
#define REG_CLK_DIVDER      0x400F8
#define REG_CHIP_SEL        0x400FC

/* CTRL_REG */ 
#define SLOW_CMD            0x00000080
#define GO_BIT              0x00000100
#define LSB_BIT             0x00000800
#define IE_BIT              0x00001000
#define ASS_BIT             0x00002000

/* */
#define INI_SECTION_FLASHTYPE  "FlashType"
#define FW_FILE_SIZE            (128 * 1024) 
#define MAX_FLASH_ID_LENGTH     4
#define MAX_FLASH_NAME_LENGTH   32

/* */
enum FLASH_TYPE {
    FT_MX25L512     = 0,
    FT_MX25L4005    = 1,
    FT_MX25L5121E   = 2,
    FT_MX25L1005C   = 3,
    FT_A25L512      = 4,
    FT_A25L010      = 5,
    FT_AT25F512B    = 6,
    FT_AT25F512C    = 7,
    FT_AT25F512D    = 8,
    FT_AT25F512E    = 9,
    FT_AT25F512A    = 10,
    FT_SST25VF512   = 11,
    FT_SST25VF01A   = 12,
    FT_EN25F05      = 13,
    FT_EN25F10      = 14,
    FT_PM25LV512A   = 15,
    FT_PM25LV010A   = 16,
    FT_PM25LD512C   = 17,
    FT_PM25LD010C   = 18,
    FT_W25X10BV     = 19,
    FT_GD25Q512     = 20,
    FT_W25Q80BV     = 21,
    FT_MX25L8006E   = 22,
    FT_UNKNOWN      = 0xFF
};

struct flash_description {
    enum FLASH_TYPE type;
    char name[MAX_FLASH_NAME_LENGTH];
};

struct flash_info {

    enum FLASH_TYPE type;
    char name[MAX_FLASH_NAME_LENGTH];
    
    u8 ft_id_len; 
    u8 ft_id[MAX_FLASH_ID_LENGTH];           
    u8 read_id_len;
    u8 read_id[MAX_FLASH_ID_LENGTH];
    u8 write_enable;
    u8 write_disable;
    u8 write_status;
    u8 chip_erase;
    u8 read_data;
    u8 read_status;
    u8 page_program;
    u8 clk_rate;
    u16 page_size;    
};

struct vli_host { 

    char desc[64];
    
    struct vli_host *next;
    struct pci_dev *pdev;
    
    unsigned int config_cached, config_bufsize; /* Cache */
    
    u8 *config;         /* Cached configuration space data */
    u8 *present;        /* Maps which configuration bytes are present */
};


static inline bool ret_ok(
    int ret
    ) 
{
    return (ret == RET_SUCCESS);
}

static inline bool ret_fail(
    int ret
    ) 
{
    return (ret != RET_SUCCESS);
}

static inline u32 swap_u32(u32 val)
{
    val = ((val << 8) & 0xFF00FF00 ) | ((val >> 8) & 0xFF00FF); 
    return (val << 16) | (val >> 16);
}

static inline const char* str_ret(
    int ret
    )
{
    switch (ret) {
    MAKE_CASE(RET_SUCCESS)
    MAKE_CASE(RET_INVALID_PARAMETER)
    MAKE_CASE(RET_NOT_SUPPORTED)
    MAKE_CASE(RET_NO_DEVICE)
    MAKE_CASE(RET_NO_RESOURCE)
    MAKE_CASE(RET_IO_ERROR)
    MAKE_CASE(RET_RETRY)
    MAKE_CASE(RET_DEVICE_BUSY)
    MAKE_CASE(RET_TIMEOUT)
    MAKE_CASE(RET_UNSUCCESSFUL)
    MAKE_CASE(RET_NO_MEMORY)
    MAKE_CASE(RET_INVALID_REQUEST)
    MAKE_CASE(RET_PENDING)
    MAKE_CASE(RET_NO_SUCH_FILE)
    MAKE_CASE(RET_EXISTED)
    MAKE_CASE(RET_MISMATCHED)
    MAKE_CASE_DEFAULT() 
    }    
}
