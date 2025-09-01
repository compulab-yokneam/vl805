/*
 * Copyright (C) 2020 VLI Corporation. 
 *
 * Module: 
 * vl805.c
 *
 * Author: 
 * YH Liu <yhliu@viacpu.com>
 *
 * Revision History:
 *
 * 20200201 YH Liu          Initial Version.
 *
 */

#include "vl805.h"

/* print level */
static u32 prlevel_std = prl_none;
static u32 prlevel_log = prl_verbose;

/* command parsing */
static char getopt_options[] = "p:l:e:s:d:vrw:";

static char help_msg[] =
"\n"
"Usage: vl805 [<switches>]\n"
"\n"
"-p [print level] set print level from 0(none) to 6(verbose)\n"
"-l [log level]   set log level from 0(none) to 6(verbose)\n"
"\n"
"-e [edge] set edge trigger, 1: positive, 0: negative (default)\n"
"\n"
"-s [[[[<domain>]:]<bus>]:][<slot>][.[<func>]] operate only hosts in selected bdf\n"
"-d [<vendor>]:[<device>][:<class>] operate only hosts with specified ID's\n"
"\n"
"-v display firmware version\n"
"-r read firmware from host to fwXXX_YYY.bin file (XXX:fw version, YYY:pci bdf)\n"
"-w [file] write firmware from file to host\n"
;

/* pcilib */
struct pci_access *pacc;
struct pci_filter filter;   
static char pci_filter_id[] = "1106:3483";

/* action device */
struct vli_host *first_host = NULL;

/* fw file */
char fw_file_name[64];
u8 fw_file_buf[FW_FILE_SIZE];
u32 *fw_file_buf_dword = (u32*)fw_file_buf;
u32 fw_file_size;
u32 fw_file_size_dword;

/* spi */
static char ini_file[] = "SpiFlash.ini";
struct flash_info iflash;
u32 spi_ctrl_edge = 0x00000600; /* tx/rx: negative edge */


struct flash_description supported_flash_tbl[] = {        
    { FT_MX25L512   , "MX25L512" },
    { FT_MX25L4005  , "MX25L4005" },
    { FT_MX25L5121E , "MX25L5121E" },
    { FT_MX25L1005C , "MX25L1005C" },
    { FT_A25L512    , "A25L512" },
    { FT_A25L010    , "A25L010" },
    { FT_AT25F512B  , "AT25F512B" },
    { FT_AT25F512C  , "AT25F512C" },
    { FT_AT25F512D  , "AT25F512D" },
    { FT_AT25F512E  , "AT25F512E" },
    { FT_AT25F512A  , "AT25F512A" },
    { FT_EN25F05    , "EN25F05" },
    { FT_EN25F10    , "EN25F10" },
    { FT_PM25LV512A , "PM25LV512A" },
    { FT_PM25LV010A , "PM25LV010A" },
    { FT_PM25LD512C , "PM25LD512C" },
    { FT_PM25LD010C , "PM25LD010C" },
    { FT_W25X10BV   , "W25X10BV" },
    { FT_GD25Q512   , "GD25Q512" },
    { FT_W25Q80BV   , "W25Q80BV" },
    { FT_MX25L8006E , "MX25L8006E" }
};


static int strrep(
    char *src, 
    char *target, 
    char *replace,
    char *dest,
    size_t dest_size
    )
{    
    int ret = RET_SUCCESS;
    char *ins = dest;
    char *tmp = src;
    size_t target_len = strlen(target);
    size_t repl_len = strlen(replace);
    size_t rem_len = dest_size - 1;
    size_t diff_len;

    while (1) {
        
        char *p = strstr(tmp, target);

        // walked past last occurrence of target; copy remaining part
        if (p == NULL) {
            strncpy(ins, tmp, rem_len);
            break;
        }

        // copy part before target        
        diff_len = (size_t)(p - tmp);
        if (diff_len) {
            
            if (rem_len < diff_len) {
/*
                prlverb(
                    "rem_len(%ld) < diff_len(%ld), src(%s) target(%s) replace(%s)\n", 
                    rem_len, diff_len, src, target, replace
                    );
*/
                ret = RET_NO_MEMORY;
                break;
            }            
            memcpy(ins, tmp, diff_len);
            ins += diff_len;
            rem_len -= diff_len;
        }

        // copy replace string
        if (rem_len < repl_len) {
            vftrap(false);
            ret = RET_NO_MEMORY;
            break;
        }
        memcpy(ins, replace, repl_len);
        ins += repl_len;
        rem_len -= repl_len;

        // adjust pointers, move on
        tmp = p + target_len;
    }

    return ret;
}

void prlog(
    char *fmt, ...
    )
{       
    char mfmt[400];
    va_list args;
    FILE *logfile; 

    if (prlevel_log == prl_none) {  
        return; 
    }  

    logfile = fopen(PRLOG_FILE, "a");
    if (!logfile) {  
        return;
    }  
    
    strrep(fmt, "\n", "\r\n", mfmt, sizeof(mfmt));        

    va_start(args, fmt);
    vfprintf(logfile, mfmt, args);
    va_end(args);

    fclose(logfile); 
}

