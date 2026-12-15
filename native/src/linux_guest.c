/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "kernel.h"
#include "auth.h"
#include "guest.h"
#include "guest_slice.h"
#include "guest_memory.h"
#include "linux_guest.h"
#include "guest_devices.h"
#include "mnfs.h"
#include "net.h"
#include "usb_platform.h"
extern const unsigned char linux_image_start[],linux_image_end[],linux_dtb_start[],linux_dtb_end[];
extern const unsigned char linux_root_start[],linux_root_end[];
static struct guest vm;
static struct guest_devices devices;
static struct {struct mnfs *volume;char path[96];} storage;
static struct {uint64_t read_calls,write_calls,read_bytes,write_bytes,io_ms,run_ms,errors;} stats;
static bool graphical;
static bool pointer_pending,pointer_pressed;
static unsigned pointer_x,pointer_y;
static struct guest_memory memory;
static uint64_t requested_mib, active_mib;
static uint32_t memory_owner=UINT32_MAX;
static uint8_t dtb[GUEST_DTB_SIZE];
static bool running, paused, confirming, shell_ready;
static bool shutting_down, restart_after_shutdown;
static void (*shutdown_output)(const char *);
static uint32_t owner=UINT32_MAX;
static unsigned requested_app, prompt_match;
static uint64_t host_tick;
static const char *queued_command;
static char desktop_id[128], desktop_command[256];
static char package_target[256], package_command[256];
#define GUI_COMMAND(command) "(" command " > /tmp/mnos-gui.log 2>&1 || tail -n 8 /tmp/mnos-gui.log) &"
static const struct { const char *id, *name, *command; bool graphical; } apps[] = {
    {"terminal", "Linux 终端", NULL, false},
    {"files", "Linux 文件列表", "ls -la /", false},
    {"processes", "Linux 进程", "ps", false},
    {"system", "Linux 系统信息", "uname -a; free -m", false},
    {"commands", "Linux 命令目录", "help", false},
    {"desktop", "Linux 图形桌面", GUI_COMMAND("mnos-gui desktop"), true},
    {"packages", "APT 软件管理", "apt list --installed", false},
    {"applications", "Linux 应用中心", GUI_COMMAND("mnos-gui show"), true},
    {"browser", "Firefox ESR", GUI_COMMAND("mnos-gui open firefox-esr.desktop"), true},
    {"file-manager", "Linux 文件管理器", GUI_COMMAND("mnos-gui open thunar.desktop"), true},
    {"editor", "Linux 图形编辑器", GUI_COMMAND("mnos-gui open org.xfce.mousepad.desktop"), true}
};
#undef GUI_COMMAND
#define DESKTOP_REQUEST ARRAY_SIZE(apps)
#define PACKAGE_REQUEST (ARRAY_SIZE(apps)+1)
static bool installed_desktop_id(const char *id) {
    size_t n=strlen(id);
    if(n<=8||n>=sizeof desktop_id||strcmp(id+n-8,".desktop"))return false;
    /* Desktop IDs, not file paths or shell programs. Only this literal
     * allowlist reaches the guest shell; quotes and expansions are rejected. */
    for(size_t i=0;i<n;i++) {
        unsigned char c=(unsigned char)id[i];
        bool alnum=(c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9');
        if(!alnum&&(i==0||(c!='.'&&c!='-'&&c!='_')))return false;
    }
    return true;
}
static void select_desktop(const char *id) {
    static const char prefix[]="(mnos-gui open '", suffix[]="' > /tmp/mnos-gui.log 2>&1 || tail -n 8 /tmp/mnos-gui.log) &";
    _Static_assert(sizeof prefix+sizeof desktop_id+sizeof suffix<sizeof desktop_command,
                   "A validated desktop request must fit the guest input ring");
    size_t n=strlen(id), offset=sizeof prefix-1;
    memcpy(desktop_id,id,n+1);
    memcpy(desktop_command,prefix,offset);
    memcpy(desktop_command+offset,id,n);offset+=n;
    memcpy(desktop_command+offset,suffix,sizeof suffix);
}
static bool package_name(const char *target) {
    size_t n=strlen(target);
    if(n<2)return false;
    for(size_t i=0;i<n;i++) {
        unsigned char c=(unsigned char)target[i];
        bool alnum=(c>='a'&&c<='z')||(c>='0'&&c<='9');
        if(!alnum&&(i==0||(c!='+'&&c!='-'&&c!='.')))return false;
    }
    return true;
}
/* There is no shared native/Linux pathname namespace. This constructs one
 * literal guest argument; package validation and APT transactions stay inside
 * the guest. No ELF rewriting or privileged native filesystem access occurs. */
static bool package_request(const char *target,bool inspect,void (*out)(const char *));
static bool disk_read(void *context,uint64_t offset,void *out,size_t n) {
    (void)context;size_t got=0;uint64_t before=usb_millis();
    bool ok=!mnfs_read(storage.volume,storage.path,offset,out,n,&got)&&got==n;
    stats.read_calls++;stats.read_bytes+=got;stats.io_ms+=usb_millis()-before;if(!ok)stats.errors++;
    return ok;
}
static bool disk_write(void *context,uint64_t offset,const void *data,size_t n) {
    (void)context;uint64_t before=usb_millis();
    bool ok=!mnfs_write(storage.volume,storage.path,offset,data,n);
    stats.write_calls++;if(ok)stats.write_bytes+=n;stats.io_ms+=usb_millis()-before;if(!ok)stats.errors++;
    return ok;
}
static bool disk_sync(void *context) {
    (void)context;uint64_t before=usb_millis();
    bool ok=storage.volume->io.flush(storage.volume->io.context);
    stats.io_ms+=usb_millis()-before;if(!ok)stats.errors++;return ok;
}
static int receive(void *context,void *data,size_t n){(void)context;return net_receive(data,n);}
static int transmit(void *context,const void *data,size_t n){(void)context;return net_transmit(data,n);}
static bool storage_open(void (*out)(const char *)) {
    const char *disk="/disk";struct mnfs *f=files_volume(&disk);struct mnfs_stat st;
    if(!f){out("Linux storage is temporary: install mnOS to a writable disk to keep packages.");return true;}
    if(!f->writable){out("Linux data disk is locked. Unlock the installed volume before starting.");return false;}
    if(auth_admin())memcpy(storage.path,"/root/linux-data.img",21);
    else {const char *name=auth_name();size_t n=strlen(name);if(n>64)return false;
        memcpy(storage.path,"/home/",6);memcpy(storage.path+6,name,n);memcpy(storage.path+6+n,"/linux-data.img",16);}
    if(!auth_path(storage.path,true)){out("Linux storage access denied.");return false;}
    int error=mnfs_stat(f,storage.path,&st);
    if(error==MN_NOENT){error=mnfs_create(f,storage.path,false);if(!error)error=mnfs_truncate(f,storage.path,GUEST_DISK_BYTES);}
    else if(!error&&(st.directory||st.size!=GUEST_DISK_BYTES))error=MN_INVALID;
    if(error){out("Unable to open the private Linux data disk; refusing to overwrite it.");return false;}
    storage.volume=f;devices.disk_read=disk_read;devices.disk_write=disk_write;devices.disk_sync=disk_sync;
    out("Linux packages and files persist in your private 8 GiB sparse disk.");
    return true;
}
static char screen[128][321];
static unsigned first_line,line_count=1,column,used,escape,utf_count,utf_need;
static unsigned char utf[4];
static unsigned char keys[256];
static unsigned key_read,key_write;
static const char *state="Disabled / Linux simulation is off by default";
static uint64_t guest_page_allocate(void) {
    /* Other host tasks can consume RAM after the guest starts. Retain the
     * reserve at each allocation, not only when choosing its initial budget. */
    return pages_free() > (32u*1024u*1024u)/PAGE ? page_try_alloc() : 0;
}
static char *row_at(unsigned line) {
    return screen[(first_line+line)%ARRAY_SIZE(screen)];
}
static void newline(void) {
    if(line_count<ARRAY_SIZE(screen))line_count++;
    else first_line=(first_line+1)%ARRAY_SIZE(screen);
    /* Reuse one row even for long apt output. Clear the previous tail too. */
    memset(row_at(line_count-1),0,sizeof screen[0]);
    column=used=0;
}
static void append(const unsigned char *s,unsigned n,unsigned cells) {
    if(column+cells>72||used+n>=sizeof screen[0])newline();
    char *line=row_at(line_count-1);
    /* A CR resets the cursor. Delay clearing until output actually replaces
     * the line, preserving CRLF and erasing remnants of longer progress text. */
    if(!used&&line[0])memset(line,0,sizeof screen[0]);
    memcpy(line+used,s,n);used+=n;column+=cells;
    line[used]=0;
}
/* Decode a complete sequence from the UART or the already-validated row. */
static uint32_t codepoint(const unsigned char *bytes,unsigned n) {
    if(n==1)return bytes[0];
    uint32_t cp=bytes[0]&(n==2?31:n==3?15:7);
    for(unsigned i=1;i<n;i++)cp=(cp<<6)|(bytes[i]&63);
    return cp;
}
static unsigned cell_width(uint32_t cp){return cp>=0x1100?2:1;}
static void output(void *unused,unsigned char c) {
    (void)unused;
    char text[2]={(char)c,0};log_write(text);
    /* Queue an app only after the real guest shell is ready. This marker is
     * guest I/O, never authorization to start a host or guest environment. */
    static const char prompt[]="linux-guest# ";
    if(c==(unsigned char)prompt[prompt_match]) {
        if(++prompt_match==sizeof prompt-1){shell_ready=true;prompt_match=0;}
    } else prompt_match=c==(unsigned char)prompt[0]?1:0;
    /* TERM=dumb guest. Strip control sequences, never interpret guest text as
     * host commands or feed it to the account/installer input path. */
    if(escape){if(c>=0x40&&c<=0x7e&&c!='[')escape=0;return;}
    if(c==27){escape=1;return;}
    if(utf_need) {
        if((c&0xc0)==0x80) {
            utf[utf_count++]=c;
            if(utf_count==utf_need) {
                uint32_t cp=codepoint(utf,utf_need);
                bool valid=(utf_need!=2||cp>=128)&&(utf_need!=3||cp>=2048)&&(utf_need!=4||cp>=65536)&&cp<=0x10ffff&&!(cp>=0xd800&&cp<=0xdfff);
                if(valid)append(utf,utf_need,cell_width(cp));
                else append((const unsigned char *)"?",1,1);
                utf_need=utf_count=0;
            }
            return;
        }
        utf_need=utf_count=0;append((const unsigned char *)"?",1,1);
    }
    if(c>=0xc2&&c<=0xf4){utf[0]=c;utf_count=1;utf_need=c<0xe0?2:c<0xf0?3:4;return;}
    if(c=='\n'){newline();return;}
    if(c=='\r'){column=used=0;return;}
    if(c=='\b'||c==127){
        if(used){
            unsigned char *line=(unsigned char *)row_at(line_count-1);
            unsigned end=used;
            do{used--;}while(used&&(line[used]&0xc0)==0x80);
            unsigned cells=cell_width(codepoint(line+used,end-used));
            column=column>=cells?column-cells:0;
            memset(line+used,0,end-used);
        }
        return;
    }
    if(c=='\t'){do {append((const unsigned char *)" ",1,1);}while(column%8);return;}
    if(c<32||c>126)return;
    append(&c,1,1);
}
static int input(void *unused) {
    (void)unused;if(key_read==key_write)return -1;
    unsigned char c=keys[key_read];keys[key_read]=0;key_read=(key_read+1)%sizeof keys;return c;
}
static void pointer_flush(void) {
    if(!pointer_pending||(devices.tail+128-devices.head-1)%128<4)return;
    guest_device_input(&devices,3,0,(int32_t)pointer_x);
    guest_device_input(&devices,3,1,(int32_t)pointer_y);
    guest_device_input(&devices,1,272,pointer_pressed?1:0);
    guest_device_input(&devices,0,0,0);pointer_pending=false;
}
static void graphical_key(unsigned char c) {
    static const unsigned letters[]={30,48,46,32,18,33,34,35,23,36,37,38,50,49,24,25,16,19,31,20,22,47,17,45,21,44};
    static const char plain[]="1234567890-=[];'`,./\\",shifted[]="!@#$%^&*()_+{}:\"~<>?|";
    static const unsigned codes[]={2,3,4,5,6,7,8,9,10,11,12,13,26,27,39,40,41,51,52,53,43};
    unsigned code=0;bool shift=c>='A'&&c<='Z',control=false;
    if(c>='a'&&c<='z')code=letters[c-'a'];else if(shift)code=letters[c-'A'];
    else if(c=='\n'||c=='\r')code=28;else if(c=='\t')code=15;else if(c=='\b'||c==127)code=14;
    else if(c==' ')code=57;else if(c==27)code=1;
    else if(c>=0x90&&c<=0x93){const unsigned arrows[]={105,106,103,108};code=arrows[c-0x90];}
    else if(c>=1&&c<=26){code=letters[c-1];control=true;}
    else for(unsigned i=0;i<sizeof codes/sizeof *codes;i++){if(c==(unsigned char)plain[i]){code=codes[i];break;}if(c==(unsigned char)shifted[i]){code=codes[i];shift=true;break;}}
    if(!code)return;
    /* Reserve the whole press/release sequence, including modifiers. Never
     * leave a key held because the ring filled between its two transitions. */
    unsigned needed=4+(shift?2:0)+(control?2:0);
    if((devices.tail+128-devices.head-1)%128<needed)return;
    if(shift)guest_device_input(&devices,1,42,1);if(control)guest_device_input(&devices,1,29,1);
    guest_device_input(&devices,1,code,1);guest_device_input(&devices,0,0,0);
    guest_device_input(&devices,1,code,0);if(shift)guest_device_input(&devices,1,42,0);if(control)guest_device_input(&devices,1,29,0);
    guest_device_input(&devices,0,0,0);
}
static void console_key(unsigned char c) {
    if(!running||paused||queued_command||!auth_logged_in()||owner!=auth_uid())return;
    if(c=='\r')c='\n';
    /* Linux's UART terminal accepts UTF-8 bytes. Do not drop continuation
     * bytes from literal package paths or pasted text. */
    shell_ready=false;
    unsigned next=(key_write+1)%sizeof keys;
    if(next!=key_read){keys[key_write]=c;key_write=next;}
}
void linux_guest_key(unsigned char c) {
    if(!running||paused||shutting_down||queued_command||!auth_logged_in()||owner!=auth_uid())return;
    if(graphical)graphical_key(c);else console_key(c);
}
void linux_guest_clear(void) {
    running=paused=confirming=shell_ready=false;key_read=key_write=prompt_match=0;
    shutting_down=restart_after_shutdown=false;shutdown_output=NULL;
    queued_command=NULL;requested_app=0;owner=UINT32_MAX;
    memset(desktop_id,0,sizeof desktop_id);memset(desktop_command,0,sizeof desktop_command);
    memset(package_target,0,sizeof package_target);memset(package_command,0,sizeof package_command);
    auth_wipe(keys,sizeof keys);auth_wipe(utf,sizeof utf);auth_wipe(screen,sizeof screen);
    line_count=1;first_line=column=used=escape=utf_count=utf_need=0;
    /* Return every private page to the host after wiping it, including the
     * sparse page tables. Stopping a guest no longer retains a 64 MiB buffer. */
    net_stop();memset(&devices,0,sizeof devices);memset(&storage,0,sizeof storage);graphical=false;
    pointer_pending=pointer_pressed=false;pointer_x=pointer_y=0;
    guest_memory_clear(&memory);active_mib=0;
    memset(&vm,0,sizeof vm);state="Stopped / guest RAM cleared";
    memset(&stats,0,sizeof stats);
}
static bool session(void) {
    if(memory_owner!=auth_uid()||!auth_logged_in()){requested_mib=0;memory_owner=UINT32_MAX;}
    if(owner!=UINT32_MAX && (!auth_logged_in()||owner!=auth_uid()))linux_guest_clear();
    return auth_logged_in();
}
/* Guest-free and guest-enabled images use the same host code. Their linker
 * symbols, including the zero-length ranges in guest-image.S, describe what
 * is actually present. Query them without touching user session state. */
bool linux_guest_available(void) {
    return (uintptr_t)linux_image_end > (uintptr_t)linux_image_start &&
           (uintptr_t)linux_dtb_end > (uintptr_t)linux_dtb_start &&
           (uintptr_t)linux_root_end > (uintptr_t)linux_root_start;
}
static bool guest_access(void (*out)(const char *)) {
    if (!session()) {
        out("Sign in to manage your Linux guest.");
        return false;
    }
    if (!linux_guest_available()) {
        out(linux_guest_status());
        out("For Debian and APT, use the native ISO with Linux apps.");
        return false;
    }
    return true;
}
bool linux_guest_enabled(void){session();return running;}
bool linux_guest_prompting(void){session();return confirming;}
bool linux_guest_shutdown_pending(void){session();return shutting_down;}
bool linux_guest_storage_busy(const struct mnfs *volume,const char *local_path) {
    /* Filesystem queries must not call session(): a query during account
     * transition must not clear guest RAM or release its disk as a side effect. */
    if(!running||!storage.volume||volume!=storage.volume||!local_path||local_path[0]!='/')return false;
    size_t n=strlen(local_path),stored=strlen(storage.path);
    while(n>1&&local_path[n-1]=='/')n--;
    return n==1||(n<=stored&&!strncmp(local_path,storage.path,n)&&(n==stored||storage.path[n]=='/'));
}
const char *linux_guest_requested_app(void){return requested_app<ARRAY_SIZE(apps)?apps[requested_app].name:
    requested_app==DESKTOP_REQUEST?desktop_id:package_target;}
static bool start(void (*out)(const char *)) {
    size_t image_size=(size_t)(linux_image_end-linux_image_start);
    size_t dtb_size=(size_t)(linux_dtb_end-linux_dtb_start);
    if(!linux_guest_available()){out(linux_guest_status());return false;}
    if(image_size>GUEST_DTB-GUEST_LOAD||dtb_size>sizeof dtb){out("Invalid bundled Linux image extent.");return false;}
    linux_guest_clear();
    uint64_t free=pages_free(), reserve=(32u*1024u*1024u)/PAGE;
    if(free<=reserve+GUEST_MIN_RAM/PAGE){out("At least 160 MiB free host RAM is required.");return false;}
    uint64_t available=(free-reserve)/(1024u*1024u/PAGE);
    uint64_t size=requested_mib?requested_mib:available/2;
    if(!requested_mib){if(size>1024)size=1024;if(size<GUEST_MIN_MIB)size=GUEST_MIN_MIB;}
    if(size>available){out("Requested guest RAM exceeds available host memory. Stop the guest and choose a smaller limit.");return false;}
    memory=(struct guest_memory){.bytes=size*1024u*1024u,.budget=free-reserve,.allocate=guest_page_allocate,.pointer=phys_pointer,.release=page_free};
    memcpy(dtb,linux_dtb_start,dtb_size);
    if(!guest_dtb_memory(dtb,dtb_size,memory.bytes)){out("Bundled Linux memory map is invalid.");return false;}
    if(!guest_memory_page(&memory,0)){linux_guest_clear();out("Unable to allocate private Linux pages.");return false;}
    guest_init(&vm,NULL,(size_t)memory.bytes);vm.ram_page=guest_memory_page;vm.ram_context=&memory;vm.input=input;vm.output=output;
    devices.root=linux_root_start;devices.root_size=(size_t)(linux_root_end-linux_root_start);
    devices.random=arch_random;devices.clock=arch_time;
    if(!storage_open(out)){linux_guest_clear();return false;}
    if(net_start(devices.mac)){devices.receive=receive;devices.transmit=transmit;out("Linux Ethernet device ready; the guest obtains its network address by DHCP.");}
    else out("No supported VirtIO network device: APT is available, but online downloads need a network device.");
    vm.device=guest_device_call;vm.opaque=&devices;
    active_mib=size;
    if(!guest_copy(&vm,GUEST_BASE+GUEST_LOAD,linux_image_start,image_size)||
       !guest_copy(&vm,GUEST_BASE+GUEST_DTB,dtb,dtb_size)) {
        linux_guest_clear();out("Unable to load Linux guest; memory cleared.");return false;
    }
    owner=auth_uid();running=true;vm.yield_on_idle=1;vm.external_time=1;host_tick=usb_millis();
    state="Running / Linux in original RV64 interpreter";
    out("Starting Linux guest / private RAM limit in MiB:");char amount[32];number(amount,active_mib);out(amount);
    out("One software CPU. Physical pages are allocated as used and returned on stop.");
    out("Debian riscv64: APT and X11 framebuffer applications. Guest root is not host root.");
    log_write("LINUX GUEST: start / original mnOS host / " MNOS_ARCH "\n");return true;
}
static void queue_app(unsigned app,void (*out)(const char *)) {
    graphical=app<ARRAY_SIZE(apps)?apps[app].graphical:app==DESKTOP_REQUEST;
    queued_command=app<ARRAY_SIZE(apps)?apps[app].command:
        app==DESKTOP_REQUEST?desktop_command:package_command;
    if(queued_command)out("Linux app queued; waiting for the guest shell.");
}
static bool package_request(const char *target,bool inspect,void (*out)(const char *)) {
    if(!guest_access(out))return false;
    if(shutting_down){out("Linux shutdown is pending. Wait for power-off before opening another app.");return false;}
    size_t n=strlen(target);
    bool archive=n>4&&!strcmp(target+n-4,".deb");
    if(!n||n>=sizeof package_target||(!archive&&(inspect||!package_name(target)))) {
        out("Usage: linux convert PACKAGE|FILE.deb; linux inspect FILE.deb");
        out("FILE.deb is a path inside your Linux guest, not the native filesystem.");return false;
    }
    char command[sizeof package_command];
    const char *prefix=inspect?"mnos-convert inspect '":archive?"mnos-convert install '":"mnos-convert apt '";
    size_t at=strlen(prefix);memcpy(command,prefix,at);
    for(size_t i=0;i<n;i++) {
        unsigned char c=(unsigned char)target[i];
        if(c<32||c==127){out("Linux package arguments must not contain ASCII control bytes.");return false;}
        const char *escaped=c=='\''?"'\\''":target+i;
        size_t length=c=='\''?4:1;
        /* Reserve the closing quote and UART newline; never truncate input. */
        if(at+length+1>sizeof command-2){out("Linux package request is too long; nothing was sent.");return false;}
        memcpy(command+at,escaped,length);at+=length;
    }
    command[at++]='\'';command[at]=0;
    if(confirming){out("Confirm or cancel the current Linux simulation request first.");return false;}
    if(running&&(queued_command||!shell_ready||key_read!=key_write)) {
        out("Linux shell is busy. Finish or cancel its current command before a package request.");return false;
    }
    memcpy(package_target,target,n+1);memcpy(package_command,command,at+1);
    out("Package handling runs inside Linux. It does not convert Linux binaries to native mnOS programs.");
    if(running) {
        paused=false;state="Running / Linux in original RV64 interpreter";
        queue_app(PACKAGE_REQUEST,out);return true;
    }
    owner=auth_uid();requested_app=PACKAGE_REQUEST;confirming=true;
    state="Disabled / awaiting your confirmation";
    out("是否开启 Linux 模拟？ / Enable Linux simulation?");
    out(package_command);
    out("Enter: enable and open / Esc: cancel. Installation keeps its own confirmation inside Linux.");
    log_write("LINUX SIMULATION: confirmation requested\n");return true;
}
bool linux_guest_open(const char *app,void (*out)(const char *)) {
    if(!guest_access(out))return false;
    if(shutting_down){out("Linux shutdown is pending. Wait for power-off before opening another app.");return false;}
    unsigned i=0;while(i<ARRAY_SIZE(apps)&&strcmp(app,apps[i].id))i++;
    if(i==ARRAY_SIZE(apps)&&!installed_desktop_id(app)) {
        out("Use linux apps for shortcuts, or linux open DESKTOP_ID.desktop for an installed app.");
        out("Desktop IDs use ASCII letters/digits, dot, dash or underscore, up to 127 bytes; no paths or shell syntax.");return false;
    }
    if(confirming){out("Confirm or cancel the current Linux simulation request first.");return false;}
    if(running) {
        if(queued_command){out("A Linux app is already queued. Finish the current command or stop the guest.");return false;}
        if(i==ARRAY_SIZE(apps))select_desktop(app);
        paused=false;state="Running / Linux in original RV64 interpreter";
        queue_app(i,out);return true;
    }
    if(i==ARRAY_SIZE(apps))select_desktop(app);
    owner=auth_uid();requested_app=i;confirming=true;
    state="Disabled / awaiting your confirmation";
    out("是否开启 Linux 模拟？ / Enable Linux simulation?");
    out(linux_guest_requested_app());out("Enter: enable and open / Esc: cancel. Settings can turn it off anytime.");
    log_write("LINUX SIMULATION: confirmation requested\n");return true;
}
bool linux_guest_confirm(bool enable,void (*out)(const char *)) {
    if(!session()||!confirming)return false;
    unsigned app=requested_app;char selected[sizeof package_target],command[sizeof package_command];
    if(app==DESKTOP_REQUEST)memcpy(selected,desktop_id,sizeof desktop_id);
    else if(app==PACKAGE_REQUEST){memcpy(selected,package_target,sizeof selected);memcpy(command,package_command,sizeof command);}
    confirming=false;
    if(!enable){state="Disabled / Linux simulation request cancelled";requested_app=0;
        memset(desktop_id,0,sizeof desktop_id);memset(desktop_command,0,sizeof desktop_command);
        memset(package_target,0,sizeof package_target);memset(package_command,0,sizeof package_command);
        out(state);log_write("LINUX SIMULATION: cancelled\n");return false;}
    state="Disabled / Linux simulation has not started";
    if(!start(out)) {
        /* Missing/invalid bundled payloads can fail before start() reaches
         * linux_guest_clear(); never retain a cancelled transaction target. */
        requested_app=0;
        memset(desktop_id,0,sizeof desktop_id);memset(desktop_command,0,sizeof desktop_command);
        memset(package_target,0,sizeof package_target);memset(package_command,0,sizeof package_command);
        return false;
    }
    if(app==DESKTOP_REQUEST)select_desktop(selected);
    else if(app==PACKAGE_REQUEST){memcpy(package_target,selected,sizeof selected);memcpy(package_command,command,sizeof command);}
    queue_app(app,out);return true;
}
static void shutdown_request(bool restart,bool force,void (*out)(const char *)) {
    if(!running) {
        if(restart)linux_guest_open("terminal",out);
        else {linux_guest_clear();out(state);log_write("LINUX SIMULATION: disabled\n");}
        return;
    }
    if(force) {
        out("WARNING: forced Linux power cut; unsaved files and package changes may be lost.");
        out("警告：强制切断 Linux，未保存的文件和软件包修改可能丢失。");
        linux_guest_clear();log_write("LINUX SIMULATION: forced power cut\n");
        if(restart)start(out);
        else {state="Forced power cut / RAM cleared / disk consistency not guaranteed";out(state);}
        return;
    }
    if(shutting_down){out(state);out("No automatic power cut. Use linux stop --force only if you accept data loss.");return;}
    if(queued_command||!shell_ready||key_read!=key_write) {
        out("Linux shell is busy; shutdown was not sent and guest RAM was retained.");
        out("Finish or cancel the current console command, then retry. Forced power cut: linux stop --force.");
        return;
    }
    out("Save application documents and finish background package/file writes before shutdown.");
    out("Guest poweroff syncs then powers off; it does not gracefully close every application.");
    paused=false;shutting_down=true;restart_after_shutdown=restart;shutdown_output=out;
    state=restart?"Shutdown requested / waiting for guest power-off before restart":
                  "Shutdown requested / waiting for guest power-off / RAM retained";
    queued_command="poweroff";
    out(state);log_write("LINUX SIMULATION: shutdown requested\n");
}
bool linux_guest_command(const char *cmd,void (*out)(const char *)) {
    if(strcmp(cmd,"linux")&&strncmp(cmd,"linux ",6))return false;
    if(!guest_access(out))return true;
    const char *p=cmd[5]?cmd+6:"status";
    if(!strcmp(p,"status")){out(state);out("RV64GC / Sv39 / Debian riscv64 / APT / X11 framebuffer");
        char size[32];number(size,active_mib?active_mib:requested_mib);out("RAM limit in MiB (0 = automatic when stopped):");out(size);
        number(size,memory.pages*PAGE/(1024u*1024u));out("Host pages currently used in MiB:");out(size);
        out("Idle CPU yields to mnOS; input and scheduled timers resume it automatically.");
        out(storage.volume?"Persistent user-owned Linux data disk":"Temporary guest files: no writable installed user disk");
        out(devices.receive?"VirtIO Ethernet connected":"No supported Ethernet device");
        out("One interpreted CPU; no hardware acceleration or 3D GPU. AMD64/ARM64 DEBs need matching binaries.");}
    else if(!strcmp(p,"stats")) {
        const char *labels[]={"Retired guest instructions:","Interpreter time, including I/O (ms):","Private disk I/O time (ms):","Private disk read calls:","Private disk write calls:","Private disk bytes read:","Private disk bytes written:","Private disk errors:","Guest program counter:","Guest privilege (0=user, 1=supervisor):"};
        uint64_t values[]={vm.retired,stats.run_ms,stats.io_ms,stats.read_calls,stats.write_calls,stats.read_bytes,stats.write_bytes,stats.errors,vm.pc,vm.privilege};
        char amount[32];for(unsigned i=0;i<ARRAY_SIZE(values);i++){out(labels[i]);number(amount,values[i]);out(amount);}
        out("Counters cover this guest session and reset on stop; timing has millisecond resolution.");
    }
    else if(!strncmp(p,"memory ",7)){
        if(running||confirming){out("Stop or cancel the Linux guest before changing its RAM limit.");return true;}
        if(!strcmp(p+7,"auto")){requested_mib=0;memory_owner=auth_uid();out("Automatic RAM: up to 1 GiB, bounded by free host memory.");return true;}
        uint64_t value=0;const char *q=p+7;
        for(;*q>='0'&&*q<='9';++q){if(value>524288/10){value=UINT64_MAX;break;}value=value*10+(unsigned)(*q-'0');}
        if(*q||value<GUEST_MIN_MIB||value>524288)out("Usage: linux memory auto | linux memory MIB (128..524288, subject to free host RAM)");
        else {requested_mib=value;memory_owner=auth_uid();out("Guest RAM limit set. Opening the guest still requires confirmation.");}
    }
    else if(!strcmp(p,"apps")){for(unsigned i=0;i<ARRAY_SIZE(apps);i++){out(apps[i].id);out(apps[i].name);}
        out("More installed apps: linux open DESKTOP_ID.desktop. Find IDs inside Linux with mnos-gui list.");}
    else if(!strncmp(p,"open ",5)){linux_guest_open(p+5,out);}
    else if(!strncmp(p,"convert ",8)){package_request(p+8,false,out);}
    else if(!strncmp(p,"inspect ",8)){package_request(p+8,true,out);}
    else if(!strcmp(p,"start")||!strcmp(p,"enable")){linux_guest_open("terminal",out);}
    else if(!strcmp(p,"restart")||!strcmp(p,"restart --force")){shutdown_request(true,!strcmp(p,"restart --force"),out);}
    else if(!strcmp(p,"pause")){if(shutting_down)out("Cannot pause a pending shutdown. Wait for guest power-off.");else {if(running){paused=true;state="Paused / guest RAM retained";}out(state);}}
    else if(!strcmp(p,"resume")){if(shutting_down)out(state);else if(running){paused=false;state="Running / Linux in original RV64 interpreter";out(state);}else linux_guest_open("terminal",out);}
    else if(!strcmp(p,"stop")||!strcmp(p,"disable")||!strcmp(p,"stop --force")||!strcmp(p,"disable --force")){
        shutdown_request(false,!strcmp(p,"stop --force")||!strcmp(p,"disable --force"),out);}
    else if(!strncmp(p,"send ",5)){
        if(shutting_down)out("Linux shutdown is pending; additional console commands were not sent.");
        else if(!running||paused||confirming)out("Linux simulation is off or paused. Open a Linux app or resume first.");
        else if(queued_command)out("Wait for the queued Linux app before sending another command.");
        else if(strlen(p+5)+1>=sizeof keys-(key_write+sizeof keys-key_read)%sizeof keys)out("Linux input is too long; it was not sent.");
        else {for(p+=5;*p;p++)console_key((unsigned char)*p);console_key('\n');}}
    else out("Usage: linux memory auto|MIB; linux convert TARGET|inspect FILE.deb; linux apps|open APP|start|status|stats|pause|resume|enable|send COMMAND; linux stop|disable|restart [--force]");
    return true;
}
void linux_guest_tick(void) {
    if(!session()||!running)return;
    uint64_t now=usb_millis(),elapsed=now-host_tick;host_tick=now;
    if(paused)return;
    pointer_flush();
    /* Clock speed must not depend on interpreter throughput. Timers and Linux
     * timekeeping follow the host's monotonic timer while the guest is active. */
    uint64_t scale=UINT64_C(10000000)/1000;
    uint64_t advance=elapsed>UINT64_MAX/scale?UINT64_MAX:elapsed*scale;
    if(UINT64_MAX-vm.time<advance)vm.time=UINT64_MAX;else vm.time+=advance;
    if(vm.waiting) {
        /* Device-tree timebase is 10 MHz. Keep sleeping/background timers
         * alive; an idle shell is not proof that every user job has exited. */
        if(vm.time<vm.deadline&&!(vm.ie&vm.ip)) {
            if(!shutting_down)state="Idle / CPU frozen until input or the next guest timer";return;
        }
    }
    if(!shutting_down)state="Running / Linux in original RV64 interpreter";
    /* Check the wall clock at batch boundaries. Never extend a slice past
     * an idle, power-off or allocation-failure signal from the interpreter. */
    uint64_t slice=usb_millis(),spent=0;
    for(unsigned used=0;;) {
        unsigned batch=guest_slice_batch(used,spent);
        if(!batch)break;
        guest_run(&vm,batch);
        used+=batch;
        spent=usb_millis()-slice;
        if(vm.waiting||vm.stopped||memory.failed)break;
    }
    stats.run_ms+=spent;
    if(memory.failed){linux_guest_clear();state="Guest memory exhausted / simulation stopped / host memory returned";log_write("LINUX GUEST: memory exhausted, stopped safely\n");return;}
    if(vm.stopped){
        bool fault=vm.stopped!=1;
        bool restart=restart_after_shutdown&&!fault;
        uint32_t previous_owner=owner;
        void (*notify)(const char *)=shutdown_output;
        log_write("LINUX GUEST: stopped, cause=");log_hex(vm.cause);log_write(" pc=");log_hex(vm.pc);log_write("\n");
        linux_guest_clear();state=fault?"Guest fault / simulation off / RAM cleared":"Guest powered off / simulation off / RAM cleared";
        if(restart&&notify&&auth_logged_in()&&auth_uid()==previous_owner) {
            notify("Linux powered off. Starting the requested new guest session.");
            log_write("LINUX SIMULATION: restarting after guest poweroff\n");
            start(notify);
        }
    } else if(shell_ready&&queued_command&&key_read==key_write) {
        const char *p=queued_command;queued_command=NULL;
        for(;*p;p++)console_key((unsigned char)*p);console_key('\n');
        log_write("LINUX SIMULATION: app sent to guest shell\n");
    }
}
const char *linux_guest_status(void) {
    return linux_guest_available() ? state : "Linux apps are not included in this image.";
}
unsigned linux_guest_lines(void){return running&&auth_logged_in()&&owner==auth_uid()?line_count:0;}
const char *linux_guest_line(unsigned n){return n<linux_guest_lines()?row_at(n):"";}
uint64_t linux_guest_instructions(void){return vm.retired;}
bool linux_guest_graphical(void){return graphical&&running;}
bool linux_guest_pixels(unsigned row,uint32_t *pixels,unsigned n) {
    if(!session()||!running||row>=GUEST_HEIGHT||n>GUEST_WIDTH)return false;
    return guest_read(&vm,GUEST_FB+(uint64_t)row*GUEST_WIDTH*4,pixels,(size_t)n*4);
}
void linux_guest_pointer(unsigned x,unsigned y,bool pressed) {
    if(!session()||!running||paused||shutting_down||!graphical||x>=GUEST_WIDTH||y>=GUEST_HEIGHT)return;
    /* Coalesce motion while the ring is full, preserving the latest button
     * state so a release cannot disappear and leave a guest drag stuck. */
    pointer_x=x;pointer_y=y;pointer_pressed=pressed;pointer_pending=true;pointer_flush();
}
