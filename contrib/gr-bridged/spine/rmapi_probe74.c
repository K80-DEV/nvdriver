// SPDX-License-Identifier: MIT
/* rmapi_probe74.c -- round-68 A/B placement+refresh discriminator: QMD dispatch TWO TSGs, one channel each group=hva (construction), rings in DEFAULT space, channels +0x1c=0
 * (design: round8-designs.md). Deltas vs probe14, all source-grounded:
 *   Ladder = probe20 masked-PUT baseline. This round: explicit GROUP returns (vas word 0),
 *   TWO channels under it with own USERD/ring/PB/SEM (range extended to 8 pages), one
 *   BIND each, ONE SCHEDULE, both payloads distinct, both must execute, then one replay
 *   each. Design: round14-designs.md.
 *   V2: LAUNCH_DMA word 0x00000004 -> 0x0000000C (SEMAPHORE_ONE_WORD, Lane B R1).
 *   V3: copy object class 0xC5B5 -> 0xC3B5 (TURING_DMA_COPY_A; matches SET_OBJECT,
 *       Lane B R2 / Lane C #5).
 * Added instrumentation: fast 20 ms GET/PUT sampling x10 right after SCHEDULE;
 * M3 slice = 10 s idle -> entry republish -> second kick -> 2 s watch.
 * Everything else probe14-identical. Params printed AS SENT.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define CTL_NODE "/dev/nvidia-rs-rmapi-ctl"
#define ESC(nr,size) _IOC(_IOC_READ|_IOC_WRITE,'F',(nr),(size))
#define NVRM_ALLOC 0x2bu
#define NVRM_FREE 0x29u
#define NVRM_CTRL 0x2au
#define NVRM_MAP_DMA 0x57u
#define NVRM_MAP_MEM 0x4eu

#define CLASS_DEVICE 0x80u
#define CLASS_SUBDEVICE 0x2080u
#define CLASS_GROUP 0xa06cu
#define CLASS_VASPACE 0x90f1u
#define CLASS_VIDEO 0x40u
#define CLASS_SYSTEM 0x3eu
#define CLASS_VIRTUAL 0x50a0u
#define CLASS_COPY_TURING 0xc5b5u   /* TURING_DMA_COPY_A per tree arch_classes() pairs */
#define CHAN_TURING 0xc46fu
#define CLASS_USERMODE_TURING 0xc461u
#define CHANNEL_PARAMS 368u
#define MEMORY_PARAMS 128u
#define VASPACE_PARAMS 56u
#define GROUP_PARAMS 20u
#define COPY_PARAMS 8u
#define ENGINE_COPY0_NV2080 9u
#define FRAME_64K 0x10000ull
#define RANGE_BYTES (24*FRAME_64K)
#define USERD_BYTES 512ull
#define GP_GET_OFF 0x88u
#define GP_PUT_OFF 0x8cu
#define WINDOW_DOORBELL_OFF 0x90
#define CMD_CHANNEL_BIND      0xa06f0104u
#define CMD_CHANNEL_SCHEDULE  0xa06f0103u
#define CMD_WORK_SUBMIT_TOKEN 0xc36f0108u
#define CMD_CHANNEL_STOP      0xa06f0112u
#define CMD_EVICT_CTX         0x2080012cu

static inline void sfence(void){ asm volatile("sfence":::"memory"); }
#define SUBCH_CE 4u
#define M_SET_OBJECT 0u
#define M_SEM_A 0x240u
#define M_LAUNCH 0x300u
/* TRANSFER_NONE | FLUSH_ENABLE | SEMAPHORE_ONE_WORD (TYPE_SYS=0) = 0x0C */
#define LAUNCH_FLAGS ((1u<<2)|(1u<<3))
static uint32_t minc(uint32_t sub,uint32_t addr,uint32_t n){
    return (1u<<29)|((n&0x1fffu)<<16)|((sub&7u)<<13)|((addr>>2)&0xfffu); }
static volatile uint32_t *G_bell, *G_pb; static volatile uint64_t *G_ring;
static volatile uint32_t *G_userd, *G_semw; static uint64_t G_e1, G_e2; static uint32_t G_chid;
/* one replay push: rewrite payload, entry at PUT%64, PUT++, flush, doorbell, watch */
static int push_watch(uint32_t pay,uint32_t target_get,const char*tag){
    uint32_t put=G_userd[GP_PUT_OFF/4]; uint32_t idx=put%64u;
    G_pb[5]=pay; __sync_synchronize(); sfence();
    G_ring[idx]=0; sfence(); G_ring[idx]=G_e1; __sync_synchronize(); sfence();
    G_userd[GP_PUT_OFF/4]=put+1; __sync_synchronize(); sfence();
    printf("P55 %s payload=%08x idx=%u PUT %u->%u; ring.\n",tag,pay,idx,put,put+1);
    *G_bell=G_chid; sfence();
    int got_get=0,got_sem=0,t;
    for(t=0;t<15;t++){ usleep(100000);__sync_synchronize();
        got_get |= G_userd[GP_GET_OFF/4]>=target_get;
        got_sem |= G_semw[0]==pay;
        if(got_get&&got_sem) break; }
    printf("P55 %s RESULT get=%u/%u sem=%08x want=%08x -> %s\n",tag,
           G_userd[GP_GET_OFF/4],target_get,G_semw[0],pay,
           (got_get&&got_sem)?"EXECUTED":"silent");
    return got_get&&got_sem; }
