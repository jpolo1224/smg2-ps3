// spu_time <vtx_spu.elf> <jobs.bin>: runs one picture's recorded jobs (debug/jobs.txt) on a model of a real SPU and says how long they take:
// two instructions at a time in order, waits for results, branches with and without their hints, transfers. Not modelled: other traffic on the bus.
// Also a checksum of everything written, so two builds of the program can be compared.
#include "spu_step.h"
#include <unordered_map>
#include <memory>
static void cls(u32 o,int&pipe,int&lat,int&stall){u32 op=o>>21,o4=o>>28,o9=o>>23,o8=o>>24,o7=o>>25;pipe=0;lat=2;stall=0;
 if(o4==0xb){pipe=1;lat=4;return;} if(o4==8){lat=2;return;} if(o4==0xc){lat=7;return;} if(o4>=0xd){lat=6;return;}
 if(o8==0x34||o8==0x24){pipe=1;lat=6;return;} if(o9==0x61||o9==0x67||o9==0x41||o9==0x47){pipe=1;lat=6;return;}
 if(o7==8||o7==9){pipe=1;lat=15;return;} if(o9==0x60||o9==0x62||o9==0x64||o9==0x66||o9==0x40||o9==0x42||o9==0x44||o9==0x46){pipe=1;lat=4;return;}
 if(o7==0x21||(o9>=0x81&&o9<=0x83)||o9==0xc1)return; if(o9==0x65){pipe=1;lat=4;return;} if(o8==0x74||o8==0x75||o8==0x76){lat=7;return;}
 if((op>=0x1c4&&op<=0x1c7)||(op>=0x144&&op<=0x147)||op==0x0d||op==0x0f||op==0x10d){pipe=1;lat=6;return;}
 if((op>=0x1a8&&op<=0x1ac)||(op>=0x128&&op<=0x12b)||op==0x35){pipe=1;lat=4;return;}
 if(op<=3){pipe=1;lat=0;return;} if(op==0x201){lat=0;return;} if(op>=0x1b0&&op<=0x1ff&&op!=0x1c0&&op!=0x1c1){pipe=1;lat=4;return;}
 if(op>=0x2c4&&op<=0x2c6){lat=6;return;} if((op>=0x2cc&&op<=0x2ce)||(op>=0x35c&&op<=0x35f)){lat=13;stall=6;return;}
 if((op>=0x3c4&&op<=0x3c7)||op==0x3cc||op==0x3ce||op==0x3d4){lat=7;return;}
 if(op==0x253||op==0x2b4||op==0x0d3||op==0x1a||(op>=0x58&&op<=0x5f)||(op>=0x78&&op<=0x7f)||op==0x48||op==0x49)lat=4;}
