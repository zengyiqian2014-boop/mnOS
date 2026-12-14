/* SPDX-License-Identifier: GPL-3.0-or-later
 * Consent/session tests with a deterministic guest I/O double. Real Linux boot
 * and app execution are covered by desktop_vm.cpp, not this double. */
#include "kernel.h"
#include "auth.h"
#include "guest.h"
#include "linux_guest.h"
#include "guest_devices.h"
#include "mnfs.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool signed_in=true, copy_failure, allocation_failure;
static uint32_t uid=1000;
static uint64_t available=100000;
static unsigned allocations, boots, runs, stop_reason;
static uint64_t runtime_ns, instruction_ns;
static uint8_t *memory[1024];
static unsigned live_pages;
static char received[4096];
static size_t received_len;
static bool prompt_due,hold_prompt,persistent_disk;
static struct mnfs test_volume={.writable=true},other_volume={.writable=true};
static unsigned forced_warnings;
static struct cpu host_cpu;
struct cpu *cpu_this(void){return &host_cpu;}
static bool idle_next, exhaust_host;
static struct guest *active_guest;

bool auth_logged_in(void){return signed_in;}
bool auth_admin(void){return false;}
const char *auth_name(void){return "test";}
bool auth_path(const char *p,bool write){(void)p;(void)write;return true;}
bool arch_random(uint8_t *p,size_t n){memset(p,0x41,n);return true;}
bool arch_time(uint64_t *out){*out=1794730000;return true;}
struct mnfs *files_volume(const char **p){(void)p;return persistent_disk?&test_volume:NULL;}
int mnfs_stat(struct mnfs *f,const char *p,struct mnfs_stat *s){(void)f;(void)p;if(persistent_disk){*s=(struct mnfs_stat){.size=GUEST_DISK_BYTES};return 0;}return MN_NOENT;}
int mnfs_create(struct mnfs *f,const char *p,bool d){(void)f;(void)p;(void)d;return MN_IO;}
int mnfs_truncate(struct mnfs *f,const char *p,uint64_t n){(void)f;(void)p;(void)n;return MN_IO;}
int mnfs_read(struct mnfs *f,const char *p,uint64_t o,void *b,size_t n,size_t *got){(void)f;(void)p;(void)o;(void)b;(void)n;(void)got;return MN_IO;}
int mnfs_write(struct mnfs *f,const char *p,uint64_t o,const void *b,size_t n){(void)f;(void)p;(void)o;(void)b;(void)n;return MN_IO;}
bool net_start(uint8_t mac[6]){(void)mac;return false;}
uint64_t usb_millis(void){return ticks*1000/PIT_HZ+runtime_ns/1000000;}
void net_stop(void){}
int net_receive(void *p,size_t n){(void)p;(void)n;return -1;}
int net_transmit(const void *p,size_t n){(void)p;(void)n;return -1;}
bool guest_read(struct guest *g,uint64_t p,void *b,size_t n){(void)g;(void)p;memset(b,0,n);return true;}
uint32_t auth_uid(void){return uid;}
void auth_wipe(void *p,size_t n){memset(p,0,n);}
void log_write(const char *s){(void)s;}
void log_hex(uint64_t n){(void)n;}
uint64_t pages_free(void){return available;}
void number(char *out,uint64_t value){snprintf(out,32,"%llu",(unsigned long long)value);}
uint64_t page_try_alloc(void){
    allocations++;if(allocation_failure||!available)return 0;
    for(unsigned i=0;i<1024;++i)if(!memory[i]){memory[i]=malloc(4096);assert(memory[i]);memset(memory[i],0x5a,4096);++live_pages;--available;return (uint64_t)(i+1)*4096;}
    assert(!"test page pool exhausted");return 0;
}
void *phys_pointer(uint64_t p){assert(p&&!(p%4096)&&p/4096<=1024);assert(memory[p/4096-1]);return memory[p/4096-1];}
void page_free(uint64_t p){uint8_t *bytes=phys_pointer(p);for(unsigned i=0;i<4096;++i)assert(!bytes[i]);free(bytes);memory[p/4096-1]=NULL;--live_pages;++available;}
static void out(const char *s){assert(s);if(strstr(s,"WARNING: forced Linux power cut"))forced_warnings++;}
void guest_init(struct guest *g,uint8_t *ram,size_t n){
    memset(g,0,sizeof *g);g->ram=ram;g->ram_size=n;boots++;
    prompt_due=true;received_len=0;received[0]=0;
}
bool guest_copy(struct guest *g,uint64_t p,const void *s,size_t n){
    if(copy_failure)return false;
    assert(p>=GUEST_BASE&&p-GUEST_BASE+n<=g->ram_size);
    const uint8_t *source=s;uint64_t offset=p-GUEST_BASE;
    while(n){size_t size=4096-(size_t)(offset&4095);if(size>n)size=n;uint8_t *page=g->ram_page(g->ram_context,offset);if(!page)return false;memcpy(page+(offset&4095),source,size);source+=size;offset+=size;n-=size;}return true;
}
void guest_run(struct guest *g,unsigned budget){
    active_guest=g;
    assert(budget<=1024);
    runtime_ns+=instruction_ns*budget;
    assert(budget&&!g->ram&&g->ram_page&&g->ram_size>=128u*1024u*1024u);runs++;g->retired+=budget;
    g->waiting=0;
    if(exhaust_host){exhaust_host=false;assert(!g->ram_page(g->ram_context,100u*1024u*1024u));return;}
    if(stop_reason){g->stopped=stop_reason;stop_reason=0;return;}
    int c;
    while((c=g->input(g->opaque))>=0){
        assert(received_len+1<sizeof received);
        received[received_len++]=(char)c;received[received_len]=0;
        if(c=='\n')prompt_due=true;
    }
    if(prompt_due&&!hold_prompt){
        const char *p="linux-guest# ";
        while(*p)g->output(g->opaque,(unsigned char)*p++);
        prompt_due=false;
    }
    if(idle_next) {g->waiting=1;g->deadline=g->time+10000000;idle_next=false;}
}
/* Clock cost per emulated instruction. Start each measurement at a whole
 * millisecond and keep the host timer monotonic across all test cases. */
