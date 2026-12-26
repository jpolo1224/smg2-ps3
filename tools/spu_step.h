// spu_step.h: runs SPU code one instruction at a time (for tools/spu_time.cpp)
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <cfenv>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <algorithm>
#pragma STDC FENV_ACCESS ON
typedef uint8_t u8;typedef uint16_t u16;typedef uint32_t u32;typedef int32_t s32;typedef uint64_t u64;typedef int64_t s64;typedef int16_t s16;typedef int8_t s8;
struct V{u8 b[16];
 u32 w(int i)const{return u32(b[i*4])<<24|b[i*4+1]<<16|b[i*4+2]<<8|b[i*4+3];} void sw(int i,u32 v){b[i*4]=v>>24;b[i*4+1]=v>>16;b[i*4+2]=v>>8;b[i*4+3]=v;}
 u16 h(int i)const{return b[i*2]<<8|b[i*2+1];} void sh(int i,u16 v){b[i*2]=v>>8;b[i*2+1]=v;}
 u64 d(int i)const{return u64(w(i*2))<<32|w(i*2+1);} void sd(int i,u64 v){sw(i*2,v>>32);sw(i*2+1,(u32)v);}
 float f(int i)const{u32 x=w(i);float r;memcpy(&r,&x,4);return r;} void sf(int i,float v){u32 x;memcpy(&x,&v,4);if((x&0x7f800000)==0)x=0;sw(i,x);}
 double g(int i)const{u64 x=d(i);double r;memcpy(&r,&x,8);return r;} void sg(int i,double v){u64 x;memcpy(&x,&v,8);sd(i,x);}
};
static float fz(float v){u32 x;memcpy(&x,&v,4);if(!(x&0x7f800000))return 0;return v;}
struct M{u32 entry=0;u32 tagmask=~0u;int polls=0;u32 pollpc=0;V r[128];std::vector<u8> ls;u32 pc;};
enum K{SEQ,END_PIECE,HALT};
struct Eff{std::vector<int> rd;int wr=-1;K k=SEQ;};
static std::map<std::string,int> unk;
static u32 putcnt=0;
// returns effects; executes one instruction
static bool step(M&m,Eff&e,std::string&why){
 u32 pc=m.pc&0x3fffc;const u8*c=&m.ls[pc];u32 o=u32(c[0])<<24|c[1]<<16|c[2]<<8|c[3];
 int rt=o&127,ra=o>>7&127,rb=o>>14&127,rc=rt,rt4=o>>21&127;int i7=rb,si7=(s32)(rb<<25)>>25;int i8=o>>14&255;s32 si10=(s32)(o<<8)>>22;s32 si16=(s32)(o<<9)>>16;u32 i16=o>>7&0xffff,i18=o>>7&0x3ffff;
 u32 op=o>>21;m.pc=(pc+4)&0x3fffc;e.rd.clear();e.wr=-1;e.k=SEQ;V&R=m.r[rt];V d{};
 auto use=[&](int x){e.rd.push_back(x);return m.r[x];};auto W=[&](const V&v){m.r[rt]=v;e.wr=rt;return true;};
 auto ld=[&](u32 a){V v;memcpy(v.b,&m.ls[a&0x3fff0],16);return v;};auto st=[&](u32 a){V v=use(rt);memcpy(&m.ls[a&0x3fff0],v.b,16);};
 auto jump=[&](u32 t,bool piece){m.pc=t&0x3fffc;if(piece)e.k=END_PIECE;};
 // RRR
 u32 o4=o>>28;
 if(o4==8||(o4>=0xb&&o4!=0xb+100)){ if(o4==8||o4>=0xb){V a=use(ra),b=use(rb),q=use(rc);
  if(o4==8){for(int i=0;i<16;i++)d.b[i]=(q.b[i]&b.b[i])|(~q.b[i]&a.b[i]);}
  else if(o4==0xb){for(int i=0;i<16;i++){u8 s=q.b[i];d.b[i]=(s&0xc0)==0x80?0:(s&0xe0)==0xc0?0xff:(s&0xe0)==0xe0?0x80:(s&16?b.b[s&15]:a.b[s&15]);}}
  else if(o4==0xc){for(int i=0;i<4;i++)d.sw(i,(s32)(s16)a.w(i)*(s16)b.w(i)+q.w(i));}
  else for(int i=0;i<4;i++){float x=fz(a.f(i)),y=fz(b.f(i)),z=fz(q.f(i));d.sf(i,o4==0xe?fmaf(x,y,z):o4==0xf?fmaf(x,y,-z):fmaf(-x,y,z));}
  m.r[rt4]=d;e.wr=rt4;return true;}}
 // RI18
 switch(o>>25){case 0x8:case 0x9:return true;case 0x21:for(int i=0;i<4;i++)d.sw(i,i18);return W(d);}
 // RI10
 switch(o>>24){
 #define F4(x) {V a=use(ra);for(int i=0;i<4;i++){u32 A=a.w(i);d.sw(i,x);}return W(d);}
 #define F8(x) {V a=use(ra);for(int i=0;i<8;i++){u16 A=a.h(i);d.sh(i,x);}return W(d);}
 #define F16(x) {V a=use(ra);for(int i=0;i<16;i++){u8 A=a.b[i];d.b[i]=x;}return W(d);}
 case 4:F4(A|si10) case 5:F8(A|si10) case 6:F16(A|si10) case 0xc:F4(si10-A) case 0xd:F8(si10-A) case 0x14:F4(A&si10) case 0x15:F8(A&si10) case 0x16:F16(A&si10)
 case 0x1c:F4(A+si10) case 0x1d:F8(A+si10) case 0x44:F4(A^si10) case 0x45:F8(A^si10) case 0x46:F16(A^si10)
 case 0x24:{V a=use(ra);st(a.w(0)+si10*16);return true;} case 0x34:{V a=use(ra);return W(ld(a.w(0)+si10*16));}
 case 0x4c:F4((s32)A>si10?~0u:0) case 0x4d:F8((s16)A>si10?~0:0) case 0x4e:F16((s8)A>(s8)si10?~0:0) case 0x5c:F4(A>(u32)si10?~0u:0) case 0x5d:F8(A>(u16)si10?~0:0) case 0x5e:F16(A>(u8)si10?~0:0)
 case 0x7c:F4(A==(u32)si10?~0u:0) case 0x7d:F8(A==(u16)si10?~0:0) case 0x7e:F16(A==(u8)si10?~0:0)
 case 0x74:F4((s32)(s16)A*si10) case 0x75:F4((A&0xffff)*(u32)(si10&0xffff)) case 0x4f:case 0x5f:case 0x7f:use(ra);return true;}
 // RI16
 switch(o>>23){
 case 0x40:{bool t=use(rt).w(0)==0;if(t)jump(pc+si16*4,0);return true;} case 0x42:{bool t=use(rt).w(0)!=0;if(t)jump(pc+si16*4,0);return true;}
 case 0x44:{bool t=(use(rt).w(0)&0xffff)==0;if(t)jump(pc+si16*4,0);return true;} case 0x46:{bool t=(use(rt).w(0)&0xffff)!=0;if(t)jump(pc+si16*4,0);return true;}
 case 0x41:st(si16*4);return true;case 0x47:st(pc+si16*4);return true;case 0x61:return W(ld(si16*4));case 0x67:return W(ld(pc+si16*4));
 case 0x60:jump(si16*4,0);return true;case 0x64:jump(pc+si16*4,0);return true;
 case 0x62:d.sw(0,pc+4);W(d);jump(si16*4,1);return true;case 0x66:d.sw(0,pc+4);W(d);jump(pc+si16*4,1);return true;
 case 0x65:for(int i=0;i<16;i++)d.b[i]=(i16>>(15-i)&1)?0xff:0;return W(d);
 case 0x81:for(int i=0;i<4;i++)d.sw(i,si16);return W(d);case 0x82:for(int i=0;i<4;i++)d.sw(i,i16<<16);return W(d);case 0x83:for(int i=0;i<8;i++)d.sh(i,i16);return W(d);
 case 0xc1:{V a=use(rt);for(int i=0;i<4;i++)d.sw(i,a.w(i)|i16);return W(d);}}
 // RI8
 switch(o>>22){
 case 0x1d8:case 0x1d9:{V a=use(ra);bool s=(o>>22)==0x1d8;for(int i=0;i<4;i++){double x=ldexp((double)fz(a.f(i)),173-i8);d.sw(i,s?(x>=2147483647.?0x7fffffff:x<=-2147483648.?0x80000000:(u32)(s32)x):(x>=4294967295.?~0u:x<=0?0:(u32)x));}return W(d);}
 case 0x1da:{V a=use(ra);for(int i=0;i<4;i++)d.sf(i,(float)ldexp((double)(s32)a.w(i),i8-155));return W(d);} case 0x1db:{V a=use(ra);for(int i=0;i<4;i++)d.sf(i,(float)ldexp((double)a.w(i),i8-155));return W(d);}}
 #define B4(x) {V a=use(ra),b=use(rb);for(int i=0;i<4;i++){u32 A=a.w(i),B=b.w(i);d.sw(i,x);}return W(d);}
 #define B8(x) {V a=use(ra),b=use(rb);for(int i=0;i<8;i++){u16 A=a.h(i),B=b.h(i);d.sh(i,x);}return W(d);}
 #define B16(x) {V a=use(ra),b=use(rb);for(int i=0;i<16;i++){u8 A=a.b[i],B=b.b[i];d.b[i]=x;}return W(d);}
 #define BF(x) {V a=use(ra),b=use(rb);for(int i=0;i<4;i++){float A=fz(a.f(i)),B=fz(b.f(i));d.sf(i,x);}return W(d);}
 #define CF(x) {V a=use(ra),b=use(rb);for(int i=0;i<4;i++){float A=fz(a.f(i)),B=fz(b.f(i));d.sw(i,(x)?~0u:0);}return W(d);}
 #define BD(x) {V a=use(ra),b=use(rb),c=op>=0x35c&&op<=0x35f?use(rt):V{};for(int i=0;i<2;i++){double A=a.g(i),B=b.g(i),C=c.g(i);(void)C;d.sg(i,x);}return W(d);}
 #define C4(x) {V a=use(ra),b=use(rb),c=use(rt);for(int i=0;i<4;i++){u32 A=a.w(i),B=b.w(i),C=c.w(i);d.sw(i,x);}return W(d);}
 auto shl=[&](V a,int by,int bi){V x{};for(int i=0;i<16;i++){int s=i+by;u32 v=(s<16?a.b[s]:0)<<8|(s+1<16?a.b[s+1]:0);x.b[i]=v>>(8-bi);}return x;};
 auto shr=[&](V a,int by,int bi){V x{};for(int i=0;i<16;i++){int s=i-by;u32 v=(s-1>=0&&s-1<16?a.b[s-1]:0)<<8|(s>=0&&s<16?a.b[s]:0);x.b[i]=v>>bi;}return x;};
 auto rot=[&](V a,int by,int bi){V x{};for(int i=0;i<16;i++){int s=(i+by)&15;u32 v=a.b[s]<<8|a.b[(s+1)&15];x.b[i]=v>>(8-bi);}return x;};
 auto ins=[&](u32 a,int n){for(int i=0;i<16;i++)d.b[i]=0x10+i;a&=15&~(n-1);int b0=n==1?3:n==2?2:0;for(int i=0;i<n;i++)d.b[a+i]=b0+i;return W(d);};
 auto bi=[&](bool t,bool link){u32 x=use(ra).w(0);if(link){d.sw(0,pc+4);W(d);}if(t)jump(x,!(op>=0x128&&op<=0x12b&&(x&0x3fffc)>=m.entry&&(x&0x3fffc)<=pc));return true;};
 switch(op){
 case 0:why="stop";return false;case 1:case 2:case 3:case 0x201:case 0x1ac:case 0x10c:return true;
 case 0xc:return W(d);case 0xd:case 0xf:if(ra==24){if(m.pollpc==pc){if(++m.polls>3){why="waiting on transfer";return false;}}else{m.pollpc=pc;m.polls=0;}d.sw(0,op==0xf?1:m.tagmask);return W(d);}if(op==0xf){d.sw(0,1);return W(d);}why="rdch"+std::to_string(ra);return false;
 case 0x10d:{u32 v=use(rt).w(0);if(ra==21){if((v&0x40)||(v&0x80)){why="mfc get/atomic";return false;}putcnt++;}else if(ra==22)m.tagmask=v;else if(ra>=28){why="mailbox";return false;}return true;}
 case 0x40:B4(B-A) case 0x41:B4(A|B) case 0x42:B4(B>=A) case 0x48:B8(B-A) case 0x49:B4(~(A|B)) case 0x53:B16(A>B?A-B:B-A)
 case 0x58:B4((B&31)?A<<(B&31)|A>>(32-(B&31)):A) case 0x59:B4(((0-B)&63)>31?0:A>>((0-B)&63)) case 0x5a:B4((s32)A>>std::min<u32>((0-B)&63,31)) case 0x5b:B4((B&63)>31?0:A<<(B&63))
 case 0x5c:B8((B&15)?A<<(B&15)|A>>(16-(B&15)):A) case 0x5d:B8(((0-B)&31)>15?0:A>>((0-B)&31)) case 0x5e:B8((s16)A>>std::min<u32>((0-B)&31,15)) case 0x5f:B8((B&31)>15?0:A<<(B&31))
 case 0x78:F4((i7&31)?A<<(i7&31)|A>>(32-(i7&31)):A) case 0x79:F4(((0-i7)&63)>31?0:A>>((0-i7)&63)) case 0x7a:F4((s32)A>>std::min<u32>((0-i7)&63,31)) case 0x7b:F4((i7&63)>31?0:A<<(i7&63))
 case 0x7c:F8((i7&15)?A<<(i7&15)|A>>(16-(i7&15)):A) case 0x7d:F8(((0-i7)&31)>15?0:A>>((0-i7)&31)) case 0x7e:F8((s16)A>>std::min<u32>((0-i7)&31,15)) case 0x7f:F8((i7&31)>15?0:A<<(i7&31))
 case 0xc0:B4(A+B) case 0xc1:B4(A&B) case 0xc2:B4(A+B<A) case 0xc8:B8(A+B) case 0xc9:B4(~(A&B)) case 0xd3:B16((A+B+1)>>1)
 case 0x128:{bool t=use(rt).w(0)==0;return bi(t,0);} case 0x129:{bool t=use(rt).w(0)!=0;return bi(t,0);} case 0x12a:{bool t=!(use(rt).w(0)&0xffff);return bi(t,0);} case 0x12b:{bool t=use(rt).w(0)&0xffff;return bi(t,0);}
 case 0x1a8:return bi(1,0);case 0x1a9:return bi(1,1);
 case 0x144:{V a=use(ra),b=use(rb);st(a.w(0)+b.w(0));return true;} case 0x1c4:{V a=use(ra),b=use(rb);return W(ld(a.w(0)+b.w(0)));}
 case 0x1b0:{V a=use(ra);u32 v=0;for(int i=0;i<4;i++)v=v<<1|(a.w(i)&1);d.sw(0,v);return W(d);} case 0x1b1:{V a=use(ra);u32 v=0;for(int i=0;i<8;i++)v=v<<1|(a.h(i)&1);d.sw(0,v);return W(d);} case 0x1b2:{V a=use(ra);u32 v=0;for(int i=0;i<16;i++)v=v<<1|(a.b[i]&1);d.sw(0,v);return W(d);}
 case 0x1b4:{u32 v=use(ra).w(0);for(int i=0;i<4;i++)d.sw(i,v>>(3-i)&1?~0u:0);return W(d);} case 0x1b5:{u32 v=use(ra).w(0);for(int i=0;i<8;i++)d.sh(i,v>>(7-i)&1?~0:0);return W(d);} case 0x1b6:{u32 v=use(ra).w(0);for(int i=0;i<16;i++)d.b[i]=v>>(15-i)&1?0xff:0;return W(d);}
 case 0x1b8:{V a=use(ra);for(int i=0;i<4;i++)d.sf(i,1.f/a.f(i));return W(d);} case 0x1b9:{V a=use(ra);for(int i=0;i<4;i++)d.sf(i,1.f/sqrtf(fabsf(a.f(i))));return W(d);} case 0x3d4:{use(ra);return W(use(rb));}
 case 0x1cc:{V a=use(ra);return W(rot(a,use(rb).w(0)>>3&15,0));} case 0x1cd:{V a=use(ra);return W(shr(a,(0-(use(rb).w(0)>>3))&31,0));} case 0x1cf:{V a=use(ra);return W(shl(a,use(rb).w(0)>>3&31,0));}
 case 0x1d8:{V a=use(ra);return W(rot(a,0,use(rb).w(0)&7));} case 0x1d9:{V a=use(ra);return W(shr(a,0,(0-use(rb).w(0))&7));} case 0x1db:{V a=use(ra);return W(shl(a,0,use(rb).w(0)&7));}
 case 0x1dc:{V a=use(ra);return W(rot(a,use(rb).w(0)&15,0));} case 0x1dd:{V a=use(ra);return W(shr(a,(0-use(rb).w(0))&31,0));} case 0x1df:{V a=use(ra);return W(shl(a,use(rb).w(0)&31,0));}
 case 0x1f8:return W(rot(use(ra),0,i7&7));case 0x1f9:return W(shr(use(ra),0,(0-i7)&7));case 0x1fb:return W(shl(use(ra),0,i7&7));case 0x1fc:return W(rot(use(ra),i7&15,0));case 0x1fd:return W(shr(use(ra),(0-i7)&31,0));case 0x1ff:return W(shl(use(ra),i7&31,0));
 case 0x1d4:case 0x1d5:case 0x1d6:case 0x1d7:{V a=use(ra),b=use(rb);return ins(a.w(0)+b.w(0),1<<(op-0x1d4));} case 0x1f4:case 0x1f5:case 0x1f6:case 0x1f7:return ins(use(ra).w(0)+si7,1<<(op-0x1f4));
 case 0x1f0:{V a=use(ra);d.sw(0,a.w(0)|a.w(1)|a.w(2)|a.w(3));return W(d);}
 case 0x240:B4((s32)A>(s32)B?~0u:0) case 0x241:B4(A^B) case 0x248:B8((s16)A>(s16)B?~0:0) case 0x249:B4(~(A^B)) case 0x250:B16((s8)A>(s8)B?~0:0)
 case 0x253:{V a=use(ra),b=use(rb);for(int i=0;i<4;i++){int s=0,t=0;for(int j=0;j<4;j++)s+=a.b[i*4+j],t+=b.b[i*4+j];d.sh(i*2,t);d.sh(i*2+1,s);}return W(d);}
 case 0x258:case 0x2d8:case 0x3d8:use(ra);use(rb);return true;
 case 0x2a5:F4(A?__builtin_clz(A):32) case 0x2a6:{V a=use(ra);for(int i=0;i<2;i++)d.sd(i,(s64)(s32)a.w(i*2+1));return W(d);} case 0x2ae:F4((s32)(s16)A) case 0x2b4:F16(__builtin_popcount(A)) case 0x2b6:F8((s16)(s8)A)
 case 0x2c0:B4(A>B?~0u:0) case 0x2c1:B4(A&~B) case 0x2c2:CF(A>B) case 0x2ca:CF(fabsf(A)>fabsf(B)) case 0x3c2:CF(A==B) case 0x3ca:CF(fabsf(A)==fabsf(B))
 case 0x2c4:BF(A+B) case 0x2c5:BF(A-B) case 0x2c6:BF(A*B) case 0x2c8:B8(A>B?~0:0) case 0x2c9:B4(A|~B) case 0x2d0:B16(A>B?~0:0)
 case 0x2cc:BD(A+B) case 0x2cd:BD(A-B) case 0x2ce:BD(A*B) case 0x35c:BD(fma(A,B,C)) case 0x35d:BD(fma(A,B,-C)) case 0x35e:BD(-fma(A,B,-C)) case 0x35f:BD(-fma(A,B,C))
 case 0x340:C4(A+B+(C&1)) case 0x341:C4(B+~A+(C&1)) case 0x342:C4(((u64)A+B+(C&1))>>32) case 0x343:C4(((u64)B+(u32)~A+(C&1))>>32) case 0x346:C4((s32)(s16)(A>>16)*(s16)(B>>16)+C) case 0x34e:C4((A>>16)*(B>>16)+C)
 case 0x398:return W(d);case 0x3ba:use(ra);return true;case 0x3b8:{V a=use(ra);for(int i=0;i<2;i++)d.sg(i,a.f(i*2));return W(d);} case 0x3b9:{V a=use(ra);for(int i=0;i<2;i++)d.sf(i*2,(float)a.g(i));return W(d);}
 case 0x3c0:B4(A==B?~0u:0) case 0x3c8:B8(A==B?~0:0) case 0x3d0:B16(A==B?~0:0) case 0x3c4:B4((s32)(s16)A*(s16)B) case 0x3c5:B4((A>>16)*(B&0xffff)<<16) case 0x3c6:B4((s32)(s16)(A>>16)*(s16)(B>>16)) case 0x3c7:B4((s32)((s32)(s16)A*(s16)B)>>16) case 0x3cc:B4((A&0xffff)*(B&0xffff)) case 0x3ce:B4((A>>16)*(B>>16))
 }
 char t[64];snprintf(t,64,"op %03x",op);why=t;return false;}
// which of the two pipes an instruction goes through, when its result is there, and how long it blocks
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
