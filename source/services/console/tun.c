// Isolated Linux test harness for the exact freestanding SSH/TCP library.
#include <unistd.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <fcntl.h>
#include <linux/if_tun.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <poll.h>
#include <assert.h>
#include "../../core/continuation.h"
#include "../../core/cpu/topology.h"
#include "../../core/cpu/target.h"
uint8_t lab_cpu_count(void){return 32;}
int lab_model(const char *args,uint8_t *out,unsigned cap,int remote_io){
    (void)args;(void)remote_io;
    return -snprintf((char *)out,cap,"No model engine in transport fixture\r\n");
}
// Hosted filesystem calls complete inline. Native uses the same ABI and
// completes the callback from its device queue.
void lab_async(void (*run)(void *),void *arg){run(arg);}
int lab_async_done(void){return 1;}
void lab_async_drain(void){}
// The isolated SSH harness has no signed catalogue in its synthetic volume.
#ifdef CHECK_TINYCC_STORE
#define NATIVE_TINYCC 1
#endif
#include "../../packages/list.h"
static unsigned refresh_status,installed=1;
static const char *store_status="No catalogue on this test volume";
static unsigned store_installed(unsigned i){return i==STORE_TINYCC?installed:0;}
static unsigned store_available(unsigned i){return i==STORE_TINYCC;}
static int store_action(unsigned index,unsigned op){
    if(index>=STORE_ROWS)return 0;
    if(index==STORE_TINYCC){
        assert(op==1||op==2);
        installed=op==1;
        store_status=installed?"TinyCC installed":"TinyCC removed";
        return 1;
    }
    store_status="No catalogue on this test volume";
    return 0;
}
static int fd,console_active;
static unsigned servicing,probes;
extern int ws_mount(void);
#include "../../network/session_stack.h"
uint64_t lab_time(void){struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts);return ts.tv_sec*1000ULL+ts.tv_nsec/1000000;}
// Force the first handshake packet through a borrowed service call. A
// subsequent empty direct poll must not wait before the next executor turn.
enum { FORCE_BORROW, RX_FORWARDED, RX_VERIFIED };
static unsigned rx_check,board_phase,timer_phase,power_probe;
static void test_progress(void);
void lab_wait(uint64_t us){
 (void)us;
 assert(!servicing&&rx_check!=RX_FORWARDED&&!board_phase);
 if(rx_check==FORCE_BORROW){
  struct pollfd p={.fd=fd,.events=POLLIN};
  poll(&p,1,1);
 }
}
static uint64_t (*progress_step)(void *);
static void *progress_arg;
void lab_transport(uint64_t (*step)(void *),void *arg){
 assert((step!=NULL)==(arg!=NULL));
 assert((step!=NULL)!=(progress_step!=NULL));
 progress_step=step;progress_arg=arg;
}
static unsigned directory_reads;
#ifdef CHECK_DIRECTORY_BATCH
static void file_turn(void);
#endif
static unsigned directory_turns;
void device_turn(void){}
void directory_turn(void){directory_turns++;}
int lab_service(int resume){
 assert(progress_step);directory_reads=0;
 if(board_phase==1)board_phase=2;
#ifdef CHECK_DIRECTORY_BATCH
 file_turn();
#endif
 if(rx_check==FORCE_BORROW)test_progress();
 else if(rx_check==RX_FORWARDED){
  rx_check=RX_VERIFIED;
  fprintf(stderr,"PASS borrowed TCP receive avoids waiting over buffered work\n");
  // Simulate a pending flush followed by a refusal. The SSH executor
  // has to service TCP before it can resume the normal session.
  power_probe=1;
  return 2;
 }
 if(power_probe){
  assert(power_probe==2&&!resume);
  power_probe=0;
  fprintf(stderr,"PASS TCP progress during power drain and resume after cancellation\n");
 }
 if(timer_phase==1){assert(resume);timer_phase=3;return -1;}
 if(timer_phase==4){assert(resume);timer_phase=2;return 1;}
 return 0;
}
#ifdef CHECK_DIRECTORY_BATCH
extern int __real_ws_remote_next(unsigned,char *,unsigned *);
int __wrap_ws_remote_next(unsigned h,char *name,unsigned *attrs){
 assert(++directory_reads<=8);
 return __real_ws_remote_next(h,name,attrs);
}
extern int __real_ws_remote_io(unsigned,int,uint64_t,uint8_t*,unsigned,unsigned*);
extern int ws_idle(void),ws_all_idle(void),ws_open(const char*,unsigned,unsigned*);
extern int ws_close(unsigned),ws_remote_close(unsigned),ws_next(unsigned,char*,unsigned*);
extern int ws_io(unsigned,int,uint64_t,uint8_t*,unsigned,unsigned*);
extern int ws_change(unsigned,const char*,const char*);
extern int ws_remote_open(const char *,unsigned,unsigned*);
extern int ws_usb_eject(unsigned),ws_usb_mount(unsigned),ws_remote_stat(const char*,unsigned,unsigned*);
extern void ws_remote_end(void),ws_usb_remove(unsigned);
// Exercise the real FatFs lock table, stale IDs, peer cleanup and the
// single-cursor NTFS adapter on disposable images before starting SSH.
static void audit_guards(void){
 extern int ws_audit(unsigned,unsigned*);
 extern void ws_audit_cancel(void);
 extern unsigned ws_revision(unsigned);
 unsigned a[8]={0},h,rev=ws_revision(5);
 assert(!ws_audit(3,a)&&!ws_all_idle()&&!ws_usb_eject(3));
 assert(ws_open("/usb4",64,&h)&&ws_change(14,"/usb4/blocked",NULL));
 assert(!ws_open("/workspace",64,&h)&&!ws_close(h));
 ws_audit_cancel();
 assert(ws_all_idle()&&!ws_audit(3,a));
 ws_usb_remove(3);
 assert(ws_revision(5)!=rev&&ws_usb_mount(3));
 assert(ws_audit(3,a)<0&&ws_all_idle());
 assert(!ws_audit(3,a));
 ws_remote_end();
 assert(ws_all_idle());
 fprintf(stderr,"PASS resumable exFAT audit, exclusion, cancellation and same-mount replacement\n");
}
static unsigned overlap,peer_file;
static void read_overlap(void){
 unsigned h,n;
 uint8_t data[14];
 assert(!ws_remote_open("/workspace/local.txt",1,&h));
 assert(!ws_open("/workspace/local.txt",1,&peer_file));
 overlap=1;
 assert(!__real_ws_remote_io(h,0,0,data,sizeof data,&n));
 assert(overlap==2&&n==13&&!memcmp(data,"removable-one",13));
 assert(!ws_close(peer_file)&&!ws_remote_close(h));
 overlap=0;
 fprintf(stderr,"PASS second workspace read inside a suspended first read, independent cursors\n");
}
static void client_guards(void){
 read_overlap();
 audit_guards();
 unsigned h=0,k=0,d=0,e=0,n=0,a[3];
 uint8_t data[16]={17,23,42};
 char name[256];
 assert(ws_all_idle()&&!ws_remote_open("/workspace/busy.txt",26,&h));
 assert(!ws_all_idle()&&ws_idle()&&ws_close(h));
 assert(ws_open("/workspace/BUSY.TXT",1,&k)&&ws_open("/workspace/busy.txt",26,&k));
 assert(ws_change(18,"/workspace/BUSY.TXT","/workspace/collision.txt"));
 assert(ws_change(13,"/workspace/busy.txt",NULL));
 assert(!ws_open("/workspace/other.txt",26,&k)&&ws_remote_close(k));
 assert(ws_remote_stat(NULL,k,a)&&__real_ws_remote_io(k,1,0,data,3,&n));
 assert(!ws_io(k,1,0,data,3,&n)&&n==3);
 assert(!ws_open("/",64,&d)&&!ws_remote_open("/",64,&e));
 assert(!ws_next(d,name,a)&&!strcmp(name,"workspace"));
 assert(!__real_ws_remote_next(e,name,a)&&!strcmp(name,"workspace"));
 ws_remote_end();
 assert(!ws_next(d,name,a)&&!strcmp(name,"efi")&&!ws_close(d));
 assert(!ws_close(k)&&ws_all_idle()&&ws_remote_close(h));
 assert(!ws_change(13,"/workspace/busy.txt",NULL)&&!ws_change(13,"/workspace/other.txt",NULL));
 assert(!ws_open("/usb3",64,&d)&&!ws_next(d,name,a)&&!strcmp(name,"sample.txt"));
 assert(ws_next(d,name,a)==1&&!ws_close(d)&&directory_turns);
 assert(!ws_remote_open("/usb3",64,&e));
 unsigned skips=0,visible=0;
 int rc;
 while((rc=__real_ws_remote_next(e,name,a))!=1){
  if(rc==9){assert(++skips<=12);continue;}
  assert(!rc&&!strcmp(name,"sample.txt")&&!visible++);
 }
 assert(skips>=8&&visible==1&&!ws_remote_close(e));
 fprintf(stderr,"PASS bounded NTFS directory skips and desktop enumeration\n");
 assert(!ws_remote_open("/usb3/sample.txt",1,&h)&&ws_open("/usb3/sample.txt",1,&k));
 assert(ws_change(18,"/usb3/sample.txt","/usb3/other.txt"));
 assert(!ws_open("/usb2/sample.txt",1,&k)&&!ws_close(k)&&!ws_remote_close(h));
 assert(!ws_remote_open("/usb2/sample.txt",1,&h)&&!ws_open("/usb2",64,&d));
 assert(!ws_usb_eject(1));
 ws_usb_remove(1);
 assert(ws_all_idle()&&ws_usb_mount(1));
 assert(ws_next(d,name,a)&&ws_remote_close(h)&&__real_ws_remote_io(h,0,0,data,1,&n));
 fprintf(stderr,"PASS file owner isolation, FAT aliases, rename locks, NTFS exclusion, cancellation and media removal\n");
}
static unsigned work_bytes,mid_write,interleaved,seek_yield,seek_checked;
int __wrap_ws_remote_io(unsigned h,int wr,uint64_t pos,uint8_t *buf,unsigned n,unsigned *done){
 assert(!mid_write&&!seek_yield);
 int rc=__real_ws_remote_io(h,wr,pos,buf,n,done);
 if(rc==9){assert(!*done);seek_yield=1;}
 if(!rc){
  work_bytes+=*done;
  assert(work_bytes<=32768);
  if(wr&&n>*done)mid_write=h;
 }
 return rc;
}
static void file_turn(void){
 work_bytes=0;
 if(seek_yield){
  seek_yield=0;
  if(!seek_checked++)fprintf(stderr,"PASS long FAT seek yielded before continuing the same SFTP request\n");
 }
 if(!mid_write)return;
 unsigned h,d,a[3],count;
 char name[256];
 uint8_t data[16];
 assert(!servicing&&ws_idle()&&!ws_all_idle()&&ws_close(mid_write));
 assert(!ws_open("/workspace",64,&d)&&!ws_next(d,name,a));
 assert(!ws_open("/workspace/local.txt",1,&h));
 assert(ws_remote_close(h)&&ws_remote_close(d));
 assert(!ws_io(h,0,0,data,sizeof data,&count)&&count==13&&!memcmp(data,"removable-one",13));
 assert(!ws_close(h)&&!ws_close(d)&&ws_idle()&&!ws_all_idle());
 mid_write=0;
 if(!interleaved++)fprintf(stderr,"PASS desktop file and directory work between chunks of one SFTP packet\n");
}
#endif
// The isolated console fixture has only a TUN device and no Wi-Fi radio.
int lab_wifi_select(const uint8_t *name,size_t n){(void)name;(void)n;return 0;}
int lab_wifi_join(const uint8_t *name,size_t n,const uint8_t *pmk){
 (void)name;(void)n;(void)pmk;return 0;
}
void lab_board_cancel(unsigned code){
 extern void ws_audit_cancel(void);
 if(code==52){assert(board_phase);board_phase=0;}
 if(code>=20&&code<28)ws_audit_cancel();
}
// Exercise the real report using a synthetic queue on each processor.
static int lab_dma(unsigned op,uint64_t *v){
 static unsigned target,desktop,remote;
 assert(op<=12);
 unsigned core=(op-1)%4;
 int rc=!op?1:core==2?-1:core==3?-2:1;
 if(op&&rc==1){
    if(op<=4)target=desktop=remote=core;
    else if(op<=8)desktop=core;
    else remote=core;
 }
 v[0]=target;v[1]=15;v[2]=8;v[3]=4;v[16]=desktop;v[17]=remote;
 for(unsigned k=0;k<4;k++){v[4+k]=k+1;v[8+k]=12+k;v[12+k]=4294967296ULL+k;}
 return rc;
}
// Fixed boot volume for the real production report formatter.
#include "../../filesystem/volume.h"
enum { STORAGE_REFERENCE, STORAGE_NVME, STORAGE_AHCI, STORAGE_LIVE };
static const struct {uint32_t stage,err,id,ns,pci,read_count;Volume vol;} nv={
    .stage=20,.id=0x503015b7,.ns=1,.pci=0x80010000,.read_count=830,
    .vol={.disk={.bytes=512,.blocks=1953525168,.part=1,.count=532480},.spc=1,
          .bytes={526646,268928},.native_crc=0xdd76d266}
};
static unsigned storage_profile(void){return STORAGE_REFERENCE;}
static int storage_nvme(void){return 1;}
static const char *storage_name(void){return "NVMe";}
#include "../reports/commands.h"
#include "../reports/format.h"
#include "../reports/store.h"
#include "../reports/storage.h"
#include "../reports/dma.h"
int lab_board(unsigned code,unsigned char *out,unsigned cap){
 if(code==69||code==70){
    Report r={out,0,cap};
    storage_report(&r,code==70);
    return r.n;
 }
 if(code>=55&&code<=67){
    Report r={out,0,cap};
    return dma_report(&r,code-55);
 }
 extern int ws_audit(unsigned,unsigned*);
 unsigned a[8]={0};
 if(code==38)return snprintf((char*)out,cap,"SIMD fixture\r\n");
 if(code==37)return snprintf((char*)out,cap,"Copy fixture\r\n");
 if(code==36)return snprintf((char*)out,cap,"Latency fixture\r\n");
 if(code==52){
    if(!board_phase){board_phase=1;return 0;}
    assert(board_phase==2);board_phase=0;
    return snprintf((char*)out,cap,"Read pair resumed after service\r\n");
 }
 if(code>=20&&code<28){
    int rc=ws_audit(code-20,a);
    if(!rc)return 0;
    if(rc>0)return snprintf((char*)out,cap,"exFAT allocation check %u entries %u unreferenced\r\n",a[0],a[2]);
 }
 if(code>=12)return -snprintf((char*)out,cap,"Unavailable\r\n");
 return 0;
}
uint32_t lab_irqs(uint64_t *a){a[0]=2;a[1]=2500000000ULL;a[2]=256;a[4]=1;a[9]=1;a[10]=73;a[11]=91;a[12]=25;a[13]=1250;a[14]=16;a[15]=12;a[16]=1;a[17]=3;a[18]=7;return 3;}
// Exercise the production Ethernet return path with a distinct link
// address per peer port. The network namespace transports IP via TUN.
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef size_t UINTN;
#include "../../network/wire.h"
#include "../../network/return_path.h"
#include "../../network/host.h"
NetworkHost net_host;
int lab_neighbor(unsigned ip,unsigned *hop_out){*hop_out=ip;return 1;}
static uint8_t hop[6]={2,0,0,1,2,0};
static UINT8 rx[1536],tx[1536];
static int borrowed;
// Exercise the real cooperative switch with the C session still parked
// on the foreground stack. A borrowed transport turn must never idle.
static _Alignas(16) uint64_t service_mem[IO_STACK_PAGES*4096/sizeof(uint64_t)];
static uint64_t *saved;
static void transport_loop(void){
 for(;;){
  uint64_t delay=progress_step(progress_arg);
  assert(delay<=1000000);
  io_switch(&saved);
 }
}
static void test_progress(void){
 assert(progress_step&&!servicing&&!borrowed);
 servicing=1;probes=0;
 io_switch(&saved);
 assert(probes==1&&!borrowed&&service_mem[0]==IO_GUARD);
 servicing=0;
}
int lab_read(const unsigned char **buf){
 if(power_probe==1&&!servicing)power_probe=2;
 assert(timer_phase!=2&&timer_phase!=3);
 assert(!borrowed);
 if(!servicing&&rx_check!=RX_VERIFIED)return 0;
 struct pollfd p={.fd=fd,.events=POLLIN};
 if(servicing){
  assert((uintptr_t)&p-(uintptr_t)service_mem<sizeof(service_mem));
  probes++;
 }
 if(poll(&p,1,servicing?0:1)<=0)return 0;
 int n=read(fd,rx+14,1500);
 if(n<28||(rx[23]!=6&&rx[23]!=17))return 0;
 cp(hop+4,rx+34,2);
 wired.addr=0xc0000202;mac[0]=2;mac[5]=2;
 cp(rx,mac,6);cp(rx+6,hop,6);put16(rx+12,0x800);
 int size=tcp_input(rx,n+14);
 if(!size&&net_host.bound&&net_host.bound(rx[23],be16(rx+36)))size=n;
 if(size){
  borrowed=1;*buf=rx+14;
  if(rx_check==FORCE_BORROW){assert(servicing);rx_check=RX_FORWARDED;}
 }
 return size;
}
void lab_release(void){assert(borrowed);borrowed=0;}
unsigned char *lab_tx(void){return tx+14;}
int lab_send(size_t len){
 if(tx[23]==6&&be16(tx+34)==2222){
  if(!tcp_output(tx,len))return 0;
  assert(eq(tx,hop,4)&&eq(tx+4,tx+36,2));
 }
 assert(write(fd,tx+14,len)==(ssize_t)len);return 1;
}
void lab_display(uint32_t id){if(id>=2)fprintf(stderr,"display %u\n",id);}
void lab_fault(void){abort();}
int main(void){
 unsigned char keys[64],seed[32];
 saved=io_frame(service_mem,transport_loop);
 assert(read(0,keys,64)==64 && getrandom(seed,32,0)==32);
 fd=open("/dev/net/tun",O_RDWR);
 struct ifreq ifr={.ifr_name="labtun",.ifr_flags=IFF_TUN|IFF_NO_PI};
 assert(fd>=0 && ioctl(fd,TUNSETIFF,&ifr)==0);
 if(getenv("LAB_TEST_WORKSPACE"))assert(ws_mount());
 extern int ws_usb_mount(unsigned);
 if(getenv("LAB_TEST_USB"))for(unsigned i=0;i<7;i++)assert(ws_usb_mount(i));
#ifdef CHECK_DIRECTORY_BATCH
 client_guards();
#endif
 console_active=1;
 network_session(0xc0000202,getenv("LAB_NO_SSH")?NULL:keys,seed);
 return 1;
}