static uint64_t measured_slice(unsigned ns) {
    runtime_ns=(runtime_ns+999999)/1000000*1000000;
    host_cpu.clock_ticks++;
    uint64_t before=linux_guest_instructions();
    instruction_ns=ns;
    linux_guest_tick();
    instruction_ns=0;
    return linux_guest_instructions()-before;
}
static void slice_limits(void) {
    assert(measured_slice(0)==500000);   /* A stalled clock cannot spin. */
    assert(measured_slice(100)==100000); /* No extension after a slow slice. */
    assert(measured_slice(50)==100000);  /* Finish exactly on the 5 ms limit. */
    uint64_t fast=measured_slice(20);
    assert(fast>=250000&&fast<250000+1024);
    uint64_t slow=measured_slice(1000);
    assert(slow>=32000&&slow<32000+1024);
    idle_next=true;
    assert(measured_slice(0)==1024);
    assert(measured_slice(0)==0);
    host_cpu.clock_ticks+=PIT_HZ;
    assert(measured_slice(0)==500000);
    puts("GUEST SLICE PASS: fast, slow, stalled clock, idle and timer wake");
}
static void pump_guest(void){for(unsigned i=0;i<4;i++){host_cpu.clock_ticks++;linux_guest_tick();}}
static void off(void){
    unsigned before=runs;pump_guest();
    assert(!linux_guest_enabled()&&!linux_guest_prompting()&&runs==before);
}
static void wiped(void){assert(!live_pages);for(unsigned i=0;i<1024;++i)assert(!memory[i]);}
static void request(void){
    assert(linux_guest_open("terminal",out));
    assert(linux_guest_prompting()&&!linux_guest_enabled());
}
static void emit(const char *s){
    assert(active_guest&&active_guest->output);
    while(*s)active_guest->output(active_guest->opaque,(unsigned char)*s++);
}
static void terminal_rows(void){
    char line[48];
    emit("\n");
    for(unsigned i=0;i<512;i++){
        snprintf(line,sizeof line,"包 %03u\r\n",i);
        emit(line);
    }
    assert(linux_guest_lines()==128);
    for(unsigned i=0;i<127;i++){
        snprintf(line,sizeof line,"包 %03u",385+i);
        assert(!strcmp(linux_guest_line(i),line));
    }
    assert(!*linux_guest_line(127)&&!*linux_guest_line(128)&&!*linux_guest_line(UINT32_MAX));
    /* A two-cell character followed by backspace makes two cells available. */
    for(unsigned i=0;i<70;i++)emit("x");
    emit("中\b文");
    assert(strlen(linux_guest_line(127))==73&&!strcmp(linux_guest_line(127)+70,"文"));
    emit("Q\tZ\177");
    assert(!strcmp(linux_guest_line(127),"Q       "));
    emit("\r旧的进度信息 100%\r新的\r\n");
    assert(!strcmp(linux_guest_line(126),"新的")&&!*linux_guest_line(127));
    for(size_t i=strlen("新的");i<strlen("旧的进度信息 100%");i++)
        assert(!linux_guest_line(126)[i]);
    emit("private\xe4"); /* pending incomplete UTF-8 at the session boundary */
    puts("GUEST CONSOLE PASS ordered ring, UTF-8 editing, tab, CRLF and wrapping");
}
static unsigned missing_messages;
static void missing(const char *s) {
    assert(s && !strstr(s, "Enable Linux") && !strstr(s, "APT / X11"));
    if (!strcmp(s, "Linux apps are not included in this image."))
        ++missing_messages;
}
static void unavailable(void) {
    assert(!linux_guest_available());
    assert(!strcmp(linux_guest_status(), "Linux apps are not included in this image."));
    assert(!linux_guest_command("info", missing));
    signed_in = false;
    assert(linux_guest_command("linux status", missing));
    assert(!linux_guest_open("terminal", missing) && !missing_messages);
    signed_in = true;
    const char *commands[] = {
        "linux", "linux status", "linux apps", "linux memory 1024", "linux start",
        "linux enable", "linux restart", "linux resume", "linux open applications",
        "linux open org.xfce.mousepad.desktop", "linux convert ./local.deb",
        "linux inspect ./local.deb", "linux send help"
    };
    for (unsigned i = 0; i < ARRAY_SIZE(commands); ++i) {
        assert(linux_guest_command(commands[i], missing));
        assert(missing_messages == i + 1);
        off();
        assert(!linux_guest_confirm(true, missing));
    }
    assert(!linux_guest_open("applications", missing));
    assert(missing_messages == ARRAY_SIZE(commands) + 1);
    off();
    assert(!allocations && !boots && !received_len && !runs);
    puts("GUEST ABSENT PASS: no app list, consent, guest memory or execution");
}
int main(int argc, char **argv){
    off();assert(!allocations&&!boots);
    if (argc == 2 && !strcmp(argv[1], "--absent")) {
        unavailable();
        return 0;
    }
    assert(argc == 1 && linux_guest_available());
    assert(!linux_guest_open("unknown",out));off();
    const char *bad_desktops[]={".desktop","-option.desktop","/tmp/app.desktop","../app.desktop",
        "app desktop.desktop","app.desktop;id.desktop","app'quote.desktop","$(id).desktop",
        "app`id`.desktop","app\n.desktop","app\r.desktop","app\t.desktop","app\\name.desktop",
        "app.desktop/","app.DESKTOP","程序.desktop"};
    for(unsigned i=0;i<ARRAY_SIZE(bad_desktops);i++){
        assert(!linux_guest_open(bad_desktops[i],out));off();
    }
    char too_long[129];memset(too_long,'a',sizeof too_long);memcpy(too_long+120,".desktop",9);
    assert(!linux_guest_open(too_long,out));off();assert(!allocations&&!boots);
    signed_in=false;assert(!linux_guest_open("terminal",out));off();signed_in=true;
    assert(linux_guest_command("linux resume",out));
    assert(linux_guest_prompting());pump_guest();assert(!allocations&&!boots);
    assert(!linux_guest_confirm(false,out));off();
    assert(!linux_guest_confirm(true,out));

    /* All off -> start routes require consent, including restart and enable. */
    const char *routes[]={"linux start","linux enable","linux restart","linux open system","linux open applications","linux open browser","linux open file-manager","linux open editor",
        "linux convert nmap","linux convert ./local package.deb","linux inspect ./local package.deb"};
    for(unsigned i=0;i<ARRAY_SIZE(routes);i++){
        assert(linux_guest_command(routes[i],out));assert(linux_guest_prompting());
        pump_guest();assert(!allocations&&!boots);linux_guest_command("linux disable",out);off();
        assert(!linux_guest_confirm(true,out));
    }
    request();uid++;assert(!linux_guest_confirm(true,out));off();assert(!boots);
    request();signed_in=false;pump_guest();signed_in=true;
    assert(!linux_guest_confirm(true,out));off();

    available=0;request();assert(!linux_guest_confirm(true,out));off();assert(!allocations);
    available=100000;allocation_failure=true;request();
    assert(!linux_guest_confirm(true,out));off();assert(!boots);
    allocation_failure=false;copy_failure=true;request();
    assert(!linux_guest_confirm(true,out));off();wiped();copy_failure=false;

    assert(linux_guest_open("system",out));
    assert(!strcmp(linux_guest_requested_app(),"Linux 系统信息"));
    unsigned before=boots;pump_guest();assert(boots==before);
    assert(linux_guest_confirm(true,out)&&linux_guest_enabled());
    assert(!linux_guest_prompting()&&!received_len);
    assert(live_pages<20); /* Sparse 128+ MiB guest did not reserve it all. */
    /* Typing before a queued app boots must not merge with its command. */
    linux_guest_key('x');pump_guest();assert(!strcmp(received,"uname -a; free -m\n"));
    size_t len=received_len;pump_guest();assert(received_len==len);
    assert(linux_guest_open("files",out)&&!linux_guest_prompting());pump_guest();
    assert(!strcmp(received+len,"ls -la /\n"));
    len=received_len;
    assert(linux_guest_open("applications",out)&&linux_guest_graphical());pump_guest();
    assert(!strcmp(received+len,"(mnos-gui show > /tmp/mnos-gui.log 2>&1 || tail -n 8 /tmp/mnos-gui.log) &\n"));
    len=received_len;
    assert(linux_guest_open("org.xfce.mousepad.desktop",out)&&linux_guest_graphical());
    /* Neither a second launch nor invalid shell text may replace a queued ID. */
    assert(!linux_guest_open("org.gnome.Calculator.desktop",out));
    assert(!linux_guest_open("app.desktop;id.desktop",out));pump_guest();
    assert(!strcmp(received+len,"(mnos-gui open 'org.xfce.mousepad.desktop' > /tmp/mnos-gui.log 2>&1 || tail -n 8 /tmp/mnos-gui.log) &\n"));
    assert(linux_guest_open("terminal",out)&&!linux_guest_graphical());pump_guest();
    linux_guest_command("linux pause",out);before=runs;pump_guest();
    assert(runs==before&&linux_guest_enabled());
    linux_guest_command("linux resume",out);pump_guest();assert(runs>before&&!linux_guest_prompting());
    linux_guest_command("linux send echo hello",out);pump_guest();assert(strstr(received,"echo hello\n"));
    slice_limits();
    idle_next=true;linux_guest_tick();before=runs;
    uint64_t retired=linux_guest_instructions();pump_guest();
    assert(runs==before&&linux_guest_instructions()==retired&&strstr(linux_guest_status(),"Idle"));
    /* Input must not fast-forward the clock. Polling devices consume it at
     * the next scheduled timer, as they do on the real guest. */
    linux_guest_key('x');pump_guest();assert(runs==before);
    host_cpu.clock_ticks+=PIT_HZ;linux_guest_tick();assert(runs>before&&strchr(received,'x'));
    idle_next=true;linux_guest_tick();before=runs;
    host_cpu.clock_ticks+=PIT_HZ+1;linux_guest_tick();assert(runs>before);

    /* Allocations began with nonzero data; every free checks all 4096 bytes. */
    terminal_rows();
    const char *old_line=linux_guest_line(127);assert(!strcmp(old_line,"private"));
    linux_guest_command("linux pause",out);uid++;
    assert(!linux_guest_lines()&&!*linux_guest_line(127));
    off();wiped();assert(!*old_line);
    request();assert(linux_guest_confirm(true,out));pump_guest();
    assert(linux_guest_lines()==1&&!strcmp(linux_guest_line(0),"linux-guest# "));
    linux_guest_command("linux pause",out);signed_in=false;
    assert(!linux_guest_lines()&&!*linux_guest_line(0));
    off();wiped();signed_in=true;
    request();assert(linux_guest_confirm(true,out));pump_guest();
    assert(linux_guest_open("processes",out));
    linux_guest_command("linux disable --force",out);off();wiped();
    assert(!linux_guest_confirm(true,out));

    for(unsigned reason=1;reason<=2;reason++){
        request();assert(linux_guest_confirm(true,out));stop_reason=reason;pump_guest();off();wiped();
        assert(strstr(linux_guest_status(),reason==1?"powered off":"fault"));
    }
    /* A later session allocates fresh zeroed pages and requires fresh consent. */
    request();before=boots;pump_guest();assert(boots==before);
    assert(linux_guest_confirm(true,out));pump_guest();linux_guest_clear();off();wiped();

    /* Newly installed GUI entries use the same consent and session boundary
     * as built-in aliases. Starting clears guest state, not the selected ID. */
    before=boots;assert(linux_guest_open("org.gnome.Calculator.desktop",out));
    assert(!strcmp(linux_guest_requested_app(),"org.gnome.Calculator.desktop"));
    assert(!linux_guest_open("firefox-esr.desktop",out));pump_guest();assert(boots==before);
    assert(!linux_guest_confirm(false,out));off();assert(!linux_guest_confirm(true,out));
    assert(linux_guest_open("org.gnome.Calculator.desktop",out));uid++;
    assert(!linux_guest_confirm(true,out));off();assert(boots==before);
    char longest[128];memset(longest,'a',sizeof longest);memcpy(longest+119,".desktop",9);
    assert(linux_guest_open(longest,out));assert(!strcmp(linux_guest_requested_app(),longest));
    assert(linux_guest_confirm(true,out)&&linux_guest_graphical());pump_guest();
    assert(strstr(received,longest)&&strstr(received,"mnos-gui open '")&&received[received_len-1]=='\n');
    linux_guest_clear();off();wiped();
    assert(linux_guest_open("org.xfce.mousepad.desktop",out));copy_failure=true;
    assert(!linux_guest_confirm(true,out));off();wiped();copy_failure=false;
    /* A cancelled or failed custom request cannot leak into the next alias. */
    assert(linux_guest_open("files",out));assert(linux_guest_confirm(true,out));pump_guest();
    assert(!strcmp(received,"ls -la /\n"));linux_guest_clear();off();wiped();

    /* Native package requests are literal guest commands. They do not add a
     * native DEB/ELF loader or bypass optional guest startup consent. */
    const char *invalid_packages[]={"linux convert ","linux convert -y","linux convert Foo",
        "linux convert a","linux convert curl;id","linux convert curl nmap",
        "linux inspect curl","linux convert ./bad\n.deb","linux convert ./bad\r.deb",
        "linux convert ./bad\t.deb","linux convert ./bad\177.deb"};
    before=boots;
    for(unsigned i=0;i<ARRAY_SIZE(invalid_packages);i++) {
        assert(linux_guest_command(invalid_packages[i],out));off();assert(boots==before);
    }
    char oversized[280];memcpy(oversized,"linux convert ./",16);
    memset(oversized+16,'\'',70);memcpy(oversized+86,".deb",5);
    assert(linux_guest_command(oversized,out));off();assert(boots==before);
    signed_in=false;assert(linux_guest_command("linux convert curl",out));off();signed_in=true;
    assert(linux_guest_command("linux convert nmap",out));assert(linux_guest_prompting());
    assert(!strcmp(linux_guest_requested_app(),"nmap"));
    assert(linux_guest_command("linux convert curl",out));
    assert(!strcmp(linux_guest_requested_app(),"nmap"));pump_guest();assert(boots==before);
    assert(linux_guest_confirm(true,out));assert(!linux_guest_graphical());
    assert(linux_guest_command("linux convert curl",out));pump_guest();
    assert(!strcmp(received,"mnos-convert apt 'nmap'\n"));
    len=received_len;
    assert(linux_guest_command("linux inspect ./local package.deb",out));pump_guest();
    assert(!strcmp(received+len,"mnos-convert inspect './local package.deb'\n"));
    len=received_len;
    assert(linux_guest_command("linux convert ./a'$(id);x.deb",out));pump_guest();
    assert(!strcmp(received+len,"mnos-convert install './a'\\''$(id);x.deb'\n"));
    len=received_len;
    assert(linux_guest_command("linux convert ./软件 包'测试.deb",out));pump_guest();
    assert(!strcmp(received+len,"mnos-convert install './软件 包'\\''测试.deb'\n"));
    len=received_len;
    assert(linux_guest_command("linux inspect ./软件 包.deb",out));pump_guest();
    assert(!strcmp(received+len,"mnos-convert inspect './软件 包.deb'\n"));
    len=received_len;
    const unsigned char *typed=(const unsigned char *)"echo 软件\r";
    for(;*typed;typed++)linux_guest_key(*typed);
    pump_guest();assert(!strcmp(received+len,"echo 软件\n"));

    /* A partially typed command must not be merged with package installation,
     * and a queued package must not block input to an interactive command. */
    len=received_len;linux_guest_key('x');
    assert(linux_guest_command("linux convert curl",out));pump_guest();
    assert(!strcmp(received+len,"x"));
    assert(linux_guest_command("linux inspect ./a.deb",out));pump_guest();
    assert(!strcmp(received+len,"x"));
    linux_guest_key('\n');pump_guest();
    len=received_len;
    assert(linux_guest_command("linux convert curl",out));pump_guest();
    assert(!strcmp(received+len,"mnos-convert apt 'curl'\n"));
    linux_guest_clear();off();wiped();
    assert(linux_guest_command("linux convert curl",out));uid++;
    assert(!linux_guest_confirm(true,out));off();wiped();
    assert(linux_guest_command("linux inspect ./a.deb",out));
    assert(!linux_guest_confirm(false,out));off();
    assert(linux_guest_open("files",out)&&linux_guest_confirm(true,out));pump_guest();
    assert(!strcmp(received,"ls -la /\n"));linux_guest_clear();off();wiped();
    assert(linux_guest_command("linux convert curl",out));copy_failure=true;
    assert(!linux_guest_confirm(true,out));off();wiped();copy_failure=false;
    assert(linux_guest_open("files",out)&&linux_guest_confirm(true,out));pump_guest();
    assert(!strcmp(received,"ls -la /\n"));linux_guest_clear();off();wiped();

    /* Normal shutdown preserves the live guest until the guest itself stops.
     * These I/O doubles exercise ownership, ordering and memory reclamation;
     * the full desktop VM suite verifies actual Linux sync/poweroff and disk. */
    persistent_disk=true;request();assert(linux_guest_confirm(true,out));pump_guest();
    assert(!linux_guest_shutdown_pending());
    assert(linux_guest_storage_busy(&test_volume,"/home/test/linux-data.img"));
    assert(linux_guest_storage_busy(&test_volume,"/home/test/linux-data.img/"));
    assert(linux_guest_storage_busy(&test_volume,"/home/test"));
    assert(linux_guest_storage_busy(&test_volume,"/home/test/"));
    assert(linux_guest_storage_busy(&test_volume,"/home"));
    assert(linux_guest_storage_busy(&test_volume,"/"));
    assert(!linux_guest_storage_busy(&test_volume,"/home/tes"));
    assert(!linux_guest_storage_busy(&test_volume,"/home/test2"));
    assert(!linux_guest_storage_busy(&test_volume,"/home/test/linux-data.img.backup"));
    assert(!linux_guest_storage_busy(&test_volume,"/home/test/linux-data.img/child"));
    assert(!linux_guest_storage_busy(&other_volume,"/"));
    assert(!linux_guest_storage_busy(NULL,"/"));
    assert(!linux_guest_storage_busy(&test_volume,NULL));
    assert(!linux_guest_storage_busy(&test_volume,"home/test"));
    unsigned retained=live_pages;before=boots;
    len=received_len;linux_guest_key('x');
    linux_guest_command("linux stop",out);
    assert(!linux_guest_shutdown_pending()&&live_pages==retained&&boots==before);
    pump_guest();assert(received_len==len+1&&received[len]=='x');
    linux_guest_command("linux restart",out);assert(!linux_guest_shutdown_pending()&&boots==before);
    linux_guest_key('\n');pump_guest();
    hold_prompt=true;linux_guest_command("linux send foreground-job",out);pump_guest();
    len=received_len;linux_guest_command("linux disable",out);pump_guest();
    assert(!linux_guest_shutdown_pending()&&received_len==len&&live_pages==retained);
    hold_prompt=false;pump_guest();
    assert(linux_guest_open("files",out));linux_guest_command("linux stop",out);
    assert(!linux_guest_shutdown_pending()&&live_pages==retained);pump_guest();
    assert(strstr(received,"ls -la /\n"));
    linux_guest_command("linux pause",out);before=runs;pump_guest();assert(runs==before);
    assert(linux_guest_storage_busy(&test_volume,"/home/test"));
    len=received_len;linux_guest_command("linux stop",out);
    assert(linux_guest_shutdown_pending()&&linux_guest_enabled()&&live_pages==retained);
    assert(strstr(linux_guest_status(),"Shutdown requested"));
    assert(linux_guest_storage_busy(&test_volume,"/home/test/linux-data.img"));
    assert(!linux_guest_open("editor",out));linux_guest_command("linux convert nmap",out);
    linux_guest_command("linux send echo should-not-run",out);linux_guest_key('x');
    linux_guest_command("linux pause",out);pump_guest();
    assert(runs>before&&!strcmp(received+len,"poweroff\n"));
    assert(linux_guest_shutdown_pending()&&live_pages==retained);
    len=received_len;linux_guest_command("linux stop",out);linux_guest_command("linux restart",out);
    linux_guest_command("linux resume",out);pump_guest();assert(received_len==len);
    assert(strstr(linux_guest_status(),"Shutdown requested"));
    host_cpu.clock_ticks+=3601u*PIT_HZ;pump_guest();
    assert(linux_guest_shutdown_pending()&&linux_guest_enabled()&&live_pages==retained);
    idle_next=true;linux_guest_tick();pump_guest();
    assert(linux_guest_shutdown_pending()&&strstr(linux_guest_status(),"Shutdown requested"));
    host_cpu.clock_ticks+=2*PIT_HZ;stop_reason=1;pump_guest();off();wiped();
    assert(!linux_guest_shutdown_pending()&&!linux_guest_storage_busy(&test_volume,"/"));

    request();assert(linux_guest_confirm(true,out));pump_guest();before=boots;
    linux_guest_command("linux restart",out);pump_guest();
    assert(linux_guest_shutdown_pending()&&boots==before);
    stop_reason=1;pump_guest();
    assert(linux_guest_enabled()&&!linux_guest_shutdown_pending()&&!linux_guest_prompting()&&boots==before+1);
    assert(received_len==0&&linux_guest_storage_busy(&test_volume,"/home/test"));
    linux_guest_command("linux restart",out);pump_guest();before=boots;
    stop_reason=2;pump_guest();off();wiped();assert(boots==before&&strstr(linux_guest_status(),"fault"));

    request();assert(linux_guest_confirm(true,out));pump_guest();
    linux_guest_command("linux restart",out);pump_guest();allocation_failure=true;stop_reason=1;
    pump_guest();off();wiped();assert(!linux_guest_shutdown_pending());allocation_failure=false;

    request();assert(linux_guest_confirm(true,out));pump_guest();
    linux_guest_command("linux restart",out);before=boots;retained=live_pages;uid++;
    /* The path guard is conservative and read-only even before session() sees
     * the account change. It cannot clear the guest just by checking a path. */
    assert(linux_guest_storage_busy(&test_volume,"/home/test")&&live_pages==retained);
    pump_guest();off();wiped();assert(boots==before&&!linux_guest_shutdown_pending());
    request();assert(linux_guest_confirm(true,out));pump_guest();
    linux_guest_command("linux restart",out);before=boots;signed_in=false;
    pump_guest();off();wiped();assert(boots==before);signed_in=true;

    const char *force_routes[]={"linux stop --force","linux disable --force","linux restart --force"};
    for(unsigned i=0;i<ARRAY_SIZE(force_routes);i++) {
        request();assert(linux_guest_confirm(true,out));pump_guest();
        unsigned warnings=forced_warnings;before=boots;linux_guest_key('x');
        linux_guest_command("linux stop --force extra",out);
        assert(linux_guest_enabled()&&forced_warnings==warnings&&boots==before);
        linux_guest_command(force_routes[i],out);
        assert(forced_warnings==warnings+1&&!linux_guest_shutdown_pending());
        if(i==2){assert(linux_guest_enabled()&&boots==before+1);linux_guest_clear();}
        else assert(!linux_guest_enabled()&&boots==before);
        off();wiped();
    }
    /* Explicit force does not grant startup consent while stopped. */
    before=boots;linux_guest_command("linux restart --force",out);
    assert(linux_guest_prompting()&&boots==before);linux_guest_command("linux disable",out);off();
    request();assert(linux_guest_confirm(true,out));pump_guest();
    linux_guest_command("linux restart",out);pump_guest();before=boots;
    linux_guest_command("linux disable --force",out);off();wiped();assert(boots==before);
    assert(!linux_guest_storage_busy(&test_volume,"/home/test"));persistent_disk=false;

    /* The longest admitted command consumes exactly 255 UART bytes including
     * its newline; a one-byte longer request fails before any guest starts. */
    const char *install_prefix="mnos-convert install '";
    size_t target_length=254-strlen(install_prefix)-1;
    char maximum[256];memcpy(maximum,"linux convert ",14);
    memset(maximum+14,'a',target_length);memcpy(maximum+14+target_length-4,".deb",5);
    assert(linux_guest_command(maximum,out)&&linux_guest_prompting());
    assert(linux_guest_confirm(true,out));pump_guest();
    assert(received_len==255&&received[254]=='\n');
    linux_guest_clear();off();wiped();
    memset(maximum+14,'a',target_length+1);memcpy(maximum+14+target_length-3,".deb",5);
    before=boots;assert(linux_guest_command(maximum,out));off();assert(boots==before);

    linux_guest_command("linux memory 512",out);request();assert(!linux_guest_confirm(true,out));off();wiped();
    linux_guest_command("linux memory 128",out);request();assert(linux_guest_confirm(true,out));linux_guest_clear();wiped();
    linux_guest_command("linux memory 18446744073709551615",out);request();assert(linux_guest_confirm(true,out));linux_guest_clear();wiped();
    linux_guest_command("linux memory auto",out);
    request();assert(linux_guest_confirm(true,out));
    uint64_t saved=available;available=(32u*1024u*1024u)/PAGE;exhaust_host=true;
    before=live_pages;linux_guest_tick();off();wiped();
    assert(available==(32u*1024u*1024u)/PAGE+before);
    assert(strstr(linux_guest_status(),"memory exhausted"));available=saved+before;
    puts("Linux simulation controlled shutdown/restart, live-disk guards, desktop-ID/package bridge, literal arguments, busy-shell rejection, consent, sparse RAM limits, private page wiping/reclamation and session tests PASS");return 0;
}