static bool ini_get_string(
    char* fileName, 
    char* section,  
    char* key, 
    char* value
    )
{    
    bool is_key_found, is_section_found;          
    char buf[128], sectionStr[64], keyStr[64];
    FILE *hfile;
    char *str, *ebuf;
   
    prlverb(
        ">> file(%s) section(%s) key(%s) value(%p)\n", 
        fileName, section, key, value
        );

    /* */
    is_key_found = is_section_found = false;
    
    sprintf(sectionStr, "[%s]", section); 
    sprintf(keyStr, "%s=", key);
    
    hfile = fopen(fileName, "rt");
    if (!hfile) {
        prlverb("can't open file(%s)\n", fileName);
        return false;
    }

    while (!feof(hfile)) {  
        
        if (!fgets(buf, sizeof(buf), hfile)) { 
            break; 
        }

        if (ebuf = strstr(buf, "\r\n")) {
            *ebuf = '\0';
        }
        else if (ebuf = strstr(buf, "\n")) {
            *ebuf = '\0';
        }

        if (!is_section_found) {
            if (strstr(buf, sectionStr) != NULL) {
                prlverb("%s Found\n", sectionStr);
                is_section_found = true;
            }
            continue;
        }

        /* leave this section ? */
        if (strchr(buf, '[')) { 
            break; 
        } 
        
        if (strncmp(buf, keyStr, strlen(keyStr))) { 
            /* doesn't match the key ori */
            continue; 
        } 
        
        else { /* match key */
            str = strchr(buf, '=');
            strcpy(value, str + 1);
            is_key_found = true;
        }
    }

    fclose(hfile);

    vftrap(is_section_found);
    vftrap(is_key_found);

    prlverb(
        "<< file(%s) section(%s) key(%s) value(%s)\n", 
        fileName, section, key, is_key_found ? value : ""
        );
    
    return is_key_found;
}

static bool ini_get_hex(
    char* fileName,
    char* section,
    char* key,
    u32* value
    )
{
    char strVal[200];
    int tmp;
        
    if (!ini_get_string(fileName, section, key, strVal)) {
        return false;
    }

    sscanf(strVal, "%X", &tmp);
    *value = tmp;

    return true;
}

static u32 ini_get_hex_or_default(
    char *file,
    char *section, 
    char *key, 
    u32 default_value
    )
{
    u32 value;
    
    if (ini_get_hex(file, section, key, &value)) {        
        return value;
    }
    
    return default_value;
}

static void spi_acquire_access(
    struct vli_host *d
    ) 
{    
    pci_write_byte(d->pdev, 0x43, 1);   
}

static void spi_release_access(
    struct vli_host *d
    )
{    
    pci_write_byte(d->pdev, 0x43, 0);    
}

static u32 spi_read_long(
    struct vli_host *d,
    u32 address,
    u32 offset
    )    
{
    u32 data;
   
    pci_write_long(d->pdev, 0x78, address); 
    data = pci_read_long(d->pdev, offset);
    
    return data;
}

static void spi_write_long(
    struct vli_host *d,
    u32 address,
    u32 offset,
    u32 data
    )    
{
    pci_write_long(d->pdev, 0x78, address);       
    pci_write_long(d->pdev, offset, data);     
}

static void spi_modify_long(
    struct vli_host *d,
    u32 address,
    u32 mask,
    u32 data
    )
{
    u32 tmp;
    
    tmp = spi_read_long(d, address, 0x7C);
    tmp = tmp & (~mask);
    tmp = tmp | (data & mask);
    spi_write_long(d, address, 0x7C, tmp);
}

static void spi_clear_long(
    struct vli_host *d,
    u32 address,
    u32 offset,
    u32 bit
    )
{
    u32 tmp;
    
    tmp = spi_read_long(d, address, offset);
    tmp &= (~bit);    
    spi_write_long(d, address, offset, tmp);
}

static void spi_set_long(
    struct vli_host *d,
    u32 address,
    u32 offset,
    u32 bit
    )
{
    u32 tmp;
    
    tmp = spi_read_long(d, address, offset);
    tmp |= bit;    
    spi_write_long(d, address, offset, tmp);
}

static u32 spi_test_long(
    struct vli_host *d,
    u32 address,
    u32 offset,
    u32 bit
    )
{
    return (spi_read_long(d, address, offset) & bit);
}

static u32 spi_read_rx0(
    struct vli_host *d
    )
{
    return spi_read_long(d, REG_RX0, 0x7C);
}

static void spi_write_tx0(
    struct vli_host *d,
    u32 data
    )
{
    spi_write_long(d, REG_TX0, 0x7C, data);               
}

static int spi_write_ctrl(
    struct vli_host *d,
    u32 data
    )
{
    int i;  
    
    /* 31:14: Reserved */
    spi_modify_long(
        d, REG_CTRL, 0xFFFFFFFF, data
        );   
      
    for (i = 0; i < 20; i++) {    
        
        spi_read_rx0(d);        
        if (!spi_test_long(d, REG_STS, 0x7C, 0x0100)) {
            return RET_SUCCESS;
        }
    }

    vftrap(false);
    return RET_TIMEOUT;   
}

static void spi_wren(
    struct vli_host *d
    )
{
    spi_modify_long(
        d, REG_TX0, 0xFF, 0x06
        );
    
    spi_write_ctrl(
        d, ASS_BIT | spi_ctrl_edge | GO_BIT | SLOW_CMD | 0x08
        );         
}