// Optional regular-file images for isolated integration tests.
static int test_blocks(const char *env,int wr,uint32_t rel,unsigned count,uint8_t *buf){
 const char *path=getenv(env);if(!path)return 0;
 int d=open(path,wr?O_RDWR:O_RDONLY);if(d<0)return 0;
 off_t size=lseek(d,0,SEEK_END),off=(off_t)rel*512;
 size_t len=(size_t)count*512;
 int ok=count && off<=size && len<=(uint64_t)(size-off);
 if(ok&&console_active)test_progress(); // Initial mounts precede network_run.
 if(ok)ok=(wr?pwrite(d,buf,len,off):pread(d,buf,len,off))==(ssize_t)len;
 if(ok&&wr)ok=fsync(d)==0;
 close(d);return ok;
}
void *native_pages(unsigned n){return malloc(n*4096);}
void native_release(void *p){free(p);}
uint64_t native_walltime(void){return time(NULL);}
#ifndef WEB_TUN
// These tests exercise the two inbound sessions without an outbound request.
unsigned lab_web_start(void){return 0;}
int lab_web_route(uint32_t target,uint16_t port){(void)target;(void)port;abort();}
void lab_web_finish(unsigned failure){(void)failure;abort();}
int native_tls_begin(const uint8_t *seed){(void)seed;abort();}
int native_tls_io(uint8_t **ptr,unsigned *size){(void)ptr;(void)size;abort();}
void native_tls_ack(int op,unsigned n){(void)op;(void)n;abort();}
#endif
static const char *const drives[]={"LAB_TEST_USB","LAB_TEST_USB2","LAB_TEST_NT","LAB_TEST_EX","LAB_TEST_PROTECTED","LAB_TEST_DIRTY","LAB_TEST_FAIL"};
uint32_t usb_capacity(unsigned i){
 int d=open(getenv(drives[i]),O_RDONLY);assert(d>=0);
 off_t size=lseek(d,0,SEEK_END);close(d);return size/512;
}
int usb_can_write(unsigned i){return i<7&&i!=4;}
int usb_flush(unsigned i){return i<7&&i!=4&&i!=6;}
int usb_store(unsigned i,uint32_t s,unsigned n,const uint8_t *p){
 return usb_can_write(i)&&test_blocks(drives[i],1,s,n,(uint8_t*)p);
}
int usb_blocks(unsigned i,uint32_t s,unsigned n,uint8_t *p){
 return i<7&&test_blocks(drives[i],0,s,n,p);
}
int lab_blocks(int wr,uint32_t rel,unsigned count,uint8_t *buf){
#ifdef CHECK_DIRECTORY_BATCH
 if(!wr&&overlap==1){
  overlap=2;
  uint8_t b[6];unsigned n=0;
  assert(!ws_io(peer_file,0,2,b,sizeof b,&n)&&n==6&&!memcmp(b,"movabl",6));
 }
#endif
 return test_blocks("LAB_TEST_WORKSPACE",wr,rel,count,buf);
}
int esp_blocks(int wr,uint32_t rel,unsigned count,uint8_t *buf){
 return test_blocks("LAB_TEST_ESP",wr,rel,count,buf);
}
void lab_poweroff(void){fprintf(stderr,"mock poweroff\n");}
void lab_reboot(void){fprintf(stderr,"mock reboot\\n");}
int lab_can_reboot(void){return 1;}
static uint16_t test_order[2]={0,1},test_next;
static int test_has_next;
int lab_boot_read(unsigned kind,unsigned id,uint8_t *b,unsigned cap,uint32_t *attr){
 *attr=7;
 if(kind==0&&cap>=4){memcpy(b,test_order,4);return 4;}
 if(kind==1&&test_has_next&&cap>=2){memcpy(b,&test_next,2);return 2;}
 if(kind==2&&cap>=2){b[0]=b[1]=0;return 2;}
 if(kind==3&&id<2&&cap>=12){memset(b,0,12);b[0]=1;b[6]='T';return 12;}
 return -1;
}
int lab_boot_write(unsigned kind,const uint8_t *b,unsigned n){
 if(kind==0&&n==4){memcpy(test_order,b,4);return 0;}
 if(kind==1&&(n==2||n==0)){test_has_next=n!=0;if(n)memcpy(&test_next,b,2);return 0;}
 return 1;
}
// Deterministic fixtures for the SSH formatter. No privileged reads in userspace.
int lab_speed_ack(uint32_t *state,uint64_t *until){
 if(!(*until)++){return 2;}
 state[2]=lab_cpu_count();return 1;
}
int lab_core(unsigned id,unsigned op,uint64_t *v,uint64_t *ticket){
    if(op&&!ticket[1]++){return 2;}
    static unsigned jobs[CPU_LIMIT];
    if(id>=lab_cpu_count()||op>4||(!id&&op))return 0;
    if(op&&op<4&&jobs[id])return -1;
    if(op)jobs[id]=op==4?0:op;
    v[0]=jobs[id]?100:0;v[1]=id*2;v[2]=v[3]=jobs[id];
    v[4]=1024;v[5]=100000;v[6]=1000;v[8]=1000000;
    return 1;
}
int lab_frequency(uint32_t mhz,uint32_t *state){
  static unsigned target=3100;
  if(mhz)target=mhz;
  state[0]=target;state[1]=0x1c1d1e1f;state[2]=mhz?1:lab_cpu_count();return 1;
}
int lab_telemetry(unsigned mode,uint64_t *v,uint8_t *name){
 if(mode==0){
  memcpy(name,"Fixture CPU",11);
  v[2]=16;v[3]=v[12]=lab_cpu_count();v[4]=2500;v[6]=2500000000ULL;v[8]=2800;v[9]=2;v[10]=1;v[11]=0x011f0c04;
 }else if(mode==1){
  v[0]=100;v[1]=0x80390000;v[2]=0x00380000;
 }else if(mode==3){
  v[0]=0;v[1]=0;v[3]=17;v[7]=1024;v[8]=1;v[10]=795;v[11]=25;
 }else if(mode==2){
  v[0]=2500000000ULL;v[1]=250000000;v[2]=997;v[11]=3;
  v[3]=50;v[4]=12500;v[5]=25000;v[6]=13;v[7]=1;v[9]=1;v[10]=2;
 }else return 0;
 return 1;
}