static u32 be32(const u8*p){return u32(p[0])<<24|p[1]<<16|p[2]<<8|p[3];} static u16 be16(const u8*p){return p[0]<<8|p[1];}
static void wr32(u8*p,u32 v){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static std::vector<u8> file(const char*n){FILE*f=fopen(n,"rb");if(!f){fprintf(stderr,"no %s\n",n);exit(1);}std::vector<u8> v;u8 b[65536];size_t k;while((k=fread(b,1,sizeof b,f)))v.insert(v.end(),b,b+k);fclose(f);return v;}
static std::unordered_map<u32,std::unique_ptr<u8[]>> mem;static u8*page(u32 a){auto&p=mem[a>>12];if(!p){p.reset(new u8[4096]());}return p.get()+(a&4095);}
int main(int ac,char**av){
 if(ac<3)return 1;fesetround(FE_TOWARDZERO);const auto elf=file(av[1]),jb=file(av[2]);const u32 n=be32(&jb[0]);const u8*jobs=&jb[4];
 for(size_t o=4+n*336ul;o+4100<=jb.size();o+=4100)memcpy(page(be32(&jb[o])),&jb[o+4],4096);
 M m;m.ls.assign(0x40000,0);const u32 ph=be32(&elf[28]);for(int i=0;i<be16(&elf[44]);i++){const u8*h=&elf[ph+i*32];if(be32(h)==1)memcpy(&m.ls[be32(h+8)],&elf[be32(h+4)],be32(h+16));}
 m.pc=be32(&elf[24]);memset(m.r,0,sizeof m.r);const u32 RING=0x7F000000;m.r[1].sw(0,0x3FFF0);m.r[3].sw(1,RING);
 u64 cyc=0,rdy[128]={},insns=0,brk=0,brkc=0,waits=0,bus=0,moved=0,hintStall=0,done[32]={},dep=0;u32 ch[32]={},hintAt=~0u,hintTo=0;u64 hintWhen=0;
 std::vector<u64> prof(0x10000),turns(0x10000);u32 lastpc=~0u;int lastpipe=0;u32 next=0;struct G{u64 jobs=0,verts=0,cyc=0,wait=0,brk=0;};std::map<std::string,G> by;u64 jc=0,jw=0,jb0=0;std::set<u32> out;Eff e;std::string why;
 auto sig=[&](const u8*j){std::string s=be16(j+22)&2?"run":"one";if(be32(j+16+8+240+40+4))s+=" jointed";static const char*K[]={"","joint","tm","pos","nrm","c0","c1"};static const char*F[]={"u8","s8","u16","s16","f"};
  for(int a=0;a<be16(j+20);a++){const u8*t=j+24+a*24;if(!t[0])break;char b[48];if(t[0]<3)snprintf(b,48," %s",K[t[0]]);else snprintf(b,48," %s%s:%s%s",t[0]<7?K[t[0]]:"t",t[0]<7?"":std::to_string(t[0]-7).c_str(),t[1]?"":"=",(t[0]==5||t[0]==6)?"c":F[t[2]]);s+=b;}return s;};
 while(next<n||!done[31]){
  const u32 pc=m.pc;const u32 x=be32(&m.ls[pc]);int p,l,s;cls(x,p,l,s);const u32 op=x>>21,ra=x>>7&127,rt=x&127;bool chan=op==0xd||op==0xf||op==0x10d;u64 extra=0;e.rd.clear();e.wr=-1;
  if(chan){m.pc+=4;if(op==0x10d){e.rd.push_back(rt);const u32 v=m.r[rt].w(0);ch[ra]=v;
    if(ra==21){const u32 c=v&0xff,ls=ch[16],ea=ch[18],sz=ch[19],tag=ch[20]&31;
     if(c==0x40||c==0x20){for(u32 k=0;k<sz;){const u32 a=ea+k,r=std::min(sz-k,4096-(a&4095));
        if(a-RING<0x10000){u8 z[4096]={};if(c==0x40){ // the ring: its counters, or a job
           if(a-RING<0x980){for(u32 q=0;q<r;q+=128){u32 w=a-RING+q;wr32(z+q,w==0?n:w==256?1:0);}if(next>=n)done[31]=1;}else{const u32 w=(a-RING-0xA80)%384,k=((a-RING-0xA80)/384-next)&63;if(next+k<n&&w<336)memcpy(z,jobs+(next+k)*336ul+w,std::min(r,336-w));}memcpy(&m.ls[ls+k],z,r);}
          else if(a-RING==384&&be32(&m.ls[ls+k])>next){const u8*j=jobs+next*336ul;auto&g=by[sig(j)];g.jobs++;g.verts+=be16(j+16);g.cyc+=cyc-jc;g.wait+=waits-jw;g.brk+=brkc-jb0;jc=cyc;jw=waits;jb0=brkc;next++;}}
        else if(c==0x40)memcpy(&m.ls[ls+k],page(a),r);else{memcpy(page(a),&m.ls[ls+k],r);for(u32 q=a&~127u;q<a+r;q+=128)out.insert(q);} k+=r;}
      bus=std::max(bus,cyc)+sz/8;done[tag]=std::max(done[tag],bus+(c==0x40?700:300));moved+=sz;}}
    }else{e.wr=rt;V d{};d.sw(0,op==0xf?1:ra==8?(u32)-(s64)(cyc/40):ra==24?ch[22]:0);if(ra==24){u64 t=cyc;for(int k=0;k<31;k++)if(ch[22]>>k&1)t=std::max(t,done[k]);extra=t-cyc;waits+=extra;}m.r[rt]=d;}
  }else if(!step(m,e,why)){fprintf(stderr,"stopped at %05x: %s (%u of %u jobs)\n",pc,why.c_str(),next,n);return 1;}
  u64 at=0;for(int r:e.rd)at=std::max(at,rdy[r]);const u64 c0=cyc;
  const bool pair=lastpc!=~0u&&!(lastpc&7)&&pc==lastpc+4&&lastpipe==0&&p==1&&at<=cyc;at=pair?cyc:std::max(at,cyc+1);if(at>cyc+1)dep+=at-cyc-1;
  cyc=at+s+extra;if(e.wr>=0)rdy[e.wr]=(chan?cyc:at)+l;lastpipe=p;lastpc=pair?~0u:pc;insns++;
  if(x>>25==8||x>>25==9){const s32 ro=s32((x>>14&0x180|(x&127))<<23)>>21;hintAt=(pc+ro)&0x3fffc;hintTo=((x>>25==9?pc:0)+(s32(x<<9)>>16)*4)&0x3fffc;hintWhen=at;}
  else if(op==0x1ac&&!(x&0x100000)){const s32 ro=s32((x>>7&0x180|(x&127))<<23)>>21;hintAt=(pc+ro)&0x3fffc;hintTo=m.r[ra].w(0)&0x3fffc;hintWhen=at;}
  const u32 o9=x>>23;const bool br=o9==0x60||o9==0x62||o9==0x64||o9==0x66||o9==0x40||o9==0x42||o9==0x44||o9==0x46||(op>=0x128&&op<=0x12b)||op==0x1a8||op==0x1a9;
  if(br){const bool taken=m.pc!=((pc+4)&0x3fffc);if(taken)lastpc=~0u;u64 c=0;
   if(hintAt==pc){if(m.pc!=hintTo)c=18;else if(cyc-hintWhen<15){c=15-(cyc-hintWhen);hintStall+=c;}}else if(taken)c=18;
   if(c>=18)brk++;brkc+=c;cyc+=c;turns[pc>>2]+=c;}
  prof[pc>>2]+=cyc-c0;
 }
 u64 h=1469598103934665603ull;for(u32 a:out){const u8*q=page(a);for(int i=0;i<128;i++)h=(h^q[i])*1099511628211ull;}
 if(ac>4){FILE*f=fopen(av[4],"w");for(u32 a:out){fprintf(f,"%08x ",a);const u8*q=page(a);for(int i=0;i<128;i++)fprintf(f,i%4==3?"%02x ":"%02x",q[i]);fputc('\n',f);}fclose(f);}
 u64 verts=0;for(u32 i=0;i<n;i++)verts+=be16(jobs+i*336ul+16);
 printf("%u jobs, %llu corners: %.2f ms on one SPU, %.2f ms on each of four (3.2 GHz) | %.0f cycles a corner | %.0f instructions a corner, %.2f a cycle\n",n,verts,cyc/3.2e6,cyc/12.8e6,(double)cyc/verts,(double)insns/verts,(double)insns/cyc);
 printf("of it: waiting for transfers %.0f%%, wrong turns %.0f%%, waiting for results %.0f%% | %llu KB moved | written: %016llx\n",100.*waits/cyc,100.*brkc/cyc,100.*dep/cyc,moved>>10,h);
 std::vector<std::pair<u64,std::string>> v;for(auto&g:by)v.push_back({g.second.cyc,g.first});std::sort(v.rbegin(),v.rend());
 for(size_t i=0;i<v.size()&&i<14;i++){auto&g=by[v[i].second];printf("%5.1f%% %5llu jobs %7llu corners %5.0f cycles each (%4.0f transfers, %4.0f turns) %s\n",100.*g.cyc/cyc,g.jobs,g.verts,(double)g.cyc/g.verts,(double)g.wait/g.verts,(double)g.brk/g.verts,v[i].second.c_str());}
 if(ac>3){FILE*f=fopen(av[3],"w");for(u32 i=0;i<prof.size();i++)if(prof[i])fprintf(f,"%05x %08x %llu %llu\n",i*4,be32(&m.ls[i*4]),prof[i],turns[i]);fclose(f);}
}