static void spi_wrsr(
    struct vli_host *d, 
    u32 data
    )
{
    spi_modify_long(d, REG_TX0, 0xFFFF, data);
    
    spi_write_ctrl(
        d, ASS_BIT | spi_ctrl_edge | GO_BIT | SLOW_CMD | 0x10
        );
}

static void spi_wrdi(
    struct vli_host *d
    )
{   
    spi_modify_long(d, REG_TX0, 0xFF, 0x04);
    
    spi_write_ctrl(
        d, ASS_BIT | spi_ctrl_edge | GO_BIT | SLOW_CMD | 0x08
        );
}

static void spi_set_ss(
    struct vli_host *d
    )
{
    spi_modify_long(d, REG_CHIP_SEL, 0xFF, 0x00);
}

static void spi_deassert_ss(
    struct vli_host *d
    )
{
    spi_modify_long(d, REG_CHIP_SEL, 0xFFFFFFFF, 1);
}


static void spi_disable_slow_cmd(
    struct vli_host *d
    ) 
{
    spi_write_ctrl(d, 0);        
}

static int spi_is_device_busy(
    struct vli_host *d
    )
{
    int ret;
    u32 data, check;

    spi_set_ss(d);

    spi_write_tx0(d, 0x05000000);        
    spi_write_ctrl(
        d, 0x20 | SLOW_CMD | spi_ctrl_edge | GO_BIT
        );   

    spi_deassert_ss(d);     
   
    data = spi_read_rx0(d);    

    check = (
        (iflash.type == FT_AT25F512A) || 
        (iflash.type == FT_AT25F512B) || 
        (iflash.type == FT_AT25F512C) || 
        (iflash.type == FT_AT25F512D) || 
        (iflash.type == FT_AT25F512E)) ?
        0xEC : // Ignore the ~WP Pin Status
        0xFC; 

    if (data & check) {
        sleep_ms(100);
    }
    
    ret = (data & 0x03) ? RET_TIMEOUT : RET_SUCCESS;

    /*
    prlverb("<< data(%x) %s\n", data, str_ret(ret));
    */
    
    return ret;
}

static int spi_init(
    struct vli_host *d
    )
{    
    prlverb("[%s] >>\n", d->desc);

    spi_modify_long(
        d, 0x30004, 0x0000FF00, 0x00000200
        ); 
        
    spi_modify_long(
        d, REG_PCI2WB_EN, 0xFF, 0x01
        ); 
    
    spi_modify_long(
        d, REG_STOP_POLLING, 0xFF, 0x01
        ); 
    
    spi_write_ctrl(
        d, 0x20 | SLOW_CMD | spi_ctrl_edge | GO_BIT
        ); 
        
    spi_modify_long(
        d, REG_CLK_DIVDER, 0xFFFFFFFF, 0x0A
        ); 

    prlverb("[%s] <<\n", d->desc);

    
    return RET_SUCCESS;    
}

static u8 spi_set_lsb_id(
    u8 from_ini,
    u32 id,
    u8 *dest
    )
{
    u8 i, hit, length, msb, valid_msb;

    memset(dest, 0, MAX_FLASH_ID_LENGTH);
    
    for (i = 0, hit = 0, length = 0; i < MAX_FLASH_ID_LENGTH; i++) {

        msb = *((u8*)&(id) + 3);

        valid_msb = from_ini ? 
            (msb != 0x00) : 
            ((msb != 0x00) && (msb != 0xFF) && (msb != 0xFE));
        
        if (hit || valid_msb) {
            dest[length++] = msb;  
            hit = 1;  
        }        
        
        id <<= 8;       
    }

    vftrap(length);
    return length;
}


static u32 spi_read_id(
    struct vli_host *d
    )
{
    u32 readid_cmd, ctrl_cmd, data;

    prlverb(
        "[%s] >> rid(%.8x) rid_len(%.8x)\n", 
        d->desc, *((u32*)iflash.read_id), iflash.read_id_len
        );
    
    spi_deassert_ss(d);
    spi_set_ss(d);

    /* */
    readid_cmd = 
        ((u32)iflash.read_id[0] << 24) |
        ((u32)iflash.read_id[1] << 16) |
        ((u32)iflash.read_id[2] << 8) |
        ((u32)iflash.read_id[3]);
        
    spi_write_tx0(d, readid_cmd); 

    /* ReadID_CMD = 8bit, FlashID = 24bit 
     * ReadID_CMD = 32bit, FlashID = 32bit
     */
    ctrl_cmd = (iflash.read_id_len == 1) ? 0x20 : 0x40;
    ctrl_cmd |= SLOW_CMD | spi_ctrl_edge | GO_BIT;    
    spi_write_ctrl(d, ctrl_cmd);
    
    /* */
    data = spi_read_rx0(d);  

    /* SO-pin floating ? */
    if((data == 0) || (data == 0xFFFFFFFF)) { 

        prlverb(
            "[%s] so-pin data(%.8x)\n", d->desc, data
            );
        
        spi_deassert_ss(d);
        spi_set_ss(d);
                
        spi_write_tx0(d, readid_cmd); 

        spi_write_ctrl(
            d, 0x40 | SLOW_CMD | spi_ctrl_edge | GO_BIT
            ); 
                
        data = spi_read_rx0(d);
    }
    
    spi_deassert_ss(d);        
    
    prlverb(
        "[%s] << data(%.8x)\n", d->desc, data
        );

    return data;
}