void lab_sample_cancel(void){timer_phase=0;}
int lab_sample(unsigned mode,uint64_t *v,int first){
 assert(mode==2||mode==3||mode==4||mode==8||mode==10);
 if(first){test_progress();timer_phase=1;return -1;}
 if(timer_phase==3){timer_phase=4;return -1;}
 assert(timer_phase==2);
 timer_phase=0;
 if(mode==4||mode==8||mode==10){
  if(mode==8||mode==10){
   v[1]=965;v[6]=13;v[7]=6;v[8]=1;v[11]=35;
   v[13]=965;v[14]=800;v[15]=1600;v[16]=2000;
  }
  v[0]=2500000000ULL;v[2]=945;v[3]=500;v[4]=1550;v[5]=1830;v[12]=100001;
  return 965;
 }
 if(!lab_telemetry(mode,v,NULL))return 0;
 v[12]=mode==3?10000:100000;
 return mode==3?100:997;
}

// Feed the production formatter the same deterministic desktop and NIC state.
#include "version.h"
static const struct { unsigned width,height; } screen={1920,1080};
static const struct { unsigned mhz; } panel={3100};
static unsigned frequency_limit(void){return 3100;}
static const unsigned monitor_mhz=2800;
static unsigned link_mbps(void){return 1000;}
static unsigned acks,icmp_out,frames,sent,dropped,overflows,dma_coherent,swaps,flush_lines,tx_busy;
static struct {unsigned b;} boot_cpu;
#define cpu_leaf(a,b) boot_cpu
static const struct {int common;} virt={0};
#include "../reports/monitor.h"
#undef cpu_leaf
#undef SAY
#undef DEC
#undef HEX
#undef ENDL