static uint32_t G_rawput=1; static uint32_t G_base2=0;            /* raw running index; USERD gets it masked */
static uint32_t push_now(uint32_t pay){
    uint32_t put=G_rawput; uint32_t idx=put&63u;
    G_pb[5]=pay; __sync_synchronize(); sfence();
    G_ring[idx]=0; sfence(); G_ring[idx]=G_e1; __sync_synchronize(); sfence();
    G_userd[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
    *G_bell=G_chid; sfence();
    G_rawput=put+1;
    return put+1; }
static int watch_sem(uint32_t pay,int steps100ms){
    int t; for(t=0;t<steps100ms;t++){ usleep(100000);__sync_synchronize();
        if(G_semw[0]==pay) return 1; }
    return 0; }
static int watch_until(uint32_t target,uint32_t pay,int steps100ms){
    int ok=0,t; for(t=0;t<steps100ms;t++){ usleep(100000);__sync_synchronize();
        ok = (G_userd[GP_GET_OFF/4]>=target) && (G_semw[0]==pay); if(ok) break; }
    return ok; }

struct version { uint32_t cmd,reply; char text[64]; };
struct card { uint8_t valid,pad[3]; uint32_t domain; uint8_t bus,slot,function,pad2;
    uint16_t vendor,device; uint32_t gpu_id; uint16_t irq,pad3;
    uint64_t reg,reg_size,fb,fb_size; uint32_t minor; uint8_t name[10],pad4[2]; };
struct nvos00 { uint32_t root,parent,object,status; };
struct nvos64 { uint32_t root,parent,object,klass; uint64_t params,rights;
    uint32_t size,flags,status,pad; };
struct nvos46 { uint32_t client,pad_a,dma,handle; uint64_t mem_offset,req_len;
    uint64_t pad_b[2]; uint64_t va; uint32_t status,pad_c; };
struct nvos33 { uint32_t client,device,handle; uint32_t pad_a;
    uint64_t offset,length,address; uint32_t status,sent; int32_t descriptor; uint32_t tail; };
struct nvos54 { uint32_t client,object,cmd,flags; uint64_t params; uint32_t size,status; };
_Static_assert(sizeof(struct nvos33)==56,"nv33");
_Static_assert(sizeof(struct nvos46)==64,"nv46");
_Static_assert(sizeof(struct nvos64)==48,"nv64");
_Static_assert(sizeof(struct nvos54)==32,"nv54");

static unsigned checks,failed,obs,mismatch;
static void dumpw(const char*w,const void*b,size_t n){const uint8_t*p=b;size_t i;
    printf("P55 %s:",w);for(i=0;i+4<=n;i+=4)printf(" %08x",*(const uint32_t*)(p+i));printf("\n");}
static uint64_t rd64(const void*b,size_t o){uint64_t v;memcpy(&v,(const uint8_t*)b+o,8);return v;}
static void wr64(void*b,size_t o,uint64_t v){memcpy((uint8_t*)b+o,&v,8);}
static void wr32(void*b,size_t o,uint32_t v){memcpy((uint8_t*)b+o,&v,4);}
static uint32_t rd32(const void*b,size_t o){uint32_t v;memcpy(&v,(const uint8_t*)b+o,4);return v;}
static void send_words(const char*tag,const void*p,size_t n)
{ const uint8_t*b=p;size_t i;printf("P55 SENT(%s):",tag);
  for(i=0;i<n;i++)printf(" %02x",b[i]);printf("\n"); }
static int gp_entry_kernel(uint64_t va,uint32_t dwords,int priv,uint64_t*out){
    if(va&3||!dwords)return -1;
    if(va+(uint64_t)dwords*4-1>((1ull<<40)-1))return -3;
    uint32_t lo=(uint32_t)va&~3u;
    uint32_t hi=((va>>32)&0xffu)|(priv?(1u<<8):0u)|((dwords&0x1fffffu)<<10);
    *out=(uint64_t)lo|((uint64_t)hi<<32);return 0;}
static void qfield(uint32_t*w,uint16_t low,uint8_t width,uint32_t v){
    uint32_t idx=low/32u, sh=low%32u, mask=0xffffffffu>>(32u-width);
    w[idx]=(w[idx]&~(mask<<sh))|((v&mask)<<sh); }
static void write_qmd(uint32_t*w,uint64_t code,uint64_t cst,uint64_t out,uint64_t comp,uint32_t pay){
    int k; for(k=0;k<64;k++) w[k]=0;
    { int bits[10]={134,138,186,187,188,189,190,191,366,378}; for(k=0;k<10;k++) qfield(w,bits[k],1,1); }
    qfield(w,368,2,1); qfield(w,384,32,1); qfield(w,416,16,1); qfield(w,448,16,1);
    qfield(w,562,7,3); qfield(w,569,7,25); qfield(w,576,4,2); qfield(w,580,4,2);
    qfield(w,592,16,64); qfield(w,608,16,1); qfield(w,624,16,1); qfield(w,640,1,1);
    qfield(w,648,9,8); qfield(w,657,7,3);
    qfield(w,736,32,(uint32_t)comp); qfield(w,768,8,(uint32_t)(comp>>32));
    qfield(w,799,1,1); qfield(w,800,32,pay);
    qfield(w,1024,32,(uint32_t)cst); qfield(w,1056,17,(uint32_t)(cst>>32));
    qfield(w,1074,1,1); qfield(w,1075,13,23);
    qfield(w,1536,32,(uint32_t)code); qfield(w,1568,17,(uint32_t)(code>>32)); }
static void write_cst(uint32_t*w,uint64_t out,uint32_t seed){
    int k; for(k=0;k<92;k++) w[k]=0;
    w[0]=64; w[1]=1; w[2]=1; w[0x160/4]=(uint32_t)out; w[0x164/4]=(uint32_t)(out>>32);
    w[0x168/4]=seed; w[0x16c/4]=64; }

static uint32_t do_alloc(int f,uint32_t root,uint32_t parent,uint32_t obj,
                         uint32_t klass,void*p,size_t sz)
{ struct nvos64 a;memset(&a,0,sizeof a);
  a.root=root;a.parent=parent;a.object=obj;a.klass=klass;
  a.params=(uint64_t)(uintptr_t)p;a.size=(uint32_t)sz;a.status=0xdddddddd;
  return ioctl(f,ESC(NVRM_ALLOC,sizeof a),&a)!=0?0xffffffffu:a.status; }
static uint32_t do_free(int f,uint32_t root,uint32_t parent,uint32_t obj)
{ struct nvos00 x={root,parent,obj,0xdddddddd};
  return ioctl(f,ESC(NVRM_FREE,sizeof x),&x)!=0?0xffffffffu:x.status; }
static int do_ctrl(int f,uint32_t client,uint32_t obj,uint32_t cmd,
                   void*p,uint32_t sz,uint32_t*status_out,int*saved_errno)
{ struct nvos54 c;memset(&c,0,sizeof c);
  c.client=client;c.object=obj;c.cmd=cmd;c.flags=0;
  c.params=(uint64_t)(uintptr_t)p;c.size=sz;c.status=0xdddddddd;
  errno=0;
  int r=ioctl(f,ESC(NVRM_CTRL,sizeof c),&c);
  if(status_out)*status_out=c.status;
  if(saved_errno)*saved_errno=errno;
  return r; }

static int map_sysmem_obj(int fd,int sparefd,uint32_t client,uint32_t hdev,
                          uint32_t handle,size_t len,void **out)
{
    struct nvos33 q;memset(&q,0,sizeof q);
    q.client=client;q.device=hdev;q.handle=handle;q.length=len;q.descriptor=sparefd;
    int r=ioctl(fd,ESC(NVRM_MAP_MEM,sizeof q),&q);
    if(r!=0||q.status!=0) return -(int)(r?q.status|0x10000000u:q.status);
    void*mm=mmap(NULL,len,PROT_READ|PROT_WRITE,MAP_SHARED,sparefd,0);
    close(sparefd);
    if(mm==MAP_FAILED) return -9999;
    *out=mm;
    return 0;
}

int main(void){
    struct version v; struct card cards[32];
    uint8_t devp[56] __attribute__((aligned(8)));
    static uint8_t chan[CHANNEL_PARAMS] __attribute__((aligned(8)));
    uint8_t grp[GROUP_PARAMS] __attribute__((aligned(8)));
    uint8_t mem[MEMORY_PARAMS] __attribute__((aligned(8)));
    uint8_t vap[VASPACE_PARAMS] __attribute__((aligned(8)));
    const uint32_t hdev=0x5c000001,hsub=0x5c000002,hva=0x5c000015,hgrp=0x5c000010,hgrp2=0x5c00001b,
        hch=0x5c000011,hcopy=0x5c000012,huobj=0x5c000014,hsem=0x5c000020,
        hpb=0x5c000021,hring=0x5c000022,hvirt=0x5c000030,hum=0x5c000040,
        hch2=0x5c000018,hcopy2=0x5c000019,huobj2=0x5c00001a,hpb2=0x5c000023,
        hring2=0x5c000024,hsem2=0x5c000025,hvdef=0x5c000016,hvirt2=0x5c000032,
        hgrp3=0x5c000050,hch3=0x5c000051,hgr3d=0x5c000052,huobj3=0x5c000053,
        hpb3=0x5c000054,hring3=0x5c000055,hsem3=0x5c000056,
        hgrp4=0x5c000060,hch4=0x5c000061,hgr4d=0x5c000062,huobj4=0x5c000063,
        hpb4=0x5c000064,hring4=0x5c000065,hsem4=0x5c000066,
        hcode=0x5c000070,hcst=0x5c000071,hout=0x5c000072,hqmd=0x5c000073,hcomp=0x5c000074,
        hmthdS=0x5c000480,hcomp9=0x5c000481;
    volatile uint32_t *mpb=NULL,*mring=NULL,*msem=NULL,*mud=NULL,*mwin=NULL;
    volatile uint32_t *mpb2=NULL,*mring2=NULL,*msem2=NULL,*mud2=NULL;
    volatile uint32_t *mpb3=NULL,*mring3=NULL,*msem3=NULL,*mud3=NULL;
    volatile uint32_t *mpb4=NULL,*mring4=NULL,*msem4=NULL,*mud4=NULL;
    volatile uint32_t *mcomp9=NULL; int gfd9=-1;
    volatile uint32_t *mcode=NULL,*mcst=NULL,*mout=NULL,*mqmd=NULL,*mcomp=NULL;
    int fd,gpfd=-1,gpfd2=-1,gpfd3=-1,gpfd4=-1,gpfd5=-1,gpfd6=-1,gpfd7=-1,gpfd8=-1,gpfd9=-1,gpfd10=-1,gfd=-1,i,minor=-1;
    uint32_t client=0,st=0,chid=0,chid2=0,chid3=0,chid4=0;
    uint64_t VA_PB=0,VA_RING=0,VA_SEM=0,VA_PB2=0,VA_RING2=0,VA_SEM2=0,VA_PB3=0,VA_RING3=0,VA_SEM3=0,VA_PB4=0,VA_RING4=0,VA_SEM4=0,VA_CODE=0,VA_CST=0,VA_OUT=0,VA_QMD=0,VA_COMP=0,VA_PBX=0,VA_COMP9=0,VA_COMP9PHYS=0;
    uint64_t seed=0x5EED0000C0FFEEull^((uint64_t)getpid()<<16)^(uint64_t)time(NULL);
    if(!(seed>>32))seed|=0x10000000ull;
    if(!(seed&0xffffffffull))seed|=1;
    const uint32_t pay_lo=(uint32_t)(seed^0x00C0FFEEull);

    printf("P55 start pid=%d seed=%016llx payload_word=%08x\n",
           (int)getpid(),(unsigned long long)seed,pay_lo);
    fd=open(CTL_NODE,O_RDWR|O_CLOEXEC); if(fd<0)return 1;
    memset(&v,0,sizeof v); strcpy(v.text,"580.178.04"); ioctl(fd,ESC(0xd2,sizeof v),&v);
    memset(cards,0xa5,sizeof cards);
    if(ioctl(fd,ESC(0xc8,sizeof cards),cards)!=0)return 1;
    for(i=0;i<32;i++)if(cards[i].valid==1){minor=cards[i].minor;break;}
    char path[64]; snprintf(path,sizeof path,"/dev/nvidia-rs-rmapi-gpu%u",minor);
    gfd=open(path,O_RDWR|O_CLOEXEC);
    gpfd=open(path,O_RDWR|O_CLOEXEC);
    gpfd2=open(path,O_RDWR|O_CLOEXEC);
    gpfd3=open(path,O_RDWR|O_CLOEXEC);
    gpfd4=open(path,O_RDWR|O_CLOEXEC); gpfd5=open(path,O_RDWR|O_CLOEXEC); gpfd6=open(path,O_RDWR|O_CLOEXEC);
    gpfd7=open(path,O_RDWR|O_CLOEXEC); gpfd8=open(path,O_RDWR|O_CLOEXEC); gpfd9=open(path,O_RDWR|O_CLOEXEC);
    gpfd10=open(path,O_RDWR|O_CLOEXEC);
    printf("P55 fds g=%d p=%d p2=%d p3=%d p4=%d p5=%d p6=%d p7=%d p8=%d p9=%d\n",
           gfd,gpfd,gpfd2,gpfd3,gpfd4,gpfd5,gpfd6,gpfd7,gpfd8,gpfd9);
    if(gfd<0||gpfd<0||gpfd2<0||gpfd3<0||gpfd4<0||gpfd5<0||gpfd6<0||gpfd7<0||gpfd8<0||gpfd9<0)return 3;
    { struct nvos64 r;memset(&r,0,sizeof r); r.status=0xdddddddd;
      if(ioctl(fd,ESC(NVRM_ALLOC,sizeof r),&r)||r.status){failed++;goto down;}
      client=r.object; }
    printf("P55 root=%x\n",client);

    memset(devp,0,sizeof devp);
    st=do_alloc(fd,client,client,hdev,CLASS_DEVICE,devp,sizeof devp);
    if(st){ wr32(devp,0,0); st=do_alloc(fd,client,client,hdev,CLASS_DEVICE,devp,sizeof devp); }
    printf("P55 device=%x\n",st); if(st){failed++;goto down;}
    { uint32_t w=0; st=do_alloc(fd,client,hdev,hsub,CLASS_SUBDEVICE,&w,4);
      printf("P55 subdevice=%x\n",st); if(st){failed++;goto down;} }
    memset(vap,0,sizeof vap);
    st=do_alloc(fd,client,hdev,hva,CLASS_VASPACE,vap,sizeof vap);
    printf("P55 vaspace=%x base=%llx size=%llx\n",st,
           (unsigned long long)(st?0:rd64(vap,0x28)),
           (unsigned long long)(st?0:rd64(vap,0x08)));
    if(st){failed++;goto down;}
    { uint8_t vd[VASPACE_PARAMS] __attribute__((aligned(8))); memset(vd,0,sizeof vd);
      wr32(vd,0,3u); /* INDEX 3 = device default space */
      st=do_alloc(fd,client,hdev,hvdef,CLASS_VASPACE,vd,sizeof vd);
      printf("P55 vaspace-index3=%x echo0=%x\n",st,rd32(vd,0));
      if(st){failed++; printf("P55 N1 index3 refused\n"); goto down; } }
    memset(mem,0,sizeof mem); wr32(mem,0x00,client);
    wr64(mem,0x40,USERD_BYTES); wr64(mem,0x48,FRAME_64K);
    st=do_alloc(fd,client,hdev,huobj,CLASS_VIDEO,mem,sizeof mem);
    { uint64_t off=rd64(mem,0x50);
      printf("P55 video-userd=%x off=%llx align=%llx\n",st,(unsigned long long)off,
             (unsigned long long)rd64(mem,0x48));
      if(st||(off&(FRAME_64K-1))){failed++;goto down;} }
    memset(mem,0,sizeof mem); wr32(mem,0x00,client);
    wr64(mem,0x40,USERD_BYTES); wr64(mem,0x48,FRAME_64K);
    st=do_alloc(fd,client,hdev,huobj2,CLASS_VIDEO,mem,sizeof mem);
    printf("P55 video-userd2=%x off2=%llx\n",st,(unsigned long long)rd64(mem,0x50));
    if(st){failed++;goto down;}
    memset(grp,0,sizeof grp); wr32(grp,0x08,hva); wr32(grp,0x0c,ENGINE_COPY0_NV2080);
    st=do_alloc(fd,client,hdev,hgrp,CLASS_GROUP,grp,sizeof grp);
    printf("P55 group(vas=hva) st=%x echo=[%08x %08x]\n",st,rd32(grp,8),rd32(grp,12));
    if(st){failed++;goto down;}
    memset(grp,0,sizeof grp); wr32(grp,0x08,hva); wr32(grp,0x0c,ENGINE_COPY0_NV2080);
    st=do_alloc(fd,client,hdev,hgrp2,CLASS_GROUP,grp,sizeof grp);
    printf("P55 group2(vas=hva) st=%x echo=[%08x %08x]\n",st,rd32(grp,8),rd32(grp,12));
    if(st){failed++;goto down;}
    printf("P55 TWO TSGs: ch1 under hgrp, ch2 under hgrp2\n");
    { const struct{uint32_t h;const char*n;}sm[3]={ {hsem,"SEM"},{hpb,"PB"},{hring,"RING"} };
      for(i=0;i<3;i++){ memset(mem,0,sizeof mem); wr32(mem,0x00,client);
        wr32(mem,0x18,0x06000000u); wr64(mem,0x40,FRAME_64K); wr64(mem,0x48,FRAME_64K);
        st=do_alloc(fd,client,hdev,sm[i].h,CLASS_SYSTEM,mem,sizeof mem);
        printf("P55 sysmem %s=%x phys=%llx\n",sm[i].n,st,
               (unsigned long long)rd64(mem,0x50));
        if(st){failed++;goto down;} } }
    { const struct{uint32_t h;const char*n;}sm2[3]={ {hsem2,"SEM2"},{hpb2,"PB2"},{hring2,"RING2"} };
      for(i=0;i<3;i++){ memset(mem,0,sizeof mem); wr32(mem,0x00,client);
        wr32(mem,0x18,0x06000000u); wr64(mem,0x40,FRAME_64K); wr64(mem,0x48,FRAME_64K);
        st=do_alloc(fd,client,hdev,sm2[i].h,CLASS_SYSTEM,mem,sizeof mem);
        printf("P55 sysmem %s=%x phys=%llx\n",sm2[i].n,st,
               (unsigned long long)rd64(mem,0x50));
        if(st){failed++;goto down;} } }
    VA_PB=0x120000000ull;
    printf("P55 default-range dropped; hva fixed base=%llx\n",(unsigned long long)VA_PB);
    VA_RING=VA_PB+FRAME_64K; VA_SEM=VA_PB+2*FRAME_64K;
    { uint8_t m2[MEMORY_PARAMS] __attribute__((aligned(8))); memset(m2,0,sizeof m2);
      wr32(m2,0x00,client); wr32(m2,0x08,0x00080010u); /* VIRTUAL|FIXED */
      wr64(m2,0x40,RANGE_BYTES); wr64(m2,0x50,VA_PB); wr32(m2,0x6c,hva);
      st=do_alloc(fd,client,hdev,hvirt2,CLASS_VIRTUAL,m2,sizeof m2);
      printf("P55 range2(hva,fixed@%llx)=%x echo50=%llx\n",(unsigned long long)VA_PB,st,
             (unsigned long long)rd64(m2,0x50));
      if(st){failed++;goto down;} }
    VA_PB2=VA_PB+3*FRAME_64K; VA_RING2=VA_PB+4*FRAME_64K; VA_SEM2=VA_PB+5*FRAME_64K;

    memset(chan,0,sizeof chan);
    wr64(chan,0x08,VA_RING); wr32(chan,0x10,64); wr32(chan,0x20,huobj);
    wr32(chan,0x1c,0u);              /* W1: default space (stock kernel-channel shape) */
    printf("P55 chan-params ring=%llx entries=%x userd=%x vas@1c=%x\n",
           (unsigned long long)rd64(chan,0x08),rd32(chan,0x10),rd32(chan,0x20),
           rd32(chan,0x1c));
    st=do_alloc(fd,client,hgrp,hch,CHAN_TURING,chan,CHANNEL_PARAMS);   /* member 1 of group */
    chid=rd32(chan,0x84);
    printf("P55 channel=%x chid=%u ring=%llx entries=%x userd=%x vas_echo=%x\n",st,chid,
           (unsigned long long)rd64(chan,0x08),rd32(chan,0x10),rd32(chan,0x20),
           rd32(chan,0x1c));
    if(st){failed++;printf("P55 E1 channel refused status=%x (0x1f => +0x1c rejected)\n",st);
           goto down;}
    checks++;
    if(chid>=4096){failed++;printf("P55 token range fail\n");goto down;}
    { uint32_t cp[2]={1,ENGINE_COPY0_NV2080};
      st=do_alloc(fd,client,hch,hcopy,CLASS_COPY_TURING,cp,sizeof cp);
      printf("P55 copy(class c5b5)=%x\n",st); }
    { static uint8_t chan2[CHANNEL_PARAMS] __attribute__((aligned(8)));
      memset(chan2,0,sizeof chan2);
      wr64(chan2,0x08,VA_RING2); wr32(chan2,0x10,64); wr32(chan2,0x14,(1u<<4)|(1u<<28)); wr32(chan2,0x20,huobj2); wr32(chan2,0x1c,0u); /* S19: runqueue1 + THREAD_ONE (veid1) */
      st=do_alloc(fd,client,hgrp2,hch2,CHAN_TURING,chan2,CHANNEL_PARAMS);
      chid2=rd32(chan2,0x84); printf("P55 channel2=%x chid2=%u\n",st,chid2);
      if(st){failed++;goto down;}
      { uint32_t cp2[2]={1,ENGINE_COPY0_NV2080};
        uint32_t s2=do_alloc(fd,client,hch2,hcopy2,CLASS_COPY_TURING,cp2,sizeof cp2);
        printf("P55 copy2=%x\n",s2); } }

    { const struct{uint32_t h;uint64_t v;const char*n;uint32_t d;}mp[]=
        {{hpb,VA_PB,"PBh",hvirt2},{hring,VA_RING,"RINGh",hvirt2},{hsem,VA_SEM,"SEMh",hvirt2},
         {hpb2,VA_PB2,"PB2h",hvirt2},{hring2,VA_RING2,"RING2h",hvirt2},{hsem2,VA_SEM2,"SEM2h",hvirt2}};
      for(i=0;i<6;i++){ struct nvos46 q;memset(&q,0,sizeof q);
        q.client=client;q.pad_a=hdev;q.dma=mp[i].d;q.handle=mp[i].h;q.mem_offset=0;
        q.req_len=FRAME_64K;q.va=mp[i].v;
        int r=ioctl(fd,ESC(NVRM_MAP_DMA,sizeof q),&q);
        printf("P55 MAP_DMA %s r=%d st=%x va=%llx\n",mp[i].n,r,q.status,
               (unsigned long long)q.va);
        if(r||q.status){failed++;goto window;} } }
window:

    st=do_alloc(fd,client,hsub,hum,CLASS_USERMODE_TURING,NULL,0);
    printf("P55 usermode-window alloc status=%x\n",st);
    obs++;
    if(st!=0){ failed++; printf("P55 window alloc refused -> kick leg cannot run\n"); goto cpumaps; }
    {
        struct nvos33 q;memset(&q,0,sizeof q);
        q.client=client;q.device=hdev;q.handle=hum;q.length=0x10000;q.descriptor=gfd;
        int r=ioctl(fd,ESC(NVRM_MAP_MEM,sizeof q),&q);
        dumpw("window-map reply",&q,sizeof q);
        obs++;
        if(r!=0||q.status!=0){ failed++; printf("P55 WINDOW MAP REFUSED\n"); goto cpumaps; }
        void*w=mmap(NULL,0x10000,PROT_READ|PROT_WRITE,MAP_SHARED,gfd,0);
        if(w==MAP_FAILED){ failed++; printf("P55 window mmap errno=%d\n",errno); goto cpumaps; }
        mwin=(volatile uint32_t*)w;
        printf("P55 doorbell window mapped at cpu=%p (BAR0+0xbb0000 region)\n",w);
    }
cpumaps:
    ;
    {
        volatile uint32_t *tmps[6]; int rcs[6];
        const uint32_t hs[6]={hpb,hring,hsem,hpb2,hring2,hsem2};
        const char*ns[6]={"PB","RING","SEM","PB2","RING2","SEM2"};
        for(i=0;i<6;i++){ tmps[i]=NULL; }
        for(i=0;i<6;i++){
            int sp=open(CTL_NODE,O_RDWR|O_CLOEXEC);
            if(sp<0){printf("P55 spare open fail %d\n",errno);failed++;goto udmap;}
            rcs[i]=map_sysmem_obj(fd,sp,client,hdev,hs[i],FRAME_64K,(void**)&tmps[i]);
            if(rcs[i]){printf("P55 sysmem-map %s rc=%d\n",ns[i],rcs[i]);failed++;goto udmap;}
            printf("P55 mmap %s -> %p\n",ns[i],(void*)tmps[i]); }
        mpb=tmps[0]; mring=tmps[1]; msem=tmps[2];
        mpb2=tmps[3]; mring2=tmps[4]; msem2=tmps[5];
    }
udmap:
    ;
    { struct nvos33 q;memset(&q,0,sizeof q);
      q.client=client;q.device=hdev;q.handle=huobj;q.length=FRAME_64K;q.descriptor=gpfd;
      int r=ioctl(fd,ESC(NVRM_MAP_MEM,sizeof q),&q);
      printf("P55 userd-MAP r=%d st=%x\n",r,q.status);
      if(r!=0||q.status!=0){failed++;goto down;}
      void*um=mmap(NULL,FRAME_64K,PROT_READ|PROT_WRITE,MAP_SHARED,gpfd,0);
      if(um==MAP_FAILED){failed++;printf("P55 userd-mmap errno=%d\n",errno);goto down;}
      mud=(volatile uint32_t*)um; }
    { struct nvos33 q;memset(&q,0,sizeof q);
      q.client=client;q.device=hdev;q.handle=huobj2;q.length=FRAME_64K;q.descriptor=gpfd2;
      int r=ioctl(fd,ESC(NVRM_MAP_MEM,sizeof q),&q);
      printf("P55 userd2-MAP r=%d st=%x\n",r,q.status);
      if(r!=0||q.status!=0){failed++;goto down;}
      void*um=mmap(NULL,FRAME_64K,PROT_READ|PROT_WRITE,MAP_SHARED,gpfd2,0);
      if(um==MAP_FAILED){failed++;printf("P55 userd2-mmap errno=%d\n",errno);goto down;}
      mud2=(volatile uint32_t*)um; }
    checks++;
    if(!mpb||!mring||!msem||!mud||!mwin||!mud2){failed++;printf("P55 prereq miss mpb=%p mring=%p msem=%p mud=%p mwin=%p mud2=%p\n",(void*)mpb,(void*)mring,(void*)msem,(void*)mud,(void*)mwin,(void*)mud2);goto down;}
    printf("P55 userd state: GET=%08x PUT=%08x (ch2 GET=%08x PUT=%08x)\n",
           mud[GP_GET_OFF/4],mud[GP_PUT_OFF/4],mud2[GP_GET_OFF/4],mud2[GP_PUT_OFF/4]);
    volatile uint64_t *ring64=(volatile uint64_t*)mring,*sem64=(volatile uint64_t*)msem;
    sem64[0]=seed; sfence(); checks++;
    if(sem64[0]!=seed){failed++;printf("P55 seed verify fail\n");goto down;}
    printf("P55 semaphore seeded (%016llx)\n",(unsigned long long)sem64[0]);
    { volatile uint64_t *sem64b=(volatile uint64_t*)msem2; sem64b[0]=seed^0x9E3779B97F4A7C15ull; sfence();
      if(mud2[GP_GET_OFF/4]!=0||mud2[GP_PUT_OFF/4]!=0) printf("P55 note: ch2 userd not zero\n");
      printf("P55 sem2 seeded (%016llx)\n",(unsigned long long)sem64b[0]); }

    /* ---- publish, kernel recipe (launch word now 0x0C) ---- */
    { size_t L=0; uint32_t pbw[8];
      pbw[L++]=minc(SUBCH_CE,M_SET_OBJECT,1);
      pbw[L++]=0xC3B5u;
      pbw[L++]=minc(SUBCH_CE,M_SEM_A,3);
      pbw[L++]=(uint32_t)((VA_SEM>>32)&0x1ffffull);
      pbw[L++]=(uint32_t)(VA_SEM&0xffffffffull);
      pbw[L++]=pay_lo;
      pbw[L++]=minc(SUBCH_CE,M_LAUNCH,1);
      pbw[L++]=LAUNCH_FLAGS;
      for(size_t k=0;k<L;k++) mpb[k]=pbw[k];
      __sync_synchronize(); sfence();
      uint64_t e1; int grc=gp_entry_kernel(VA_PB,(uint32_t)L,1,&e1);
      checks++; if(grc){failed++;printf("P55 gp_entry rc=%d\n",grc);goto down;}
      { uint32_t base=mud[GP_GET_OFF/4]; printf("P55 ch1 base GET=%u\n",base);
        G_rawput=base; ring64[base&63u]=0; sfence(); ring64[base&63u]=e1; __sync_synchronize(); sfence(); }
      dumpw("PB published",(const void*)mpb,L*4);
      printf("P55 entry=%016llx dwords=%zu priv=1 launch=%08x\n",
             (unsigned long long)e1,L,LAUNCH_FLAGS);
      uint32_t put0=G_rawput;
      mud[GP_PUT_OFF/4]=(put0+1)&63u; __sync_synchronize(); sfence();
      G_rawput=put0+1;
      printf("P55 published PUT raw %u->%u mask=%08x\n",put0,G_rawput,mud[GP_PUT_OFF/4]);
      obs++;
      { const uint32_t pay2=pay_lo^0x77777777u; volatile uint64_t *ring64b=(volatile uint64_t*)mring2;
        for(size_t k=0;k<L;k++) mpb2[k]=pbw[k];
        mpb2[3]=(uint32_t)((VA_SEM2>>32)&0x1ffffull); mpb2[4]=(uint32_t)(VA_SEM2&0xffffffffull);
        mpb2[5]=pay2;
        __sync_synchronize(); sfence();
        if(gp_entry_kernel(VA_PB2,(uint32_t)L,1,&G_e2)){failed++;printf("P55 gp_entry2\n");goto down;}
        uint32_t base2=mud2[GP_GET_OFF/4]; G_base2=base2; printf("P55 ch2 base GET=%u\n",base2);
        ring64b[base2&63u]=0; sfence(); ring64b[base2&63u]=G_e2; __sync_synchronize(); sfence();
        printf("P55 PB2 published entry=%016llx pay2=%08x\n",(unsigned long long)G_e2,pay2);
        { uint32_t put0b=base2; mud2[GP_PUT_OFF/4]=(put0b+1)&63u; __sync_synchronize(); sfence();
          printf("P55 published PUT2 raw %u->%u\n",put0b,put0b+1); }
        obs++; }

      uint32_t getA=mud[GP_GET_OFF/4]; uint64_t semA=sem64[0];
      uint32_t bind_st=0xEEEEEEEEu;
      int sched_ok=0;
      { uint8_t w9[4]; memset(w9,0,4); wr32(w9,0,ENGINE_COPY0_NV2080);
        send_words("BIND1 engine=9",w9,4);
        int rc,en; uint32_t s=0xEEEEEEEEu;
        rc=do_ctrl(fd,client,hch,CMD_CHANNEL_BIND,w9,4,&s,&en);
        bind_st=s;
        printf("P55 BIND1 rc=%d errno=%d status=%x echo=%08x\n",rc,en,s,rd32(w9,0));
        obs++;
        memset(w9,0,4); wr32(w9,0,ENGINE_COPY0_NV2080);
        send_words("BIND2 engine=9",w9,4);
        uint32_t s2b=0xEEEEEEEEu;
        rc=do_ctrl(fd,client,hch2,CMD_CHANNEL_BIND,w9,4,&s2b,&en);
        printf("P55 BIND2 rc=%d errno=%d status=%x\n",rc,en,s2b);
        obs++;
        if(bind_st==0 && s2b!=0) bind_st=s2b; }
      if(bind_st==0){
        uint8_t p3[3]; memset(p3,0,3); p3[0]=1;
        send_words("SCHEDULE en=1",p3,3);
        int rc,en; uint32_t s=0xEEEEEEEEu;
        rc=do_ctrl(fd,client,hch,CMD_CHANNEL_SCHEDULE,p3,3,&s,&en);
        printf("P55 SCHEDULE rc=%d errno=%d status=%x\n",rc,en,s);
        obs++;
        if(s==0){ sched_ok=1;
          memset(p3,0,3); p3[0]=1; s=0xEEEEEEEEu;
          rc=do_ctrl(fd,client,hch2,CMD_CHANNEL_SCHEDULE,p3,3,&s,&en);
          printf("P55 SCHEDULE2 rc=%d errno=%d status=%x\n",rc,en,s);
          obs++;
          if(s!=0){ sched_ok=-1; printf("P55 second group schedule refused\n"); } }
      } else printf("P55 schedule skipped (bind refused)\n");

      /* fast early sampling: 20 ms x10 right after schedule */
      { int t; volatile uint64_t *s2=(volatile uint64_t*)msem2;
        for(t=0;t<10;t++){ usleep(20000);__sync_synchronize();
          printf("P55 fast t=%dms G1=%08x s1=%08x G2=%08x s2=%08x\n",(t+1)*20,
                 mud[GP_GET_OFF/4],msem[0],mud2[GP_GET_OFF/4],msem2[0]); (void)s2; } }

      /* quiet watch (~2 s) */
      { int qm=0,qs=0,qp=0,qm2=0,qs2=0,qp2=0,t;
        for(t=0;t<16;t++){ usleep(125000);__sync_synchronize();
          qm |= mud[GP_GET_OFF/4]!=getA;
          qs |= sem64[0]!=semA;
          qp |= (msem[0]==pay_lo||msem[1]==pay_lo);
          qm2 |= mud2[GP_GET_OFF/4]!=0;
          { uint32_t p2l=pay_lo^0x77777777u; qs2 |= ((volatile uint64_t*)msem2)[0]!=((uint64_t)seed^0x9E3779B97F4A7C15ull); qp2 |= msem2[0]==p2l; }
          if(t==7){ uint32_t tok=0xdddddddd; int rc,en; uint32_t s=0xEEEEEEEEu;
            rc=do_ctrl(fd,client,hch,CMD_WORK_SUBMIT_TOKEN,&tok,4,&s,&en);
            printf("P55 heartbeatGET rc=%d status=%x token=%08x\n",rc,s,tok); }
          if(t%4==3) printf("P55 quiet t=%.1fs GET=%08x moved=%d sem=%016llx flip=%d payload=%d\n",
                 (t+1)*0.125f,mud[GP_GET_OFF/4],qm,(unsigned long long)sem64[0],qs,qp); }
        printf("P55 QUIET RESULT ch1(m=%d f=%d p=%d) ch2(m=%d f=%d p=%d) sched_ok=%d\n",
               qm,qs,qp,qm2,qs2,qp2,sched_ok); }

      /* first kick */
      volatile uint32_t *bell=(volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF);
      printf("P55 >>> KICK#1 wr32(win+0x%x, token=%u)\n",WINDOW_DOORBELL_OFF,chid);
      *bell=chid; sfence(); printf("P55 kick#1(ch1) delivered.\n");
      *bell=chid2; sfence(); printf("P55 kick#1(ch2) delivered.\n");
      obs++;
      { int get_moved=0,sem_flipped=0,pay_hit=0,t;
        for(t=0;t<12;t++){ usleep(250000);__sync_synchronize();
          get_moved |= mud[GP_GET_OFF/4]!=getA;
          sem_flipped|= sem64[0]!=semA;
          pay_hit   |= msem[0]==pay_lo || msem[1]==pay_lo;
          if(t%4==3) printf("P55 t=%.1fs GET=%08x GET_moved=%d sem=%016llx flip=%d payload=%d\n",
                 (t+1)*0.25f,mud[GP_GET_OFF/4],get_moved,(unsigned long long)sem64[0],sem_flipped,pay_hit);
          if(sem_flipped&&pay_hit)break; }
        printf("P55 KICK1 RESULT get_moved=%d sem_flip=%d payload=%d\n",
               get_moved,sem_flipped,pay_hit);
        if(sem_flipped&&pay_hit){ mismatch=0;
          printf("P55 *** CE RELEASE OBSERVED (semaphore flipped to payload) ***\n"); }
        else if(get_moved){ mismatch=0; printf("P55 *** GET ADVANCED WITHOUT SEM FLIP ***\n"); }
        else { mismatch++; printf("P55 kick#1 silent.\n"); }

        /* ===== one replay push per channel (masked, immediate) ===== */
        G_bell=bell; G_pb=(volatile uint32_t*)mpb; G_ring=ring64; G_userd=mud; G_semw=msem;
        G_e1=e1; G_chid=chid; /* G_rawput already at publish point */
        { uint32_t pay_r=pay_lo^0x22222222u; int ok1=0,ok2=0;
          G_pb[5]=pay_r; __sync_synchronize(); sfence();
          { uint32_t put=G_rawput; uint32_t idx=put&63u;
            G_ring[idx]=0; sfence(); G_ring[idx]=G_e1; __sync_synchronize(); sfence();
            G_userd[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
            *G_bell=G_chid; sfence(); G_rawput=put+1; }
          ok1=watch_sem(pay_r,20);
          printf("P55 REPLAY ch1 pay=%08x -> %s\n",pay_r,ok1?"EXECUTED":"silent");
          { uint32_t pay_r2=pay_lo^0x44444444u; volatile uint64_t *r2=(volatile uint64_t*)mring2;
            uint32_t put=mud2[GP_PUT_OFF/4]; uint32_t idx=put&63u;
            mpb2[5]=pay_r2; __sync_synchronize(); sfence();
            r2[idx]=0; sfence(); r2[idx]=G_e2; __sync_synchronize(); sfence();
            mud2[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
            *bell=chid2; sfence();
            { int t,f=0; for(t=0;t<20;t++){ usleep(100000);__sync_synchronize();
                if(msem2[0]==pay_r2){f=1;break;} }
              ok2=f;
              printf("P55 REPLAY ch2 pay=%08x -> %s\n",pay_r2,ok2?"EXECUTED":"silent"); } }
          { uint32_t pay_r3=pay_lo^0x66666666u; int ok3=0,ok4=0;
            G_pb[5]=pay_r3; __sync_synchronize(); sfence();
            { uint32_t put=G_rawput; uint32_t idx=put&63u;
              G_ring[idx]=0; sfence(); G_ring[idx]=G_e1; __sync_synchronize(); sfence();
              G_userd[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
              *bell=chid; sfence(); G_rawput=put+1; }
            ok3=watch_sem(pay_r3,20);
            printf("P55 REPLAY2 ch1 pay=%08x -> %s\n",pay_r3,ok3?"EXECUTED":"silent");
            { uint32_t pay_r4=pay_lo^0x11111111u; volatile uint64_t *r2=(volatile uint64_t*)mring2;
              uint32_t put=mud2[GP_PUT_OFF/4]; uint32_t idx=put&63u;
              mpb2[5]=pay_r4; __sync_synchronize(); sfence();
              r2[idx]=0; sfence(); r2[idx]=G_e2; __sync_synchronize(); sfence();
              mud2[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
              *bell=chid2; sfence();
              { int t,f=0; for(t=0;t<20;t++){ usleep(100000);__sync_synchronize();
                  if(msem2[0]==pay_r4){f=1;break;} }
                ok4=f;
                printf("P55 REPLAY2 ch2 pay=%08x -> %s\n",pay_r4,ok4?"EXECUTED":"silent"); } }
            printf("P55 PAIR2 ch1_get=%u ch2_get=%u ok3=%d ok4=%d\n",
                   mud[GP_GET_OFF/4],mud2[GP_GET_OFF/4],ok3,ok4);
            if(ok3&&ok4) printf("P55 -> W1 plain-bell pair sustains both\n");
            else printf("P55 -> W2/W3 second pair partial\n"); }
      /* ===== GR first touch: group3 engine GR0, channel3, compute object ===== */
      printf("P55 === GR BLOCK ===\n");
      { const struct{uint32_t h;const char*n;}sm3[3]={ {hsem3,"SEM3"},{hpb3,"PB3"},{hring3,"RING3"} };
        for(i=0;i<3;i++){ memset(mem,0,sizeof mem); wr32(mem,0x00,client);
          wr32(mem,0x18,0x06000000u); wr64(mem,0x40,FRAME_64K); wr64(mem,0x48,FRAME_64K);
          st=do_alloc(fd,client,hdev,sm3[i].h,CLASS_SYSTEM,mem,sizeof mem);
          printf("P55 sysmem %s=%x phys=%llx\n",sm3[i].n,st,(unsigned long long)rd64(mem,0x50));
          if(st){failed++;goto down;} } }
      { memset(mem,0,sizeof mem); wr32(mem,0x00,client);
        wr64(mem,0x40,USERD_BYTES); wr64(mem,0x48,FRAME_64K);
        st=do_alloc(fd,client,hdev,huobj3,CLASS_VIDEO,mem,sizeof mem);
        printf("P55 video-userd3=%x off3=%llx\n",st,(unsigned long long)rd64(mem,0x50));
        if(st){failed++;goto down;} }
      { memset(grp,0,sizeof grp); wr32(grp,0x08,hva); wr32(grp,0x0c,1u); /* ENGINE_GR0 */
        st=do_alloc(fd,client,hdev,hgrp3,CLASS_GROUP,grp,sizeof grp);
        printf("P55 group3(GR0,vas=hva) st=%x echo=[%08x %08x]\n",st,rd32(grp,8),rd32(grp,12));
        if(st){failed++;goto down;} }
      VA_PB3=VA_PB+6*FRAME_64K; VA_RING3=VA_PB+7*FRAME_64K; VA_SEM3=VA_PB+8*FRAME_64K;
      { uint32_t put0;
        memset(mem,0,sizeof mem); wr32(mem,0x00,client);
        wr32(mem,0x18,0x06000000u); wr64(mem,0x40,FRAME_64K); wr64(mem,0x48,FRAME_64K);
        st=do_alloc(fd,client,hdev,hmthdS,CLASS_SYSTEM,mem,sizeof mem);
        printf("P63 mthdS alloc st=%x phys=%llx\n",st,(unsigned long long)rd64(mem,0x50));
        if(st){failed++;goto down;}
        VA_PBX=rd64(mem,0x50); }
      { struct nvos46 q; memset(&q,0,sizeof q);
        q.client=client;q.pad_a=hdev;q.dma=hvirt2;q.handle=hmthdS;q.req_len=FRAME_64K;q.va=VA_PB+17*FRAME_64K;
        int r=ioctl(fd,ESC(NVRM_MAP_DMA,sizeof q),&q);
        printf("P63 MAP_DMA MTHD r=%d st=%x\n",r,q.status);
        if(r||q.status){failed++;goto down;} }
      { memset(chan,0,sizeof chan); wr64(chan,0x08,VA_RING3); wr32(chan,0x10,64);
        wr32(chan,0x20,huobj3); wr32(chan,0x1c,0u);
        /* scrubber-shape: real method-buffer memdesc at +0xd8 (sysmem, type1) */
        wr32(chan,0xd8,(uint32_t)(VA_PBX)); wr32(chan,0xdc,(uint32_t)(VA_PBX>>32)|0x00000001u);
        wr32(chan,0xe0,0x1000u);
        printf("P63 mthdbuf memdesc @d8 written va=%llx\n",(unsigned long long)(VA_PB+17*FRAME_64K));
        st=do_alloc(fd,client,hgrp3,hch3,CHAN_TURING,chan,CHANNEL_PARAMS);
        chid3=rd32(chan,0x84);
        printf("P55 channel3=%x chid3=%u\n",st,chid3);
        if(st){failed++;printf("P55 GR channel refused status=%x\n",st);goto down;} }
      { void*um3[3]={NULL,NULL,NULL}; int r3c[3]={0,0,0};
        const uint32_t hs3[3]={hpb3,hring3,hsem3};
        const char*n3[3]={"PB3","RING3","SEM3"};
        for(i=0;i<3;i++){ int sp=open(CTL_NODE,O_RDWR|O_CLOEXEC);
          if(sp<0){failed++;goto down;}
          r3c[i]=map_sysmem_obj(fd,sp,client,hdev,hs3[i],FRAME_64K,(void**)&um3[i]);
          printf("P55 sysmem-map %s rc=%d\n",n3[i],r3c[i]);
          if(r3c[i]){failed++;goto down;} }
        mpb3=um3[0]; mring3=um3[1]; msem3=um3[2]; }
      { struct nvos46 q; const struct{uint32_t h;uint64_t v;const char*n;}md3[3]=
          {{hpb3,VA_PB3,"PB3"},{hring3,VA_RING3,"RING3"},{hsem3,VA_SEM3,"SEM3"}};
        for(i=0;i<3;i++){ memset(&q,0,sizeof q);
          q.client=client;q.pad_a=hdev;q.dma=hvirt2;q.handle=md3[i].h;q.req_len=FRAME_64K;q.va=md3[i].v;
          { int r=ioctl(fd,ESC(NVRM_MAP_DMA,sizeof q),&q);
            printf("P55 MAP_DMA %s r=%d st=%x\n",md3[i].n,r,q.status);
            if(r||q.status){failed++;goto down;} } } }
      { struct nvos33 q;memset(&q,0,sizeof q);
        q.client=client;q.device=hdev;q.handle=huobj3;q.length=FRAME_64K;q.descriptor=gpfd3;
        { int r=ioctl(fd,ESC(NVRM_MAP_MEM,sizeof q),&q);
          printf("P55 userd3-MAP r=%d st=%x\n",r,q.status);
          if(r||q.status){failed++;goto down;}
          { void*um=mmap(NULL,FRAME_64K,PROT_READ|PROT_WRITE,MAP_SHARED,gpfd3,0);
            if(um==MAP_FAILED){failed++;goto down;}
            mud3=(volatile uint32_t*)um; } } }
      { uint32_t pay3=pay_lo^0x0f0f0f0fu;
        st=do_alloc(fd,client,hch3,hgr3d,0xC5C0u,NULL,0);
        printf("P55 GR object (compute 0xC5C0) status=%x\n",st); obs++;
        if(st){failed++;printf("P55 GR OBJECT REFUSED -> golden/promote stage\n");goto down;} }
      { volatile uint64_t *r3=(volatile uint64_t*)mring3; uint64_t e3=0; uint32_t w3[8];
        w3[0]=0x20012000u; w3[1]=0xC5C0u; /* SET_OBJECT subch1 class compute */
        w3[2]=0x20050017u; w3[3]=(uint32_t)(VA_SEM3&0xffffffffull); w3[4]=(uint32_t)((VA_SEM3>>32)&0xffffffffull);
        w3[5]=pay_lo^0x0f0f0f0fu; w3[6]=0u; w3[7]=0x01100001u;
        for(i=0;i<8;i++) mpb3[i]=w3[i];
        __sync_synchronize(); sfence();
        if(gp_entry_kernel(VA_PB3,8,1,&e3)){failed++;printf("P55 gp_entry3\n");goto down;}
        { uint32_t base3=mud3[GP_GET_OFF/4];
          r3[base3&63u]=0; sfence(); r3[base3&63u]=e3; __sync_synchronize(); sfence();
          mud3[GP_PUT_OFF/4]=(base3+1)&63u; __sync_synchronize(); sfence(); }
        printf("P55 PB3 entry=%016llx pay3=%08x PUT3=%08x\n",(unsigned long long)e3,w3[5],mud3[GP_PUT_OFF/4]); }
      { uint8_t w4[4]; memset(w4,0,4); wr32(w4,0,1u); /* ENGINE_GR0 */
        int rc,en; uint32_t s=0xEEEEEEEEu;
        rc=do_ctrl(fd,client,hch3,CMD_CHANNEL_BIND,w4,4,&s,&en);
        printf("P55 BIND3 rc=%d errno=%d status=%x\n",rc,en,s);
        obs++; if(s){failed++;goto down;} }
      { uint8_t p5[3]; memset(p5,0,3); p5[0]=1;
        int rc,en; uint32_t s=0xEEEEEEEEu;
        rc=do_ctrl(fd,client,hch3,CMD_CHANNEL_SCHEDULE,p5,3,&s,&en);
        printf("P55 SCHEDULE3 rc=%d errno=%d status=%x\n",rc,en,s);
        obs++; if(s){failed++;goto down;} }
      { int t,got=0,flp=0; uint32_t pay3=pay_lo^0x0f0f0f0fu;
        for(t=0;t<30;t++){ usleep(100000);__sync_synchronize();
          got|=mud3[GP_GET_OFF/4]!=0; flp|=((volatile uint64_t*)msem3)[0]==pay3;
          if(got&&flp)break; }
        printf("P55 GR RESULT get=%u sem=%016llx got=%d flip=%d\n",
               mud3[GP_GET_OFF/4],(unsigned long long)((volatile uint64_t*)msem3)[0],got,flp);
        if(got&&flp) printf("P55 -> A1 GR EXECUTES (host WFI release)\n");
        else if(got) printf("P55 -> A3 GET advanced, sem silent\n");
        else printf("P55 -> A2/A3 no execution\n"); }
      { int k,f=0; uint32_t last=0; uint64_t qslot=VA_QMD;
        for(k=0;k<68;k++){
          uint32_t pk=pay_lo^0x70000000u^(uint32_t)(k*0x01010101u);
          volatile uint64_t *r3=(volatile uint64_t*)mring3;
          volatile uint32_t *bp3=mpb3+64; uint64_t ek;
          bp3[0]=0x20050017u; bp3[1]=(uint32_t)(VA_SEM3&0xffffffffull); bp3[2]=(uint32_t)((VA_SEM3>>32)&0xffffffffull);
          bp3[3]=pk; bp3[4]=0u; bp3[5]=0x01100001u; __sync_synchronize(); sfence();
          if(gp_entry_kernel(VA_PB3+256,6,1,&ek)){f++;break;}
          { uint32_t put=mud3[GP_PUT_OFF/4]; uint32_t idx=put&63u;
            r3[idx]=0; sfence(); r3[idx]=ek; __sync_synchronize(); sfence();
            mud3[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
            *((volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF))=chid3; sfence(); last=pk; }
          { int t2,ff=0; for(t2=0;t2<20;t2++){ usleep(100000);__sync_synchronize();
              if(((volatile uint64_t*)msem3)[0]==pk){ff=1;break;} }
            if(!ff){f++;break;} }
          if(k%16==15) printf("P55 burst k=%d GET3=%u\n",k+1,mud3[GP_GET_OFF/4]); }
        printf("P55 GR BURST fail=%d finalGET3=%u sem3=%016llx last=%08x\n",
               f,mud3[GP_GET_OFF/4],(unsigned long long)((volatile uint64_t*)msem3)[0],last);
        if(!f) printf("P55 -> B1 GR burst 68/68, wraps OK\n");
        else printf("P55 -> B2/B3 GR burst stopped\n"); }
      printf("P55 === GR BLOCK END ===\n");
      /* ===== GR first touch: group4 engine GR0, channel3, compute object ===== */
      printf("P55 === GR PAIR BLOCK ===\n");
      { const struct{uint32_t h;const char*n;}sm4[3]={ {hsem4,"SEM3"},{hpb4,"PB3"},{hring4,"RING3"} };
        for(i=0;i<3;i++){ memset(mem,0,sizeof mem); wr32(mem,0x00,client);
          wr32(mem,0x18,0x06000000u); wr64(mem,0x40,FRAME_64K); wr64(mem,0x48,FRAME_64K);
          st=do_alloc(fd,client,hdev,sm4[i].h,CLASS_SYSTEM,mem,sizeof mem);
          printf("P55 sysmem %s=%x phys=%llx\n",sm4[i].n,st,(unsigned long long)rd64(mem,0x50));
          if(st){failed++;goto down;} } }
      { memset(mem,0,sizeof mem); wr32(mem,0x00,client);
        wr64(mem,0x40,USERD_BYTES); wr64(mem,0x48,FRAME_64K);
        st=do_alloc(fd,client,hdev,huobj4,CLASS_VIDEO,mem,sizeof mem);
        printf("P55 video-userd4=%x off4=%llx\n",st,(unsigned long long)rd64(mem,0x50));
        if(st){failed++;goto down;} }
      { memset(grp,0,sizeof grp); wr32(grp,0x08,hva); wr32(grp,0x0c,1u); /* ENGINE_GR0 */
        st=do_alloc(fd,client,hdev,hgrp4,CLASS_GROUP,grp,sizeof grp);
        printf("P55 group4(GR0,vas=hva) st=%x echo=[%08x %08x]\n",st,rd32(grp,8),rd32(grp,12));
        if(st){failed++;goto down;} }
      VA_PB4=VA_PB+9*FRAME_64K; VA_RING4=VA_PB+10*FRAME_64K; VA_SEM4=VA_PB+11*FRAME_64K;
      { memset(chan,0,sizeof chan); wr64(chan,0x08,VA_RING4); wr32(chan,0x10,64);
        wr32(chan,0x20,huobj4); wr32(chan,0x1c,0u);
        st=do_alloc(fd,client,hgrp4,hch4,CHAN_TURING,chan,CHANNEL_PARAMS);
        chid4=rd32(chan,0x84);
        printf("P55 channel3=%x chid4=%u\n",st,chid4);
        if(st){failed++;printf("P55 GR channel refused status=%x\n",st);goto down;} }
      { void*um4[3]={NULL,NULL,NULL}; int r4c[3]={0,0,0};
        const uint32_t hs4[3]={hpb4,hring4,hsem4};
        const char*n4[3]={"PB3","RING3","SEM3"};
        for(i=0;i<3;i++){ int sp=open(CTL_NODE,O_RDWR|O_CLOEXEC);
          if(sp<0){failed++;goto down;}
          r4c[i]=map_sysmem_obj(fd,sp,client,hdev,hs4[i],FRAME_64K,(void**)&um4[i]);
          printf("P55 sysmem-map %s rc=%d\n",n4[i],r4c[i]);
          if(r4c[i]){failed++;goto down;} }
        mpb4=um4[0]; mring4=um4[1]; msem4=um4[2]; }
      { struct nvos46 q; const struct{uint32_t h;uint64_t v;const char*n;}md4[3]=
          {{hpb4,VA_PB4,"PB3"},{hring4,VA_RING4,"RING3"},{hsem4,VA_SEM4,"SEM3"}};
        for(i=0;i<3;i++){ memset(&q,0,sizeof q);
          q.client=client;q.pad_a=hdev;q.dma=hvirt2;q.handle=md4[i].h;q.req_len=FRAME_64K;q.va=md4[i].v;
          { int r=ioctl(fd,ESC(NVRM_MAP_DMA,sizeof q),&q);
            printf("P55 MAP_DMA %s r=%d st=%x\n",md4[i].n,r,q.status);
            if(r||q.status){failed++;goto down;} } } }
      { struct nvos33 q;memset(&q,0,sizeof q);
        q.client=client;q.device=hdev;q.handle=huobj4;q.length=FRAME_64K;q.descriptor=gpfd4;
        { int r=ioctl(fd,ESC(NVRM_MAP_MEM,sizeof q),&q);
          printf("P55 userd4-MAP r=%d st=%x\n",r,q.status);
          if(r||q.status){failed++;goto down;}
          { void*um=mmap(NULL,FRAME_64K,PROT_READ|PROT_WRITE,MAP_SHARED,gpfd4,0);
            if(um==MAP_FAILED){failed++;goto down;}
            mud4=(volatile uint32_t*)um; } } }
      { uint32_t pay3=pay_lo^0x0f0f0f0fu;
        st=do_alloc(fd,client,hch4,hgr4d,0xC5C0u,NULL,0);
        printf("P55 GR object (compute 0xC5C0) status=%x\n",st); obs++;
        if(st){failed++;printf("P55 GR OBJECT REFUSED -> golden/promote stage\n");goto down;} }
      /* five dispatch pages: code, constants, output, qmd, completion */
      { const struct{uint32_t h;uint64_t off;const char*n;}pg[5]=
          {{hcode,0x1fc0000ull,"code"},{hcst,0x1fd0000ull,"cst"},{hout,0x1fe0000ull,"out"},
           {hqmd,0x1ff0000ull,"qmd"},{hcomp,0x2000000ull,"comp"}};
        for(i=0;i<5;i++){ memset(mem,0,sizeof mem); wr32(mem,0x00,client);
          wr64(mem,0x40,0x1000u); wr64(mem,0x48,FRAME_64K);
          st=do_alloc(fd,client,hdev,pg[i].h,CLASS_VIDEO,mem,sizeof mem);
          printf("P55 page %s st=%x off=%llx (want %llx)\n",pg[i].n,st,(unsigned long long)rd64(mem,0x50),(unsigned long long)pg[i].off);
          if(st){failed++;goto down;} } }
      VA_CODE=VA_PB+12*FRAME_64K; VA_CST=VA_PB+13*FRAME_64K; VA_OUT=VA_PB+14*FRAME_64K;
      VA_QMD=VA_PB+15*FRAME_64K; VA_COMP=VA_PB+16*FRAME_64K;
      { const struct{uint32_t h;int fd;volatile uint32_t**dst;uint64_t v;const char*n;}mp5[5]=
          {{hcode,gpfd5,&mcode,VA_CODE,"code"},{hcst,gpfd6,&mcst,VA_CST,"cst"},{hout,gpfd7,&mout,VA_OUT,"out"},
           {hqmd,gpfd8,&mqmd,VA_QMD,"qmd"},{hcomp,gpfd9,&mcomp,VA_COMP,"comp"}};
        for(i=0;i<5;i++){ struct nvos33 q;memset(&q,0,sizeof q);
          q.client=client;q.device=hdev;q.handle=mp5[i].h;q.length=FRAME_64K;q.descriptor=mp5[i].fd;
          { int r=ioctl(fd,ESC(NVRM_MAP_MEM,sizeof q),&q);
            printf("P55 userd-MAP %s r=%d st=%x\n",mp5[i].n,r,q.status);
            if(r||q.status){failed++;goto down;}
            { void*um=mmap(NULL,FRAME_64K,PROT_READ|PROT_WRITE,MAP_SHARED,mp5[i].fd,0);
              if(um==MAP_FAILED){failed++;goto down;}
              *mp5[i].dst=(volatile uint32_t*)um; } } }
        }
      { struct nvos46 q; const struct{uint32_t h;uint64_t v;const char*n;}md5[5]=
          {{hcode,VA_CODE,"CODEh"},{hcst,VA_CST,"CSTh"},{hout,VA_OUT,"OUTh"},{hqmd,VA_QMD,"QMDh"},{hcomp,VA_COMP,"COMPh"}};
        for(i=0;i<5;i++){ memset(&q,0,sizeof q);
          q.client=client;q.pad_a=hdev;q.dma=hvirt2;q.handle=md5[i].h;q.req_len=FRAME_64K;q.va=md5[i].v;
          { int r=ioctl(fd,ESC(NVRM_MAP_DMA,sizeof q),&q);
            printf("P55 MAP_DMA %s r=%d st=%x\n",md5[i].n,r,q.status);
            if(r||q.status){failed++;goto down;} } }
        }
      { int fh=open("/tmp/native_hello_sm70.bin",O_RDONLY); uint8_t bin[256]; ssize_t nb;
        if(fh<0){failed++;printf("P55 code bin missing\n");goto down;}
        nb=read(fh,bin,256); close(fh);
        printf("P55 code bin bytes=%d\n",(int)nb);
        if(nb!=256){failed++;goto down;}
        memcpy((void*)mcode,bin,256); }
      write_cst((uint32_t*)mcst,VA_OUT,pay_lo);
      { uint32_t payload=pay_lo|1u;
        write_qmd((uint32_t*)mqmd,VA_CODE,VA_CST,VA_OUT,VA_COMP,payload); }
      __sync_synchronize(); sfence();
      { volatile uint64_t *r3=(volatile uint64_t*)mring4; uint64_t e3=0; uint32_t w3[16];
        w3[0]=0x20012000u; w3[1]=0xC5C0u; /* SET_OBJECT subch1 class compute */
        w3[2]=0x200220A8u; w3[3]=0u; w3[4]=0xFE000000u; /* 0x2a0 n2 */
        w3[5]=0x200221ECu; w3[6]=0u; w3[7]=0xFF000000u; /* 0x7b0 n2 */
        w3[8]=0x200120ADu; w3[9]=(uint32_t)(VA_QMD>>8); /* 0x2b4 qmd>>8 */
        w3[10]=0x200120AFu; w3[11]=3u; /* 0x2bc invalidate+schedule */
        w3[12]=0x20050017u; w3[13]=(uint32_t)(VA_SEM4&0xffffffffull); w3[14]=(uint32_t)((VA_SEM4>>32)&0xffffffffull);
        w3[15]=pay_lo^0x0f0f0f0fu;
        for(i=0;i<16;i++) mpb4[i]=w3[i];
        __sync_synchronize(); sfence();
        if(gp_entry_kernel(VA_PB4,16,1,&e3)){failed++;printf("P55 gp_entry3\n");goto down;}
        { uint32_t base3=mud4[GP_GET_OFF/4];
          r3[base3&63u]=0; sfence(); r3[base3&63u]=e3; __sync_synchronize(); sfence();
          mud4[GP_PUT_OFF/4]=(base3+1)&63u; __sync_synchronize(); sfence(); }
        printf("P55 PB4 entry=%016llx qmd=%llx comp=%llx\n",
               (unsigned long long)e3,(unsigned long long)VA_QMD,(unsigned long long)VA_COMP); }
      { uint8_t w4[4]; memset(w4,0,4); wr32(w4,0,1u); /* ENGINE_GR0 */
        int rc,en; uint32_t s=0xEEEEEEEEu;
        rc=do_ctrl(fd,client,hch4,CMD_CHANNEL_BIND,w4,4,&s,&en);
        printf("P55 BIND3 rc=%d errno=%d status=%x\n",rc,en,s);
        obs++; if(s){failed++;goto down;} }
      { uint8_t p5[3]; memset(p5,0,3); p5[0]=1;
        int rc,en; uint32_t s=0xEEEEEEEEu;
        rc=do_ctrl(fd,client,hch4,CMD_CHANNEL_SCHEDULE,p5,3,&s,&en);
        printf("P55 SCHEDULE3 rc=%d errno=%d status=%x\n",rc,en,s);
        obs++; if(s){failed++;goto down;} }
      { int t,done=0; uint32_t payload=(pay_lo|1u);
        for(t=0;t<40;t++){ usleep(100000);__sync_synchronize();
          if(((volatile uint64_t*)mcomp)[0]==payload){done=1;break;} }
        printf("P55 DISPATCH comp=%016llx want=%08x done=%d GET=%u\n",
               (unsigned long long)((volatile uint64_t*)mcomp)[0],payload,done,mud4[GP_GET_OFF/4]);
        { int b=0,k; for(k=0;k<64;k++){ uint32_t ex=pay_lo^(uint32_t)(k*0x9e3779b9u);
            if(mout[k]!=ex){ if(b<3) printf("P55 out[%d]=%08x want=%08x\n",k,mout[k],ex); b++; } }
          printf("P55 OUTPUT bad=%d/64 first=%08x\n",b,mout[0]);
          if(done&&!b) printf("P55 -> H1 DISPATCH OK\n");
          else if(done) printf("P55 -> H3 completed, output wrong\n");
          else printf("P55 -> H2 no completion\n"); } }
      /* ch3 first dispatch (round-42): ch3 never launched; QMD slot 2 */
      { uint32_t pk2=pay_lo^0x3c3c0000u; pk2|=1u;
        write_qmd((uint32_t*)(mqmd+128),VA_CODE,VA_CST,VA_OUT,VA_COMP,pk2); __sync_synchronize(); sfence();
        { volatile uint32_t *bp3=mpb3+64; uint64_t ek;
          bp3[0]=0x20012000u; bp3[1]=0xC5C0u;
          bp3[2]=0x200220A8u; bp3[3]=0u; bp3[4]=0xFE000000u;
          bp3[5]=0x200221ECu; bp3[6]=0u; bp3[7]=0xFF000000u;
          bp3[8]=0x200120ADu; bp3[9]=(uint32_t)((VA_QMD+512)>>8);
          bp3[10]=0x200120AFu; bp3[11]=3u; __sync_synchronize(); sfence();
          { volatile uint64_t *r3=(volatile uint64_t*)mring3; uint64_t e3b;
            if(gp_entry_kernel(VA_PB3+256,12,1,&e3b)){failed++;printf("P55 gp_entry3b\n");goto down;}
            uint32_t put=mud3[GP_PUT_OFF/4]; uint32_t idx=put&63u;
            r3[idx]=0; sfence(); r3[idx]=e3b; __sync_synchronize(); sfence();
            mud3[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
            *((volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF))=chid3; sfence(); }
          { int t,d=0; for(t=0;t<30;t++){ usleep(100000);__sync_synchronize();
              if(((volatile uint64_t*)mcomp)[0]==pk2){d=1;break;} }
            printf("P55 CH3 DISPATCH comp=%016llx want=%08x done=%d GET3=%u\n",
                   (unsigned long long)((volatile uint64_t*)mcomp)[0],pk2,d,mud3[GP_GET_OFF/4]);
            if(d) printf("P55 -> P1 per-channel first launch works\n");
            else printf("P55 -> P2 ch3 silent too (global one-shot?)\n"); } }
      /* round-56: budget test on THIS memdesc-carrying channel — immediate dispatch #2 */
      { uint32_t pkF=pay_lo^0xF00D0000u; pkF|=1u;
        write_qmd((uint32_t*)((uint8_t*)mqmd+256ull*50),VA_CODE,VA_CST,VA_OUT,VA_COMP,pkF);
        __sync_synchronize(); sfence();
        { volatile uint32_t *bp3=mpb3+64; bp3[8]=0x200120ADu;
          bp3[9]=(uint32_t)((VA_QMD+256ull*50)>>8);
          bp3[10]=0x200120AFu; bp3[11]=3u; __sync_synchronize(); sfence();
          { volatile uint64_t *r3=(volatile uint64_t*)mring3; uint64_t ek;
            if(gp_entry_kernel(VA_PB3+256,12,1,&ek)){failed++;goto down;}
            uint32_t put=mud3[GP_PUT_OFF/4]; uint32_t idx=put&63u;
            r3[idx]=0; sfence(); r3[idx]=ek; __sync_synchronize(); sfence();
            mud3[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
            *((volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF))=chid3; sfence();
            { int t,d=0; uint32_t g0=mud3[GP_GET_OFF/4];
              for(t=0;t<30;t++){ usleep(100000);__sync_synchronize();
                if(((volatile uint64_t*)mcomp)[0]==pkF){d=1;break;} }
              printf("P70 BUDGET2 comp=%016llx want=%08x done=%d GET %u->%u\n",
                     (unsigned long long)((volatile uint64_t*)mcomp)[0],pkF,d,g0,mud3[GP_GET_OFF/4]);
              if(d) printf("P70 -> AE1 memdesc changed the budget!\n");
              else printf("P70 -> AE2 one-shot structural; serialize recipe FINAL\n"); } } } }
      { /* job-slot completion arena: phys alloc -> MAP_DMA frame18 -> CPU view */
        memset(mem,0,sizeof mem); wr32(mem,0x00,client);
        wr32(mem,0x18,0x06000000u); wr64(mem,0x40,FRAME_64K); wr64(mem,0x48,FRAME_64K);
        st=do_alloc(fd,client,hdev,hcomp9,CLASS_SYSTEM,mem,sizeof mem);
        printf("P70 comp9 alloc st=%x phys=%llx\n",st,(unsigned long long)rd64(mem,0x50));
        if(st){failed++;goto down;}
        VA_COMP9PHYS=rd64(mem,0x50);
        { struct nvos46 q; memset(&q,0,sizeof q);
          q.client=client;q.pad_a=hdev;q.dma=hvirt2;q.handle=hcomp9;q.req_len=FRAME_64K;
          q.va=VA_PB+18*FRAME_64K;
          int r=ioctl(fd,ESC(NVRM_MAP_DMA,sizeof q),&q);
          printf("P70 MAP_DMA COMP9 r=%d st=%x\n",r,q.status);
          if(r||q.status){failed++;goto down;} }
        VA_COMP9=VA_PB+18*FRAME_64K;
        { int sp=open(CTL_NODE,O_RDWR|O_CLOEXEC); void*um9=NULL; int rc9;
          if(sp<0){failed++;goto down;}
          rc9=map_sysmem_obj(fd,sp,client,hdev,hcomp9,FRAME_64K,&um9);
          printf("P70 sysmem-map COMP9 rc=%d\n",rc9);
          if(rc9){failed++;goto down;}
          mcomp9=(volatile uint32_t*)um9; }
        for(i=0;i<1024;i++) mcomp9[i]=0u;
        __sync_synchronize(); sfence();
        printf("P70 comp9 va=%llx phys=%llx mapped+cleared\n",
               (unsigned long long)VA_COMP9,(unsigned long long)VA_COMP9PHYS); }
      { int k,gseq=0,okslot=0,stalls=0,getadv=0,expectadv=0; unsigned short getd;
        uint32_t pks[60]; int fin[60]; double det_ms[60];
        struct timespec tb,te;
        for(k=0;k<60;k++){
          int G=(k<10)?1:((k<30)?2:((k<50)?4:1));
          int need=(k%G)+1, j0=k-need+1, j;
          uint32_t pk=pay_lo^0x44000000u^((uint32_t)k*0x00A99003u); pk|=1u;
          pks[k]=pk; fin[k]=0; det_ms[k]=-1.0;
          write_qmd((uint32_t*)((uint8_t*)mqmd+256ull*(60+k)),VA_CODE,VA_CST,VA_OUT,
                    VA_COMP9+8ull*(uint64_t)(k&511),pk);
          __sync_synchronize(); sfence();
          { volatile uint32_t *bp3=mpb3+64; bp3[8]=0x200120ADu;
            bp3[9]=(uint32_t)((VA_QMD+256ull*(60+k))>>8);
            bp3[10]=0x200120AFu; bp3[11]=3u; __sync_synchronize(); sfence();
            { volatile uint64_t *r3=(volatile uint64_t*)mring3; uint64_t ek;
              if(gp_entry_kernel(VA_PB3+256,12,1,&ek)){failed++;break;}
              uint32_t put=mud3[GP_PUT_OFF/4];
              r3[put&63u]=0; sfence(); r3[put&63u]=ek; __sync_synchronize(); sfence();
              mud3[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
              if((k%G)==(G-1)||k==59){
                uint32_t gpre,gpost; int got=0; int pass;
                *((volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF))=chid3; sfence();
                clock_gettime(CLOCK_MONOTONIC,&tb);
                gpre=mud3[GP_GET_OFF/4];
                for(pass=1;pass<=120&&got<need;pass++){ usleep(100000); __sync_synchronize();
                  for(j=j0;j<=k;j++){ if(!fin[j]){
                      volatile uint64_t *slot=(volatile uint64_t*)((uint8_t*)mcomp9+8ull*(j&511));
                      if(*slot==(uint64_t)pks[j]){ fin[j]=1; got++; okslot++;
                        clock_gettime(CLOCK_MONOTONIC,&te);
                        det_ms[j]=(te.tv_sec-tb.tv_sec)*1000.0+(te.tv_nsec-tb.tv_nsec)/1e6;
                        printf("P70 RESK%d ms=%.1f comp=%08x\n",j,det_ms[j],pks[j]); } } } }
                /* grace sweep: 8 more seconds over still-missing slots, raw forensics printed */
                for(pass=0;pass<80&&got<need;pass++){ usleep(100000); __sync_synchronize();
                  for(j=j0;j<=k;j++){ if(!fin[j]){
                      volatile uint64_t *slot=(volatile uint64_t*)((uint8_t*)mcomp9+8ull*(j&511));
                      if(*slot==(uint64_t)pks[j]){ fin[j]=1; got++; okslot++;
                        clock_gettime(CLOCK_MONOTONIC,&te);
                        det_ms[j]=(te.tv_sec-tb.tv_sec)*1000.0+(te.tv_nsec-tb.tv_nsec)/1e6;
                        printf("P70 RESKG%d ms=%.1f comp=%08x\n",j,det_ms[j],pks[j]); } } } }
                gpost=mud3[GP_GET_OFF/4];
                if(got<need){ stalls++;
                  for(j=j0;j<=k;j++) if(!fin[j]){
                    volatile uint64_t *slot=(volatile uint64_t*)((uint8_t*)mcomp9+8ull*(j&511));
                    printf("P70 RAWMISS g%d k%d addr=%llx val=%016llx want=%08x\n",
                           gseq,j,(unsigned long long)(VA_COMP9+8ull*(j&511)),
                           (unsigned long long)*slot,pks[j]); } }
                getd=(unsigned short)((gpost-gpre)&63u);
                getadv+=(int)getd; expectadv+=need;
                printf("P70 GROUP%d bell-for-K%d slots=%d/%d GETPRE=%u GETPOST=%u DELTA=%u%s\n",
                       gseq,need,got,need,gpre,gpost,(unsigned)getd,(got<need)?" SHORT":"");
                { double mn=0,mx=0,su=0; int c=0;
                  for(j=j0;j<=k;j++) if(fin[j]){ su+=det_ms[j]; if(!c||det_ms[j]<mn)mn=det_ms[j];
                    if(!c||det_ms[j]>mx)mx=det_ms[j]; c++; }
                  printf("P70 GROUP%d SLAT min=%.1f max=%.1f mean=%.1f\n",
                         gseq,mn,mx,c?su/c:0.0); }
                gseq++; } } } }
        printf("P70 TS"); for(k=0;k<60;k++) printf(" %.1f",det_ms[k]); printf("\n");
        printf("P70 RAWORDER"); for(k=0;k<60;k++) printf(" %d",fin[k]); printf("\n");
        printf("P70 GETSUM adv=%d expect=%d stalls=%d okslots=%d\n",getadv,expectadv,stalls,okslot);
        if(okslot==60&&stalls==0)
          printf("P70 -> QD1 PIPELINE-VIABLE\n");
        else if(okslot>=10&&okslot<60)
          printf("P70 -> QD2-SHAPED partial (oks=%d stalls=%d) -- see RAWMISS/RAWORDER\n",okslot,stalls);
        else
          printf("P70 -> QD3 CORRUPTION/CHECK-DATA (oks=%d)\n",okslot); }
      /* round-43: fresh TSG per launch, 3 attempts */
      { int attempt;
        for(attempt=0;attempt<3;attempt++){
          uint32_t hg=0x5c000090+attempt*0x10u, hc=hg+1, ho=hg+2;
          uint32_t pk=pay_lo^(0x20000000u^((uint32_t)attempt*0x00111111u)); pk|=1u;
          write_qmd((uint32_t*)(mqmd+(128*(attempt+3))),VA_CODE,VA_CST,VA_OUT,VA_COMP,pk);
          __sync_synchronize(); sfence();
          { memset(grp,0,sizeof grp); wr32(grp,0x08,hva); wr32(grp,0x0c,1u);
            st=do_alloc(fd,client,hdev,hg,CLASS_GROUP,grp,sizeof grp);
            printf("P55 att%d group st=%x\n",attempt,st);
            if(st){failed++;break;} }
          { memset(chan,0,sizeof chan); wr64(chan,0x08,VA_RING4); wr32(chan,0x10,64);
            wr32(chan,0x20,huobj4); wr32(chan,0x1c,0u);
            st=do_alloc(fd,client,hg,hc,CHAN_TURING,chan,CHANNEL_PARAMS);
            printf("P55 att%d channel st=%x chid=%u\n",attempt,st,rd32(chan,0x84));
            if(st){failed++;break;} }
          st=do_alloc(fd,client,hc,ho,0xC5C0u,NULL,0);
          printf("P55 att%d GR object st=%x\n",attempt,st);
          if(st){failed++;break;} 
          { uint8_t w4[4]; memset(w4,0,4); wr32(w4,0,1u); int rc,en; uint32_t s=0xEEEEEEEEu;
            rc=do_ctrl(fd,client,hc,CMD_CHANNEL_BIND,w4,4,&s,&en);
            printf("P55 att%d BIND rc=%d status=%x\n",attempt,rc,s);
            if(s){failed++;break;} }
          { uint8_t p5[3]; memset(p5,0,3); p5[0]=1; int rc,en; uint32_t s=0xEEEEEEEEu;
            rc=do_ctrl(fd,client,hc,CMD_CHANNEL_SCHEDULE,p5,3,&s,&en);
            printf("P55 att%d SCHEDULE rc=%d status=%x\n",attempt,rc,s);
            if(s){failed++;break;} }
          { volatile uint32_t *bp3=mpb4+64; volatile uint64_t *r3=(volatile uint64_t*)mring4; uint64_t ek;
            bp3[0]=0x20012000u; bp3[1]=0xC5C0u;
            bp3[2]=0x200220A8u; bp3[3]=0u; bp3[4]=0xFE000000u;
            bp3[5]=0x200221ECu; bp3[6]=0u; bp3[7]=0xFF000000u;
            bp3[8]=0x200120ADu; bp3[9]=(uint32_t)((VA_QMD+512ull*(attempt+3))>>8);
            bp3[10]=0x200120AFu; bp3[11]=3u; __sync_synchronize(); sfence();
            if(gp_entry_kernel(VA_PB4+256,12,1,&ek)){failed++;break;}
            uint32_t put=mud4[GP_PUT_OFF/4]; uint32_t idx=put&63u;
            r3[idx]=0; sfence(); r3[idx]=ek; __sync_synchronize(); sfence();
            mud4[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
            *((volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF))=rd32(chan,0x84); sfence();
            { int t,d=0; for(t=0;t<30;t++){ usleep(100000);__sync_synchronize();
                if(((volatile uint64_t*)mcomp)[0]==pk){d=1;break;} }
              printf("P55 att%d DISPATCH comp=%016llx want=%08x done=%d GET=%u\n",
                     attempt,(unsigned long long)((volatile uint64_t*)mcomp)[0],pk,d,mud4[GP_GET_OFF/4]); } }
          do_free(fd,client,hc,ho);
          do_free(fd,client,hg,hc);
          do_free(fd,client,hdev,hg); }
        printf("P55 FRESH-TSG sweep done\n"); }
      /* round-45: endurance — 12 fresh-TSG iterations */
      { int attempt, ok=0;
        for(attempt=3;attempt<15;attempt++){
          uint32_t hg=0x5c000100+(uint32_t)attempt*0x10u, hc=hg+1, ho=hg+2;
          uint32_t pk=pay_lo^(0x80000000u^((uint32_t)attempt*0x00222223u)); pk|=1u;
          if((size_t)(mqmd)+256ull*(attempt+1) > (size_t)(mqmd+16383)) {printf("P55 qmd slots exhausted\n");failed++;break;}
          write_qmd((uint32_t*)((uint8_t*)mqmd+256ull*(attempt+1)),VA_CODE,VA_CST,VA_OUT,VA_COMP,pk);
          __sync_synchronize(); sfence();
          { memset(grp,0,sizeof grp); wr32(grp,0x08,hva); wr32(grp,0x0c,1u);
            st=do_alloc(fd,client,hdev,hg,CLASS_GROUP,grp,sizeof grp);
            if(st){printf("P55 it%d group st=%x\n",attempt,st);failed++;break;} }
          { memset(chan,0,sizeof chan); wr64(chan,0x08,VA_RING4); wr32(chan,0x10,64);
            wr32(chan,0x20,huobj4); wr32(chan,0x1c,0u);
            st=do_alloc(fd,client,hg,hc,CHAN_TURING,chan,CHANNEL_PARAMS);
            if(st){printf("P55 it%d channel st=%x\n",attempt,st);failed++;break;}
            { uint32_t chidN=rd32(chan,0x84);
              st=do_alloc(fd,client,hc,ho,0xC5C0u,NULL,0);
              if(st){printf("P55 it%d object st=%x\n",attempt,st);failed++;break;}
              { uint8_t w4[4]; memset(w4,0,4); wr32(w4,0,1u); int rc,en; uint32_t s=0xEEEEEEEEu;
                rc=do_ctrl(fd,client,hc,CMD_CHANNEL_BIND,w4,4,&s,&en);
                if(s||rc){printf("P55 it%d BIND st=%x\n",attempt,s);failed++;break;} }
              { uint8_t p5[3]; memset(p5,0,3); p5[0]=1; int rc,en; uint32_t s=0xEEEEEEEEu;
                rc=do_ctrl(fd,client,hc,CMD_CHANNEL_SCHEDULE,p5,3,&s,&en);
                if(s||rc){printf("P55 it%d SCHED st=%x\n",attempt,s);failed++;break;} }
              { volatile uint32_t *bp3=mpb4+64; volatile uint64_t *r3=(volatile uint64_t*)mring4; uint64_t ek;
                bp3[0]=0x20012000u; bp3[1]=0xC5C0u;
                bp3[2]=0x200220A8u; bp3[3]=0u; bp3[4]=0xFE000000u;
                bp3[5]=0x200221ECu; bp3[6]=0u; bp3[7]=0xFF000000u;
                bp3[8]=0x200120ADu; bp3[9]=(uint32_t)((VA_QMD+256ull*(attempt+1))>>8);
                bp3[10]=0x200120AFu; bp3[11]=3u; __sync_synchronize(); sfence();
                if(gp_entry_kernel(VA_PB4+256,12,1,&ek)){failed++;break;}
                uint32_t put=mud4[GP_PUT_OFF/4]; uint32_t idx=put&63u;
                r3[idx]=0; sfence(); r3[idx]=ek; __sync_synchronize(); sfence();
                mud4[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
                *((volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF))=chidN; sfence();
                { int t,d=0; for(t=0;t<20;t++){ usleep(100000);__sync_synchronize();
                    if(((volatile uint64_t*)mcomp)[0]==pk){d=1;break;} }
                  printf("P55 it%d chid=%u comp=%016llx want=%08x done=%d\n",
                         attempt,chidN,(unsigned long long)((volatile uint64_t*)mcomp)[0],pk,d);
                  if(d) ok++; else {failed++;break;} } } } }
          do_free(fd,client,hc,ho);
          do_free(fd,client,hg,hc);
          do_free(fd,client,hdev,hg); }
        printf("P55 ENDURANCE ok=%d/12\n",ok);
        if(ok==12) printf("P55 -> S1 durable at depth 12\n");
        else printf("P55 -> S2/S3 ceiling or degradation hit\n"); }
      /* round-46: persistent TSG, cycle channel+object only */
      { int attempt, ok2=0; struct timespec t0,t1; double ms_v[48]; int ms_n=0;
        for(attempt=0;attempt<48;attempt++){
          clock_gettime(CLOCK_MONOTONIC,&t0);
          uint32_t hc=0x5c000300+(uint32_t)attempt*4u, ho=hc+1;
          uint32_t pk=pay_lo^(0xA0000000u^((uint32_t)attempt*0x00333331u)); pk|=1u;
          write_qmd((uint32_t*)((uint8_t*)mqmd+256ull*(attempt+20)),VA_CODE,VA_CST,VA_OUT,VA_COMP,pk);
          __sync_synchronize(); sfence();
          { memset(chan,0,sizeof chan); wr64(chan,0x08,VA_RING3); wr32(chan,0x10,64);
            wr32(chan,0x20,huobj3); wr32(chan,0x1c,0u);
            st=do_alloc(fd,client,hgrp3,hc,CHAN_TURING,chan,CHANNEL_PARAMS);
            if(st){printf("P55 pc%d channel st=%x\n",attempt,st);failed++;break;} }
          { st=do_alloc(fd,client,hc,ho,0xC5C0u,NULL,0);
            if(st){printf("P55 pc%d object st=%x\n",attempt,st);failed++;break;} }
          { uint8_t w4[4]; memset(w4,0,4); wr32(w4,0,1u); int rc,en; uint32_t s=0xEEEEEEEEu;
            rc=do_ctrl(fd,client,hc,CMD_CHANNEL_BIND,w4,4,&s,&en);
            if(s||rc){printf("P55 pc%d BIND st=%x\n",attempt,s);failed++;break;} }
          { uint8_t p5[3]; memset(p5,0,3); p5[0]=1; int rc,en; uint32_t s=0xEEEEEEEEu;
            rc=do_ctrl(fd,client,hc,CMD_CHANNEL_SCHEDULE,p5,3,&s,&en);
            if(s||rc){printf("P55 pc%d SCHED st=%x\n",attempt,s);failed++;break;} }
          { volatile uint32_t *bp3=mpb3+64; volatile uint64_t *r3=(volatile uint64_t*)mring3; uint64_t ek;
            bp3[0]=0x20012000u; bp3[1]=0xC5C0u;
            bp3[2]=0x200220A8u; bp3[3]=0u; bp3[4]=0xFE000000u;
            bp3[5]=0x200221ECu; bp3[6]=0u; bp3[7]=0xFF000000u;
            bp3[8]=0x200120ADu; bp3[9]=(uint32_t)((VA_QMD+256ull*(attempt+20))>>8);
            bp3[10]=0x200120AFu; bp3[11]=3u; __sync_synchronize(); sfence();
            if(gp_entry_kernel(VA_PB3+256,12,1,&ek)){failed++;break;}
            uint32_t put=mud3[GP_PUT_OFF/4]; uint32_t idx=put&63u;
            r3[idx]=0; sfence(); r3[idx]=ek; __sync_synchronize(); sfence();
            mud3[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
            *((volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF))=rd32(chan,0x84); sfence();
            { int t,d=0; for(t=0;t<20;t++){ usleep(100000);__sync_synchronize();
                if(((volatile uint64_t*)mcomp)[0]==pk){d=1;break;} }
              printf("P55 pc%d chid=%u comp=%016llx want=%08x done=%d\n",
                     attempt,rd32(chan,0x84),(unsigned long long)((volatile uint64_t*)mcomp)[0],pk,d);
              if(d) ok2++; else {failed++;break;} } }
          { int f1=do_free(fd,client,hc,ho); int f2=do_free(fd,client,hgrp3,hc);
            clock_gettime(CLOCK_MONOTONIC,&t1);
            double ms=(t1.tv_sec-t0.tv_sec)*1000.0+(t1.tv_nsec-t0.tv_nsec)/1e6;
            if(ms_n<48) ms_v[ms_n++]=ms;
            printf("P63 pc%d frees=%x/%x cycle_ms=%.1f\n",attempt,f1,f2,ms);
            if(f1||f2){printf("P63 free tripwire hit at %d\n",attempt);failed++;break;} } }
        printf("P63 SCALING ok=%d/48\n",ok2);
        if(ok2==48){ double mn=ms_v[0],mx=ms_v[0],sum=0; int a,b; double sorted[48];
          for(a=0;a<ms_n;a++){sorted[a]=ms_v[a]; sum+=ms_v[a]; if(ms_v[a]<mn)mn=ms_v[a]; if(ms_v[a]>mx)mx=ms_v[a];}
          for(a=0;a<ms_n-1;a++)for(b=a+1;b<ms_n;b++)if(sorted[b]<sorted[a]){double tmp=sorted[a];sorted[a]=sorted[b];sorted[b]=tmp;}
          printf("P63 TIMING n=%d min=%.1f med=%.1f max=%.1f mean=%.1f\n",
                 ms_n,mn,sorted[ms_n/2],mx,sum/(ms_n?ms_n:1)); }
        printf("P63 -> V1 measured\n"); }
      /* round-49: two launches queued back-to-back on ch3 */
      { uint32_t pkC=pay_lo^0xC0000000u; pkC|=1u;
        uint32_t pkD=pay_lo^0xD0000000u; pkD|=1u;
        write_qmd((uint32_t*)((uint8_t*)mqmd+256ull*16),VA_CODE,VA_CST,VA_OUT,VA_COMP,pkC);
        write_qmd((uint32_t*)((uint8_t*)mqmd+256ull*17),VA_CODE,VA_CST,VA_OUT,VA_COMP,pkD);
        __sync_synchronize(); sfence();
        { volatile uint32_t *bp3=mpb3+64; volatile uint64_t *r3=(volatile uint64_t*)mring3;
          for(i=0;i<2;i++){
            uint32_t pk= i? pkD:pkC;
            bp3[8]=0x200120ADu; bp3[9]=(uint32_t)((VA_QMD+256ull*(16+i))>>8);
            bp3[10]=0x200120AFu; bp3[11]=3u; __sync_synchronize(); sfence();
            uint64_t ek; if(gp_entry_kernel(VA_PB3+256,12,1,&ek)){failed++;goto down;}
            uint32_t put=mud3[GP_PUT_OFF/4]; uint32_t idx=put&63u;
            r3[idx]=0; sfence(); r3[idx]=ek; __sync_synchronize(); sfence();
            mud3[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
            *((volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF))=chid3; sfence(); }
          { int t,d=0,e=0; for(t=0;t<40;t++){ usleep(100000);__sync_synchronize();
              if(((volatile uint64_t*)mcomp)[0]==pkC)d=1;
              if(d&&((volatile uint64_t*)mcomp)[0]==pkD)e=1;
              if(e)break; }
            printf("P63 QUEUED2 pkC=%08x pkD=%08x gotC=%d gotD=%d GET3=%u\n",
                   pkC,pkD,d,e,mud3[GP_GET_OFF/4]);
            if(e) printf("P63 -> W1 queue depth >=2 works\n");
            else if(d) printf("P63 -> W2 second launch silent (depth 1 effective)\n");
            else printf("P63 -> W3 none completed\n"); } }
      /* round-51: GET-stage discriminator after consumption */
      { uint32_t pkE=pay_lo^0xE0000000u; pkE|=1u;
        write_qmd((uint32_t*)((uint8_t*)mqmd+256ull*30),VA_CODE,VA_CST,VA_OUT,VA_COMP,pkE);
        __sync_synchronize(); sfence();
        { volatile uint32_t *bp3=mpb3+64; bp3[8]=0x200120ADu; bp3[9]=(uint32_t)((VA_QMD+256ull*30)>>8);
          bp3[10]=0x200120AFu; bp3[11]=3u; __sync_synchronize(); sfence();
          { volatile uint64_t *r3=(volatile uint64_t*)mring3; uint64_t ek;
            if(gp_entry_kernel(VA_PB3+256,12,1,&ek)){failed++;goto down;}
            uint32_t put=mud3[GP_PUT_OFF/4]; uint32_t idx=put&63u;
            r3[idx]=0; sfence(); r3[idx]=ek; __sync_synchronize(); sfence();
            mud3[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
            *((volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF))=chid3; sfence();
            { int t,d=0; uint32_t g0=mud3[GP_GET_OFF/4];
              for(t=0;t<30;t++){ usleep(100000);__sync_synchronize();
                if(mud3[GP_GET_OFF/4]!=g0)d=1;
                if(((volatile uint64_t*)mcomp)[0]==pkE)break; }
              printf("P63 GETSTAGE g0=%u gfinal=%u moved=%d comp=%016llx want=%08d\n",
                     g0,mud3[GP_GET_OFF/4],d,(unsigned long long)((volatile uint64_t*)mcomp)[0],pkE&0x7fffffffu|0);
              if(d) printf("P63 -> Y1 fetch OK, dispatch dropped (context budget)\n");
              else printf("P63 -> Y2 channel stopped fetching entirely\n"); } } } } } }
      /* round-54: privileged 16MiB window + fault-surface sampler */
      { uint32_t hw=0x5c0004f0u; struct nvos33 q; volatile uint32_t *regs=NULL;
        memset(mem,0,sizeof mem); wr32(mem,0x00,client);
        wr64(mem,0x40,0x1000000ull); wr64(mem,0x48,FRAME_64K);
        st=do_alloc(fd,client,hdev,hw,0x3fu,mem,sizeof mem);
        printf("P63 privileged-mem alloc st=%x\n",st);
        if(st){printf("P63 sampler unavailable (alloc refused)\n"); goto sampler_done;}
        memset(&q,0,sizeof q); q.client=client; q.device=hdev; q.handle=hw;
        q.length=0x1000000ull; q.descriptor=gpfd10;
        { int r=ioctl(fd,ESC(NVRM_MAP_MEM,sizeof q),&q);
          printf("P63 map16M r=%d st=%x\n",r,q.status);
          if(r||q.status){failed++;goto sampler_done;}
          { void*um=mmap(NULL,0x1000000ull,PROT_READ|PROT_WRITE,MAP_SHARED,gpfd10,0);
            if(um==MAP_FAILED){failed++;goto sampler_done;}
            regs=(volatile uint32_t*)um;
            { int pass; for(pass=0;pass<3;pass++){
                usleep(300000);__sync_synchronize();
                uint32_t get=regs[0x100e40u/4],put=regs[0x100e44u/4],sz=regs[0x100e48u/4];
                uint32_t hub=regs[0x100a2cu/4],pmc=regs[0x100u/4];
                printf("P63 FAULTS pass%d GET=%u PUT=%u SIZE=%08x HUBbit27=%d PMC=%08x bit9=%d\n",
                       pass,get&0xffffu,put&0xffffu,sz,(hub>>27)&1u,pmc,(pmc>>9)&1u); }
              munmap((void*)regs,0x1000000ull); } } }
sampler_done:
        do_free(fd,client,hdev,hw);
        if(gpfd10>=0)close(gpfd10); gpfd10=-1; }
      /* round-44: STOP+EVICT bracket on the long-lived ch4 */
      { uint32_t pkA=pay_lo^0x51510000u; pkA|=1u;
        write_qmd((uint32_t*)(mqmd+128*7),VA_CODE,VA_CST,VA_OUT,VA_COMP,pkA); __sync_synchronize(); sfence();
        { volatile uint32_t *bp3=mpb4+64; volatile uint64_t *r3=(volatile uint64_t*)mring4; uint64_t ek;
          bp3[0]=0x20012000u; bp3[1]=0xC5C0u;
          bp3[2]=0x200220A8u; bp3[3]=0u; bp3[4]=0xFE000000u;
          bp3[5]=0x200221ECu; bp3[6]=0u; bp3[7]=0xFF000000u;
          bp3[8]=0x200120ADu; bp3[9]=(uint32_t)((VA_QMD+512ull*7)>>8);
          bp3[10]=0x200120AFu; bp3[11]=3u; __sync_synchronize(); sfence();
          if(gp_entry_kernel(VA_PB4+256,12,1,&ek)){failed++;goto down;}
          uint32_t put=mud4[GP_PUT_OFF/4]; uint32_t idx=put&63u;
          r3[idx]=0; sfence(); r3[idx]=ek; __sync_synchronize(); sfence();
          mud4[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
          *((volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF))=chid4; sfence();
          { int t,d=0; for(t=0;t<30;t++){ usleep(100000);__sync_synchronize();
              if(((volatile uint64_t*)mcomp)[0]==pkA){d=1;break;} }
            printf("P55 PRE-BRACKET dispatch comp=%016llx want=%08x done=%d\n",
                   (unsigned long long)((volatile uint64_t*)mcomp)[0],pkA,d); } }
        /* bracket A: STOP(immediate=0) + EVICT + reBIND + reSCHEDULE */
        { uint8_t wst[4]; memset(wst,0,4); int rc,en; uint32_t s=0xEEEEEEEEu;
          rc=do_ctrl(fd,client,hch4,CMD_CHANNEL_STOP,wst,4,&s,&en);
          printf("P55 STOP rc=%d errno=%d status=%x\n",rc,en,s); obs++; }
        { uint8_t wev[20]; memset(wev,0,20);
          wr32(wev,0x00,client); wr32(wev,0x04,hsub); wr32(wev,0x10,chid4);
          int rc,en; uint32_t s=0xEEEEEEEEu;
          rc=do_ctrl(fd,client,hsub,CMD_EVICT_CTX,wev,20,&s,&en);
          printf("P55 EVICT rc=%d errno=%d status=%x echo=%08x\n",rc,en,s,rd32(wev,0x10)); obs++; }
        { uint8_t w4[4]; memset(w4,0,4); wr32(w4,0,1u); int rc,en; uint32_t s=0xEEEEEEEEu;
          rc=do_ctrl(fd,client,hch4,CMD_CHANNEL_BIND,w4,4,&s,&en);
          printf("P55 reBIND rc=%d status=%x\n",rc,s); obs++; if(s){printf("P55 rebind refused\n");} }
        { uint8_t p5[3]; memset(p5,0,3); p5[0]=1; int rc,en; uint32_t s=0xEEEEEEEEu;
          rc=do_ctrl(fd,client,hch4,CMD_CHANNEL_SCHEDULE,p5,3,&s,&en);
          printf("P55 reSCHEDULE rc=%d status=%x\n",rc,s); obs++; if(s){printf("P55 resched refused\n");} }
        { uint32_t pkB=pay_lo^0x52520000u; pkB|=1u;
          write_qmd((uint32_t*)(mqmd+128*8),VA_CODE,VA_CST,VA_OUT,VA_COMP,pkB); __sync_synchronize(); sfence();
          { volatile uint32_t *bp3=mpb4+64; volatile uint64_t *r3=(volatile uint64_t*)mring4; uint64_t ek;
            bp3[8]=0x200120ADu; bp3[9]=(uint32_t)((VA_QMD+512ull*8)>>8);
            bp3[10]=0x200120AFu; bp3[11]=3u; __sync_synchronize(); sfence();
            if(gp_entry_kernel(VA_PB4+256,12,1,&ek)){failed++;goto down;}
            uint32_t put=mud4[GP_PUT_OFF/4]; uint32_t idx=put&63u;
            r3[idx]=0; sfence(); r3[idx]=ek; __sync_synchronize(); sfence();
            mud4[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
            *((volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF))=chid4; sfence();
            { int t,d=0; for(t=0;t<30;t++){ usleep(100000);__sync_synchronize();
                if(((volatile uint64_t*)mcomp)[0]==pkB){d=1;break;} }
              printf("P55 POST-BRACKET dispatch comp=%016llx want=%08x done=%d GET=%u\n",
                     (unsigned long long)((volatile uint64_t*)mcomp)[0],pkB,d,mud4[GP_GET_OFF/4]);
              if(d) printf("P55 -> R1 bracket restores launch\n");
              else printf("P55 -> R3 bracket insufficient (recipe stays fresh-TSG)\n"); } } } }
      printf("P55 qmd post w4=%08x w5=%08x w11=%08x w25=%08x\n",mqmd[4],mqmd[5],mqmd[11],mqmd[25]);
      { uint8_t p6[3]; memset(p6,0,3); p6[0]=1; int rc,en; uint32_t s=0xEEEEEEEEu;
        rc=do_ctrl(fd,client,hch4,CMD_CHANNEL_SCHEDULE,p6,3,&s,&en);
        printf("P55 RESUBMIT3 rc=%d errno=%d status=%x\n",rc,en,s); obs++; }
      { int k,f=0; uint32_t last=0; uint64_t qslot=VA_QMD;
        for(k=0;k<68;k++){
          uint32_t pk=pay_lo^0x70000000u^(uint32_t)(k*0x01010101u); pk|=1u;
          volatile uint64_t *r3=(volatile uint64_t*)mring4;
          volatile uint32_t *bp3=mpb4+64; uint64_t ek;
          { volatile uint32_t *q=(k&1)?(mqmd+64):mqmd; uint64_t qva=VA_QMD+((k&1)?256ull:0ull);
            write_qmd((uint32_t*)q,VA_CODE,VA_CST,VA_OUT,VA_COMP,pk); __sync_synchronize(); sfence();
            qslot=qva; }
          bp3[0]=0x20012000u; bp3[1]=0xC5C0u;
          bp3[2]=0x200220A8u; bp3[3]=0u; bp3[4]=0xFE000000u;
          bp3[5]=0x200221ECu; bp3[6]=0u; bp3[7]=0xFF000000u;
          bp3[8]=0x200120ADu; bp3[9]=(uint32_t)(qslot>>8);
          bp3[10]=0x200120AFu; bp3[11]=3u;
          __sync_synchronize(); sfence();
          if(gp_entry_kernel(VA_PB4+256,12,1,&ek)){f++;break;}
          { uint32_t put=mud4[GP_PUT_OFF/4]; uint32_t idx=put&63u;
            r3[idx]=0; sfence(); r3[idx]=ek; __sync_synchronize(); sfence();
            mud4[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
            *((volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF))=chid4; sfence(); last=pk; }
          { int t2,ff=0; for(t2=0;t2<20;t2++){ usleep(100000);__sync_synchronize();
              if(((volatile uint64_t*)mcomp)[0]==pk){ff=1;break;} }
            if(!ff){f++;break;} }
          if(k%16==15) printf("P55 burst k=%d GET3=%u\n",k+1,mud4[GP_GET_OFF/4]); }
        printf("P55 GR BURST fail=%d finalGET3=%u sem4=%016llx last=%08x\n",
               f,mud4[GP_GET_OFF/4],(unsigned long long)((volatile uint64_t*)msem4)[0],last);
        if(!f) printf("P55 -> B1 GR burst 68/68, wraps OK\n");
        else printf("P55 -> B2/B3 GR burst stopped\n"); }
      printf("P55 === GR PAIR BLOCK END ===\n");
          printf("P55 SUMMARY ch1_get=%u ch2_get=%u replay1=%d replay2=%d\n",
                 mud[GP_GET_OFF/4],mud2[GP_GET_OFF/4],ok1,ok2);
          if(ok1&&ok2) printf("P55 -> M1 both channels execute; multi-member OK\n");
          else if(ok1||ok2) printf("P55 -> M2 partial (datum: which chid)\n");
          else printf("P55 -> M3 neither; diff schedule side next\n");
        }
      }
      /* round-68: A/B placement + refresh discriminator (round68-designs.md) */
      { /* helper lambdas as macros: full-refresh window writer */
        #define W74_FULL(base,pkk,kk) do { volatile uint32_t *bpP=(volatile uint32_t*)((uint8_t*)mpb3+(base)); \
            bpP[0]=0x20012000u; bpP[1]=0xC5C0u; bpP[2]=0x20050017u; \
            { uint64_t sa=VA_COMP9+8ull*(uint64_t)((kk)&511); bpP[3]=(uint32_t)(sa&0xffffffffull); bpP[4]=(uint32_t)((sa>>32)&0xffffffffull);} \
            bpP[5]=(pkk); bpP[6]=0u; bpP[7]=0x01100001u; \
            bpP[8]=0x200120ADu; bpP[9]=(uint32_t)((VA_QMD+256ull*(60+(kk)))>>8); \
            bpP[10]=0x200120AFu; bpP[11]=3u; __sync_synchronize(); sfence(); } while(0)
        #define W74_MIN(base,kk) do { volatile uint32_t *bpP=(volatile uint32_t*)((uint8_t*)mpb3+(base)); \
            bpP[8]=0x200120ADu; bpP[9]=(uint32_t)((VA_QMD+256ull*(60+(kk)))>>8); \
            bpP[10]=0x200120AFu; bpP[11]=3u; __sync_synchronize(); sfence(); } while(0)
        int k,okslot=0,stalls=0,getadv=0,expectadv=0,gseq=0; unsigned short getd;
        uint32_t pks[60]; int fin[60]; double det_ms[60]; struct timespec tb,te;
        for(k=0;k<60;k++){
          int G=1; uint64_t wbase; int mode; /* mode 0=A@256 full,1=A@1024 full,2=B@1024 min,3=C batched*/
          if(k<20){ G=1; wbase=((k&1)==0)?256:1024; mode=(k&1)==0?0:1; }
          else if(k<40){ G=1; wbase=1024; mode=(k&1)==0?0:2; }
          else { G=2; wbase=1024; mode=3; }
          int need=(k%G)+1, j0=k-need+1, j; int mm=k-j0;
          uint32_t pk=pay_lo^0x66000000u^((uint32_t)k*0x00C33007u); pk|=1u;
          pks[k]=pk; fin[k]=0; det_ms[k]=-1.0;
          write_qmd((uint32_t*)((uint8_t*)mqmd+256ull*(60+k)),VA_CODE,VA_CST,VA_OUT,
                    VA_COMP9+8ull*(uint64_t)(k&511),pk);
          __sync_synchronize(); sfence();
          if(mode==0||mode==1){ W74_FULL(wbase,pk,k); }
          else if(mode==2){ W74_MIN(wbase,k); }
          else { W74_FULL(1024+(size_t)mm*512,pk,k); }
          __sync_synchronize(); sfence();
          { volatile uint64_t *r3=(volatile uint64_t*)mring3; uint64_t ek;
            uint64_t eb = (mode==3)? (VA_PB3+1024+(uint64_t)mm*512) : (VA_PB3+wbase);
            uint32_t dw = 12;
            if(gp_entry_kernel(eb,dw,1,&ek)){failed++;break;}
            uint32_t put=mud3[GP_PUT_OFF/4];
            r3[put&63u]=0; sfence(); r3[put&63u]=ek; __sync_synchronize(); sfence();
            mud3[GP_PUT_OFF/4]=(put+1)&63u; __sync_synchronize(); sfence();
            if((k%G)==(G-1)||k==59){
              uint32_t gpre,gpost; int got=0; int pass;
              *((volatile uint32_t*)((uint8_t*)mwin+WINDOW_DOORBELL_OFF))=chid3; sfence();
              clock_gettime(CLOCK_MONOTONIC,&tb);
              gpre=mud3[GP_GET_OFF/4];
              for(pass=1;pass<=120&&got<need;pass++){ usleep(100000); __sync_synchronize();
                for(j=j0;j<=k;j++){ if(!fin[j]){
                    volatile uint64_t *slot=(volatile uint64_t*)((uint8_t*)mcomp9+8ull*(j&511));
                    if(*slot==(uint64_t)pks[j]){ fin[j]=1; got++; okslot++;
                      clock_gettime(CLOCK_MONOTONIC,&te);
                      det_ms[j]=(te.tv_sec-tb.tv_sec)*1000.0+(te.tv_nsec-tb.tv_nsec)/1e6;
                      printf("P74 RESK%d ms=%.1f comp=%08x\n",j,det_ms[j],pks[j]); } } } }
              gpost=mud3[GP_GET_OFF/4];
              if(got<need) stalls++;
              getd=(unsigned short)((gpost-gpre)&63u);
              getadv+=(int)getd; expectadv+=need;
              const char*mn=mode==0?"A256FULL":mode==1?"A1024FULL":mode==2?"B1024MIN":"CBATCH";
              printf("P74 GROUP%d %s bell-K%d slots=%d/%d GETDELTA=%u%s\n",
                     gseq,mn,need,got,need,(unsigned)getd,(got<need)?" SHORT":"");
              gseq++; } } }
        #undef W74_FULL
        #undef W74_MIN
        printf("P74 GETSUM adv=%d expect=%d stalls=%d okslots=%d\n",getadv,expectadv,stalls,okslot);
        { int a0=0,a1=0,b0=0,b1=0,c2=0,i;
          for(i=0;i<20;i++) if(fin[i]) { if((i&1)==0) a0++; else a1++; }
          for(i=20;i<40;i++) if(fin[i]) { if((i&1)==0) b0++; else b1++; }
          for(i=40;i<60;i+=2) c2+=fin[i]+fin[i+1];
          printf("P74 ARMS A256=%d/10 A1024=%d/10 B-full=%d/10 B-min=%d/10 C-batchK2=%d/20\n",
                 a0,a1,b0,b1,c2);
          if(a0+a1+b0+b1+c2==60) printf("P74 -> PD1 placement-insensitive all-lands\n");
          else if(a0>0&&a1==0) printf("P74 -> PD2 placement-sensitive serialize-final\n");
          else if(b1<b0) printf("P74 -> PD3 prefix-required-at-offset\n");
          else printf("P74 -> MIXED see ARMS breakdown\n"); } }
      dumpw("userd post",(const void*)mud,0xC0);
      dumpw("sem page post words0-3",(const void*)msem,16);
      dumpw("sem2 page post words0-3",(const void*)msem2,16);
    }
down:
    if(mud){ uint32_t g=mud[GP_GET_OFF/4],t=mud[GP_PUT_OFF/4];
      usleep(300000); checks++;
      printf("P55 quiesce GET_stable=%d PUT_stable=%d\n",
             g==mud[GP_GET_OFF/4],t==mud[GP_PUT_OFF/4]); }
    if(hcopy2)printf("P55 free copy2=%x\n",do_free(fd,client,hch2,hcopy2));
    if(hch2)  printf("P55 free chan2=%x\n",do_free(fd,client,hgrp2,hch2));
    if(hcopy)printf("P55 free copy=%x\n",do_free(fd,client,hch,hcopy));
    if(hch)  printf("P55 free chan=%x\n",do_free(fd,client,hgrp,hch));
    if(hgrp2)printf("P55 free group2=%x\n",do_free(fd,client,hdev,hgrp2));
    if(hgrp) printf("P55 free group=%x\n",do_free(fd,client,hdev,hgrp));
    if(hum)  printf("P55 free window-obj=%x\n",do_free(fd,client,hsub,hum));
    if(hring)printf("P55 free ring=%x\n",do_free(fd,client,hdev,hring));
    if(hpb)  printf("P55 free pb=%x\n",do_free(fd,client,hdev,hpb));
    if(hsem) printf("P55 free sem=%x\n",do_free(fd,client,hdev,hsem));
    if(hgr3d)printf("P55 free gr3d=%x\n",do_free(fd,client,hch3,hgr3d));
    if(hch3)  printf("P55 free chan3=%x\n",do_free(fd,client,hgrp3,hch3));
    if(hgrp3) printf("P55 free group3=%x\n",do_free(fd,client,hdev,hgrp3));
    if(huobj3)printf("P55 free userd3-video=%x\n",do_free(fd,client,hdev,huobj3));
    if(hpb3)  printf("P55 free pb3=%x\n",do_free(fd,client,hdev,hpb3));
    if(hring3)printf("P55 free ring3=%x\n",do_free(fd,client,hdev,hring3));
    if(hsem3) printf("P55 free sem3=%x\n",do_free(fd,client,hdev,hsem3));
    if(hvirt2)printf("P55 free virt2=%x\n",do_free(fd,client,hdev,hvirt2));
    if(huobj)printf("P55 free userd-video=%x\n",do_free(fd,client,hdev,huobj));
    if(hvdef)printf("P55 free vas-def=%x\n",do_free(fd,client,hdev,hvdef));
    if(hva)  printf("P55 free vas=%x\n",do_free(fd,client,hdev,hva));
    if(mpb)munmap((void*)mpb,FRAME_64K);
    if(mring)munmap((void*)mring,FRAME_64K);
    if(msem)munmap((void*)msem,FRAME_64K);
    if(mud)munmap((void*)mud,FRAME_64K);
    if(mwin)munmap((void*)mwin,0x10000);
    if(mud3)munmap((void*)mud3,FRAME_64K);
    if(mud4)munmap((void*)mud4,FRAME_64K);
    if(mcode)munmap((void*)mcode,FRAME_64K);
    if(mcst)munmap((void*)mcst,FRAME_64K);
    if(mout)munmap((void*)mout,FRAME_64K);
    if(mqmd)munmap((void*)mqmd,FRAME_64K);
    if(mcomp)munmap((void*)mcomp,FRAME_64K);
    if(gpfd9>=0)close(gpfd9);
    if(gpfd8>=0)close(gpfd8);
    if(gpfd7>=0)close(gpfd7);
    if(gpfd6>=0)close(gpfd6);
    if(gpfd5>=0)close(gpfd5);
    if(gpfd4>=0)close(gpfd4);
    if(gpfd3>=0)close(gpfd3);
    if(gpfd2>=0)close(gpfd2);
    if(gpfd>=0)close(gpfd);
    if(gfd>=0){printf("P55 closing gpu node (wedge possible by known defect)\n");close(gfd);}
    close(fd);
    printf("P55 done checks=%u failed=%u obs=%u mismatched=%u\n",
           checks,failed,obs,mismatch);
    return failed?10:0;
}