static int spi_erase_flash(
    struct vli_host *d   
    )
{
    int ret;
    u32 i;

    prlverb("[%s] >>\n", d->desc);

    spi_wren(d);
    
    sleep_ms(100); 
    spi_wrsr(d,0x00000100);
    
    sleep_ms(100);         
    spi_wren(d);

    /* erase */
    sleep_ms(100);
    
    spi_set_ss(d);    
    
    spi_write_tx0(d, iflash.chip_erase);           
    spi_write_ctrl(
        d, ASS_BIT | spi_ctrl_edge | GO_BIT | SLOW_CMD | 0x08
        ); 
    
    spi_deassert_ss(d);

    /* waiting erase done */
    for (i = 0; i < 100; i++) {
        
        ret = spi_is_device_busy(d);
        if (ret_ok(ret)) {
            break;
        }
        
        sleep_ms(50);    
    }        

    prlverb("[%s] << %s\n", d->desc, str_ret(ret));
        
    return ret;
}

static int spi_program_flash(
    struct vli_host *d,    
    u32 *data, 
    u32 addr, 
    u32 data_dw
    )
{
    int ret1, ret2;
    u32 i;

    /*
    prlverb(
        "[%s] >> data(%p) addr(%.8x) data_dw(%.8x)\n", 
        d->desc, data, addr, data_dw
        );
    */
    vftrap(data && data_dw);

    spi_wren(d);
         
    if (iflash.type == FT_PM25LV512A) {    
        sleep_ms(100); 
    }
    
    /* programming flash */
    spi_set_ss(d);
   
    spi_write_tx0(d, 0x02000000 + addr);     
    spi_write_ctrl(
        d, 0x20 | SLOW_CMD | spi_ctrl_edge | GO_BIT
        ); 

    for (i = 0; i < data_dw; i++) {
        
        spi_write_tx0(d, data[i]);     
        spi_write_ctrl(
            d, 0x20 | SLOW_CMD | spi_ctrl_edge | GO_BIT
            );     
    }
    
    spi_deassert_ss(d);       


    /* waiting programing done */
    for (i = 0; i < 8000; i++) {

        ret1 = spi_is_device_busy(d);
        ret2 = spi_is_device_busy(d);
        
        if ((ret_ok(ret1)) && (ret_ok(ret2))) {                
            return RET_SUCCESS; 
        }            
    }          

    prlwarn("[%s] %d << %s %s\n", d->desc, i, str_ret(ret1), str_ret(ret2));
          
    return ret_ok(ret1) ? ret2 : ret1;
}

static u32 spi_get_fw_version(
    struct vli_host *d
    )
{
    u32 ver;

    /* fw version location: pci configure space 0x50 */
    ver = pci_read_long(d->pdev, 0x50);
    ver = le32toh(ver);    

    return ver;
}

static int spi_read_data(
    struct vli_host *d, 
    u32 address, 
    u32 dw_cnt,
    u32 *dw_buffer,
    u8 is_verify
    )
{     
    int ret;
    u32 i, data;            
    
    prlverb(
        "[%s] >> addr(%x) dw_cnt(%x) dw_buf(%p) is_verify(%x)\n", 
        d->desc, address, dw_cnt, dw_buffer, is_verify
        );
    vftrap(dw_cnt && dw_buffer);
                 
    spi_modify_long(
        d, 0x30004, 0xFF00, 0x0300
        );
      
    spi_write_ctrl(
        d, spi_ctrl_edge | 0x20 /* 0x20: tx bit count */  
        );
      
    /* device always busy here but won't affect read action. 
       keep origianl read flow to avoid unknown compatible issue
       */ 
    spi_is_device_busy(d);       
    
    for (i = 0; i < dw_cnt; i++) {

        spi_set_ss(d);    
        
        /* set tx register to read [adr]
         * 0x03000000: rom_cmd
         */        
        spi_write_tx0(d, 0x03000000 + (address + i) * 4);                  
        spi_write_ctrl(
            d, 0x20 | SLOW_CMD | spi_ctrl_edge | GO_BIT
            );
        
        spi_write_tx0(d, 0);                
        spi_write_ctrl(
            d, 0x20 | SLOW_CMD | spi_ctrl_edge | GO_BIT
            );          

        data = spi_read_rx0(d);
        
        spi_deassert_ss(d);  

        if (is_verify) {
            if (data != dw_buffer[address + i])  {          
                vftrap(false);
                ret = RET_MISMATCHED;
                goto Finish;            
            }
        }        
        else {
            dw_buffer[address + i] = data;
        }
    }

    /* 0x20: tx bit count */      
    ret = spi_write_ctrl(
        d, SLOW_CMD | spi_ctrl_edge | 0x20
        );

Finish:
    
    prlverb("[%s] << %s\n", d->desc, str_ret(ret));

    return ret;
}

static enum FLASH_TYPE evaluate_flash_type(
    char *name
    ) 
{
    u8 i, n;
   
    n = sizeof(supported_flash_tbl) / sizeof(supported_flash_tbl[0]);

    for (i = 0; i < n; i++) {
        if (!strcmp(name, supported_flash_tbl[i].name)) {
            return (enum FLASH_TYPE)i;
        }
    }

    return FT_UNKNOWN;
}

static int config_flash_info(
    struct vli_host *d 
    )
{
    u8 i, is_valid, ft;
    u32 ini_flashid, ini_readid, host_flashid;
    char fn_idx[MAX_FLASH_NAME_LENGTH]; 
    char fn[MAX_FLASH_NAME_LENGTH];  
    u8 arr_host_flashid[MAX_FLASH_ID_LENGTH];

    prlverb("[%s] >>\n", d->desc);
    
    for (i = 0;; i++) {

        sprintf(fn_idx, "%d", i);    

        /* get flash reabable name */
        is_valid = ini_get_string(
            ini_file, INI_SECTION_FLASHTYPE, fn_idx, fn
            );
        if (!is_valid) {
            prlverb(
                "[%s] %d: !ini_get_string(FlashType)\n", 
                d->desc, i
                );
            break;
        }        
        prlverb("[%s] %d: %s\n", d->desc, i, fn);

        /* is supported flash ? */
        ft = evaluate_flash_type(fn);
        vftrap(ft != FT_UNKNOWN);
        
        ini_flashid = ini_get_hex_or_default(
            ini_file, fn, "FlashID", 0
            ); 
        vftrap(ini_flashid);
        
        ini_readid  = ini_get_hex_or_default(
            ini_file, fn, "ReadID" , 0
            );
        vftrap(ini_readid);
        
        iflash.ft_id_len = spi_set_lsb_id(
            1, ini_flashid, iflash.ft_id
            );
        iflash.read_id_len = spi_set_lsb_id(
            1, ini_readid, iflash.read_id
            );        
        
        host_flashid = spi_read_id(d);       

        prlverb(
                "[%s] %d: ifid(%.8x) irid(%.8x)"\
                "ifid_len(%d) irid_len(%d) hfid(%.8x)\n", 
                d->desc, i, ini_flashid, ini_readid,
                iflash.ft_id_len, iflash.read_id_len,
                host_flashid
                );
        
        if (!host_flashid) {
            prlverb(
                "[%s] %d: !host_flashid\n", d->desc, i
                );
            continue;
        }
            
        spi_set_lsb_id(0, host_flashid, arr_host_flashid);  

        is_valid = memcmp(
            iflash.ft_id, arr_host_flashid, iflash.ft_id_len
            ) ? 0 : 1;        
        if (!is_valid) {
            prlverb(
                "[%s] %d: irid(%.8x) != hrid(%.8x) len(%d)\n", 
                d->desc, i, 
                *((u32*)iflash.ft_id), *((u32*)arr_host_flashid), 
                iflash.ft_id_len
                );
            continue;
        }
                    
        iflash.type = ft;
        strcpy(iflash.name, fn);
        
        iflash.write_enable  = (u8)ini_get_hex_or_default(ini_file, fn, "WriteEnable", 0x06);
        iflash.write_disable = 0x04; 
        iflash.write_status  = (u8)ini_get_hex_or_default(ini_file, fn, "WriteStatus", 0x01);
        iflash.chip_erase    = (u8)ini_get_hex_or_default(ini_file, fn, "ChipErase", 0x60);
        iflash.read_data     = (u8)ini_get_hex_or_default(ini_file, fn, "ReadData", 0x03);
        iflash.read_status   = (u8)ini_get_hex_or_default(ini_file, fn, "ReadStatus", 0x05);
        iflash.page_program  = (u8)ini_get_hex_or_default(ini_file, fn, "PageProgram", 0x02);
        iflash.clk_rate      = (u8)ini_get_hex_or_default(ini_file, fn, "ClockRate", 0x25);
        iflash.page_size     = (u16)ini_get_hex_or_default(ini_file, fn, "PageSize", 0x100);

        prlinfo("FlashType[%d] = %s\n", iflash.type, iflash.name);
        prlinfo(" clk_rate     = 0x%x\n", iflash.clk_rate);
        prlinfo(" write_enable   = %02X\n", iflash.write_enable );
        prlinfo(" write_disable  = %02X\n", iflash.write_disable );
        prlinfo(" write_status   = %02X\n", iflash.write_status);
        prlinfo(" chip_erase     = %02X\n", iflash.chip_erase);
        prlinfo(" read_data      = %02X\n", iflash.read_data );
        prlinfo(" read_status    = %02X\n", iflash.read_status);
        prlinfo(" page_program   = %02X\n", iflash.page_program);
        prlinfo(" page_size      = %04X\n", iflash.page_size);

        return RET_SUCCESS;                
    }    

    /*
    // Try default flash(MX25L512) command to program flash
    iflash.type = FT_UNKNOWN;
    strcpy(iflash.name, "Unknown");
    
    iflash.write_enable  = 0x06;
    iflash.write_disable = 0x04; 
    iflash.write_status  = 0x01;
    iflash.chip_erase    = 0x60;
    iflash.read_data     = 0x03;
    iflash.read_status   = 0x05;
    iflash.page_program  = 0x02;
    iflash.clk_rate      = 0x32;
    iflash.page_size     = 0x100;
    
    prlwarn(
        "[%s] << can't identify flash, "\
        "try default flash configuration (MX25L512)\n",
        d->desc
        );
    */
    
    return RET_NOT_SUPPORTED;
}

static int load_fw_from_file(
    char* name
    )
{
    FILE *hfile;
    long i, curpos;
    size_t nread;

    prlverb(">> %s\n", name);
    
    hfile = fopen(name, "rb"); 
    if (!hfile) {
        prlerr("cannot open %s\n", name);  
        return RET_NO_SUCH_FILE;
    }

    /* */
    curpos = ftell(hfile);
    fseek(hfile, 0, SEEK_END);
    fw_file_size = ftell(hfile);
    fseek(hfile, curpos, SEEK_SET);
       
    if (fw_file_size > FW_FILE_SIZE) {
        prlerr(
            "incorrect fize size (%s:%d > %d)\n", 
            name, fw_file_size, FW_FILE_SIZE
            );  
        return RET_UNSUCCESSFUL;
    }

    /* copy fw content from file to memory */
    nread = fread(fw_file_buf, fw_file_size, 1, hfile);
    vftrap(nread == 1);

    fw_file_buf_dword = (u32*)fw_file_buf;
    fw_file_size_dword = (fw_file_size / 4) + 
        ((fw_file_size % 4) ? 1 : 0);
     
    fclose(hfile);

    /* from big endian (file) to the corresponding host endian */
    for (i = 0; i < fw_file_size_dword; i++) {
        fw_file_buf_dword[i] = be32toh(fw_file_buf_dword[i]);
    }
   
   prlverb(
        "<< nread(%zd) fw_file_buf(%p) fw_file_size(%d)"\
        "fw_file_buf_dword(%p) fw_file_size_dword(%d)\n",
        nread, fw_file_buf, fw_file_size, 
        fw_file_buf_dword, fw_file_size_dword
        );

   return RET_SUCCESS; 
}

static int op_write_fw(    
    struct vli_host *d
    )
{
    int ret;
    u32 i, ndw_per_page;

    prlverb("[%s] >>\n", d->desc);

    do {        
        
        /* initialize spi */
        ret = spi_init(d);  
        if (ret_fail(ret)) {
            prtrace("%s: can't initialize SPI\n", d->desc);
            break;
        }
        
        /* configure flash settings */
        ret = config_flash_info(d);
        if (ret_fail(ret)) {
            prtrace("%s: can't identify flash\n", d->desc);
            break;
        }

        prtrace("%s: writing firmware ...\n", d->desc);
                  
        /* erase rom */   
        ret = spi_erase_flash(d); 
        if (ret_fail(ret)) {
            prlerr(
                "[%s] spi_erase_flash fail(%s)\n", 
                d->desc, str_ret(ret)
                );
            break;
        } 

        ndw_per_page = (iflash.type == FT_MX25L5121E) ? 8 : 64;

        prlinfo("NumDwordPerPage: %d\n", ndw_per_page);            
        
        /* program rom */
        for (i = 0; i < fw_file_size_dword/ndw_per_page; i++) {
            ret = spi_program_flash(
                d,                
                &(fw_file_buf_dword[i * ndw_per_page]), 
                i * ndw_per_page * 4, 
                ndw_per_page
                );
            if (ret_fail(ret)) {
                prlerr(
                    "[%s] spi_program_flash fail(%s)\n", 
                    d->desc, str_ret(ret)
                    );
                break;
            } 
        }
        
        if (fw_file_size_dword > i * ndw_per_page) {
            ret = spi_program_flash(
                d,              
                &(fw_file_buf_dword[i * ndw_per_page]),
                i * ndw_per_page * 4,
                fw_file_size_dword - (i * ndw_per_page)
                );
            if (ret_fail(ret)) {
                prlerr(
                    "[%s] spi_program_flash fail(%s)\n", 
                    d->desc, str_ret(ret)
                    );
                break;
            } 
        }

        /* read spi data back to compare */
        ret = spi_read_data(
            d, 0, fw_file_size_dword, fw_file_buf_dword, true
            );
        if (ret_fail(ret)) {
            prlerr(
                "[%s] spi_read_data fail(%s)\n", 
                d->desc, str_ret(ret)
                );
            break;
        } 
        
        ret = spi_is_device_busy(d);  
        if (ret_fail(ret)) {
            prlerr(
                "[%s] spi_is_device_busy fail(%s)\n", 
                d->desc, str_ret(ret)
                );
            break;
        } 
        
        spi_disable_slow_cmd(d); 
        
    } while (false);
        
    prtrace(
        "%s: write firmware(%s) to host %s%s",
        d->desc, fw_file_name, ret_ok(ret) ? "success" : "fail",
        ret_ok(ret) ? ", please reboot system\n" : "\n"
        );
    
    return ret;
}

static int op_read_fw(    
    struct vli_host *d
    )
{
    int ret;   
    struct pci_dev *pdev;
    u32 idw, ndw, nwrite;     
    FILE *hfile;
    char file_name[64];
    
    prlverb("[%s] >>\n", d->desc);

    pdev = d->pdev;
    vftrap(pdev);

    do {
        
        /* initialize spi */
        ret = spi_init(d);  
        if (ret_fail(ret)) {
            prtrace("%s: can't initialize SPI\n", d->desc);
            break;
        }
        
        /* configure flash settings */
        ret = config_flash_info(d);
        if (ret_fail(ret)) {
            prtrace("%s: can't identify flash\n", d->desc);
            break;
        }
                
        /* read firmware image from SPI flash */ 
        prtrace("%s: reading firmware ...\n", d->desc);
   
        ndw = 0x7FF0;
        
        ret = spi_read_data(d, 0, ndw, fw_file_buf_dword, false);
        if (ret_fail(ret)) {
            prlverb(
                "[%s] spi_read_data fail(%s)\n", d->desc, str_ret(ret)
                );
            break;
        }
        
        ret = spi_is_device_busy(d);
        if (ret_fail(ret)) {
            prlverb(
                "[%s] spi_is_device_busy fail(%s)\n", 
                d->desc, str_ret(ret)
                );
            break;
        }

        /* convert bigger endian data to host's endian data */
        for (idw = 0; idw < ndw; idw++) {        
            fw_file_buf_dword[idw] = be32toh(fw_file_buf_dword[idw]);
        }
           
        /* write buf content to file */            
        sprintf(
            file_name, "fw%08x_%02x%02x%02x.bin", 
            spi_get_fw_version(d), pdev->bus, pdev->dev, pdev->func
            );
        hfile = fopen(file_name, "wb");
        if (!hfile) {
            prlerr("[%s] !fopen(%s)\n", d->desc, file_name);                
            ret = RET_NO_SUCH_FILE;
            break;
        }
            
        nwrite = fwrite(fw_file_buf, 1, ndw * 4, hfile);
        if (nwrite != (ndw * 4)) { 
            
            prlerr(
                "[%s] write buf to %s incompletely (%d < %d)\n", 
                d->desc, file_name, nwrite, (ndw * 4)
                );
            
            ret = RET_UNSUCCESSFUL;
            break;
        }

    } while (false);

    prtrace(
        "%s: read firmware to %s %s\n",
        d->desc, file_name, ret_ok(ret) ? "success" : "fail"
        );
    
    return ret;
}

static int op_get_fw_version(
    struct vli_host *d
    )
{
    prtrace(
        "%s: firmware version is %.8X\n", 
        d->desc, spi_get_fw_version(d)
        );

    return RET_SUCCESS;
}

static int run_op_on_host(
    struct vli_host *d,
    u32 option
    )
{
    int ret;
    u32 action;
   
    prlverb("[%s] >> option(%X)\n", d->desc, option);

    /* enable control of internal private register to r/w firmware */
    spi_acquire_access(d);
       
    action = option & OPTION_MASK_ACTION;
    switch (action) {
            
    case OPTION_GET_FW_VERSION: {    
        ret = op_get_fw_version(d);
    } break;

    case OPTION_READ_FW: {
        ret = op_read_fw(d);
    } break;

    case OPTION_WRITE_FW: {
        ret = op_write_fw(d);
    } break;


    default: {
        vftrap(false);
        ret = RET_INVALID_PARAMETER;
    }

    }

    /* operation done, disable access on private registers */
    spi_release_access(d);
    
    return ret;
}

static void run_op_on_hosts(
    u32 option
    )
{
    struct vli_host *d;

    for (d = first_host; d; d = d->next) {    
        run_op_on_host(d, option);        
    }
}

static struct vli_host* scan_host(
    struct pci_dev *pdev
    )
{
    struct vli_host *d;

    prlverb(
        "[%p] >> %04x:%02x:%02x.%02x-%04x:%04x\n",
        pdev, 
        pdev->domain, pdev->bus, pdev->dev, pdev->func, 
        pdev->vendor_id, pdev->device_id
        );

    if (!pci_filter_match(&filter, pdev)) {
        prlverb("[%p] << !pci_filter_match\n", pdev);
        return NULL;
    }

    d = malloc(sizeof(struct vli_host));
    if (!d) {
        prlerr("[%p] << !malloc(vli_host)\n", pdev);
        return NULL;
    }
    
    memset(d, 0, sizeof(*d));
    snprintf(
        d->desc, sizeof(d->desc), "%04x:%02x:%02x.%02x-%04x:%04x",
        pdev->domain, pdev->bus, pdev->dev, pdev->func, 
        pdev->vendor_id, pdev->device_id
        );
    
    d->pdev = pdev;
    d->config_cached = d->config_bufsize = 64;
    d->config = malloc(64);
    d->present = malloc(64);
    memset(d->present, 1, 64);
    
    if (!pci_read_block(pdev, 0, d->config, 64)) {        
        prlerr("[%p] !pci_read_block\n", pdev);
        free(d);
        return NULL;
    }

    pci_setup_cache(pdev, d->config, d->config_cached);
    pci_fill_info(pdev, PCI_FILL_IDENT | PCI_FILL_CLASS);

    prlverb("[%p] << %s\n", pdev, d->desc);

    return d;
}

static void scan_hosts(
    void
    )
{
    struct vli_host *d;
    struct pci_dev *pdev;

    pci_scan_bus(pacc);
    
    for (pdev = pacc->devices; pdev; pdev = pdev->next) {
        if (d = scan_host(pdev)) {
            d->next = first_host;
            first_host = d;
        }
    }
}

static void cleanup_hosts(
    void
    )
{
    struct vli_host *d, *f;

    d = first_host;
    while (d) {
        f = d;
        d = d->next;
        free(f);
    }
    
    first_host = NULL;        
}


static u32 parse_opt(
    int argc, 
    char **argv
    )
{    
    u32 option, action;
    char *msg;
    int found_opt;
    
    prlverb(">>\n");

    if (argc <= 1) {   
        /* no option, use default for GET_FW action */    
        option = OPTION_GET_FW_VERSION;        
        goto Finish;
    }

    option = 0;        
    while (1) {

        found_opt = getopt(argc, argv, getopt_options);
        prlverb("%c(%d), %s\n", found_opt, found_opt, optarg ? optarg : "");

        switch (found_opt) {

        case -1: {        
        } goto Finish;

        case 'p':
        case 'l': { /* pr level setting */

            int level;
            
            level = atoi(optarg);
            if ((level >= prl_none) && (level <= prl_verbose)) {
                if (found_opt == 'p') {
                    prlevel_std = level;    
                }
                else {
                    prlevel_log = level;    
                }
            }
            else {
                prtrace(
                    "invalid option argument(%s) -- '%c'\n", 
                    optarg, found_opt
                    );
                goto Fail;
            }
            
        } break;        

        case 'e': { /* config edge setting */

            int edge;

            /* confiure edge setting from user 
             * Tx_NEG: Bit[10] 0x00000400 Rx_NEG: Bit[9]  0x00000200 
             */                
            vftrap(TEST_FLAGS(spi_ctrl_edge, 0x00000600));
    
            edge = atoi(optarg);
            if (edge) { /* positive trigger */
                CLEAR_FLAG(spi_ctrl_edge, 0x00000600);
            } 
            
            prlverb(
                "edge(%s) spi_ctrl_edge(%.8x)\n", 
                edge ? "pos" : "neg", spi_ctrl_edge
                );

        } break;

        case 'd': { /* select device by id */
            
            prlverb("selected ID(%s)\n", optarg);

            if (msg = pci_filter_parse_id(&filter, optarg)) {
                prtrace(
                    "invalid option argument(%s) -- '%c' (cannot parse id)\n", 
                    optarg, found_opt
                    );             
                goto Fail;
            }
            
            SET_FLAG(option, OPTION_FILTER_ID);   
           
        } break;
        
        case 's': { /* select device by location */
            
            prlverb("selected location(%s)\n", optarg);

            if (msg = pci_filter_parse_slot(&filter, optarg)) {
                prtrace(
                    "invalid option argument(%s) -- '%c' (cannot parse slot)\n", 
                    optarg, found_opt
                    );              
                goto Fail;
            }
            
            SET_FLAG(option, OPTION_FILTER_SLOT);        
     
        } break;             
        
        case 'w': { /* write fw to vl805 */       

            strncpy(fw_file_name, optarg, sizeof(fw_file_name));                        
            load_fw_from_file(fw_file_name);        
            
            SET_FLAG(option, OPTION_WRITE_FW);   
                 
        } break;

        case 'r': { /* read fw from vl805 */
            SET_FLAG(option, OPTION_READ_FW);  
        } break;  

        case 'v': { /* get fw version */
            SET_FLAG(option, OPTION_GET_FW_VERSION);  
        } break;             

        default: {                       
            goto Fail;          
        };

        }                      
    }

Fail:
    /* 0: represent fail */
    prtrace(help_msg, pacc->id_file_name);  
    return 0;

Finish:
    
    /* use default id if user doesn't specify host */
    if (!TEST_FLAG(option, OPTION_MASK_FILTER)) {
        if (msg = pci_filter_parse_id(&filter, pci_filter_id)) {
            prtrace("cannot parse default id (%s)\n", pci_filter_id);                        
            goto Fail;
        }
    }

    /* is valid action? */
    if (!TEST_FLAG(option, OPTION_MASK_ACTION)) {
        SET_FLAG(option, OPTION_GET_FW_VERSION);
    }
    
    action = option & OPTION_MASK_ACTION;
    if ((action != OPTION_WRITE_FW) &&
        (action != OPTION_READ_FW) && 
        (action != OPTION_GET_FW_VERSION)) {
        prtrace(
            "invalid option (multiple actions %x)\n", option
            );
        goto Fail;
    }  

    /* success: return parsed command option */
    prlverb("<< %.8x\n", option);

    return option;
}

int main(
    int argc, 
    char **argv
    )
{   
    int ret;
    u32 option;
       
    prtrace(
        "\nVLI Host Firmware Update Tool, Built %s %s\n\n", 
        __DATE__, __TIME__
        );

    /* */
    ret = RET_SUCCESS;

    /* */
    prlog_clear(); 

    /* prepare work for pci_lib */
    pacc = pci_alloc();    
    pci_filter_init(pacc, &filter);
      
    /* parse command option */
    option = parse_opt(argc, argv);
    if (!option) {        
        ret = RET_INVALID_PARAMETER;
        goto Finish;
    }

    /* init pci_lib */
    pci_init(pacc);

    /* find out vli hosts */
    scan_hosts();

    /* do action specified by user on found vli hosts */
    run_op_on_hosts(option);

    /* corresponding to pci_init(), do cleanup work */
    pci_cleanup(pacc);

    /* corresponding to scan_hosts(), do cleanup work */
    cleanup_hosts();

Finish:

    prtrace("\n\n");

    return ret;
}


