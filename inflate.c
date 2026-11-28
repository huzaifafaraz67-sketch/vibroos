#include <stdint.h>
/* Small bounded RFC1951 raw-DEFLATE decoder. No external library. */
extern uint32_t payload_bytes,kernel_bytes;
static const uint8_t *src,*end;static uint8_t *dst,*start,*limit;
static uint32_t bits,nbits;static int bad;
static uint32_t get(int n){while(nbits<(uint32_t)n){if(src==end){bad=1;return 0;}bits|=(uint32_t)*src++<<nbits;nbits+=8;}uint32_t v=bits&((1u<<n)-1);bits>>=n;nbits-=n;return v;}
struct Tree{uint16_t count[16],symbol[288],fast[512];};
static int build(struct Tree *t,uint8_t *lens,int n){
 int off[16],next[16];for(int i=0;i<16;i++)t->count[i]=0;for(int i=0;i<512;i++)t->fast[i]=0;
 for(int i=0;i<n;i++){if(lens[i]>15)return 0;t->count[lens[i]]++;}int left=1;for(int i=1;i<16;i++){left=left*2-t->count[i];if(left<0)return 0;}
 off[1]=0;int code=0;next[1]=0;for(int i=1;i<15;i++){off[i+1]=off[i]+t->count[i];code=(code+t->count[i])<<1;next[i+1]=code;}
 for(int i=0;i<n;i++)if(lens[i]){int len=lens[i];t->symbol[off[len]++]=i;uint32_t c=next[len]++;if(len<=9){uint32_t rev=0;for(int j=0;j<len;j++){rev=(rev<<1)|(c&1);c>>=1;}uint16_t entry=(len<<9)|i;for(uint32_t j=rev;j<512;j+=1u<<len)t->fast[j]=entry;}}
 return 1;
}
static int decode(struct Tree *t){
 while(nbits<9&&src<end){bits|=(uint32_t)*src++<<nbits;nbits+=8;}
 uint16_t e=t->fast[bits&511];if(e&&(uint32_t)(e>>9)<=nbits){bits>>=e>>9;nbits-=e>>9;return e&511;}
 int code=0,first=0,index=0;for(int len=1;len<=15;len++){code|=get(1);int count=t->count[len];if(code-first<count)return t->symbol[index+code-first];index+=count;first=(first+count)<<1;code<<=1;}bad=1;return 0;
}
extern const uint32_t load_event_count;
struct LoadEvent{uint32_t end;const char *name;};extern const struct LoadEvent load_events[];
static uint32_t event_index,last_percent;static int row;
static void screen_char(int x,int y,char c,uint8_t color){((volatile uint16_t *)0xb8000)[y*80+x]=((uint16_t)color<<8)|(uint8_t)c;}
static void screen_text(int x,int y,const char *s,uint8_t color){while(*s&&x<80)screen_char(x++,y,*s++,color);}
static void serial_char(char c){__asm__ volatile("{outb %0,%1|out %1,%0}"::"a"((uint8_t)c),"Nd"((uint16_t)0x3f8));}
static void append_log(const char *s){char *log=(char *)0x70000;uint32_t n=0;while(n<4095&&log[n])n++;while(*s&&n<4080)log[n++]=*s++;const char *suffix=" [OK]\n";while(*suffix&&n<4095)log[n++]=*suffix++;log[n]=0;}
static void screen_line(const char *s){append_log(s);if(row>=23){volatile uint16_t *v=(volatile uint16_t *)0xb8000;for(int i=5*80;i<22*80;i++)v[i]=v[i+80];row=22;}for(int i=0;i<80;i++)screen_char(i,row,' ',7);screen_text(2,row,s,0x0b);screen_text(72,row,"[OK]",0x0a);for(const char *p=s;*p;p++)serial_char(*p);serial_char('\n');row++;}
static void progress(void){
 while(event_index<load_event_count&&(uint32_t)(dst-start)>=load_events[event_index].end){screen_line(load_events[event_index++].name);}
 uint32_t percent=(uint32_t)(dst-start)*100/kernel_bytes;if(percent!=last_percent){last_percent=percent;screen_text(2,24,"Restoring native files and artwork: ",0x0f);int x=37;screen_char(x,24,percent>=100?'1':' ',0x0f);screen_char(x+1,24,'0'+(percent/10)%10,0x0f);screen_char(x+2,24,'0'+percent%10,0x0f);screen_char(x+3,24,'%',0x0f);}
}
static const uint16_t length_base[29]={3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
static const uint8_t length_bits[29]={0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
static const uint16_t dist_base[30]={1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const uint8_t dist_bits[30]={0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
int inflate_kernel(void){
 src=(const uint8_t *)0x2000000;end=src+payload_bytes;dst=start=(uint8_t *)0x100000;limit=dst+kernel_bytes;bits=nbits=bad=0;
 struct Tree lit,dist,cl;uint8_t lens[320];int final=0;event_index=0;last_percent=101;row=5;
 *(char *)0x70000=0;append_log("boot.asm / BIOS boot sector");append_log("loader.asm / disk reader");append_log("inflate.c / fast decompressor");
 for(int i=0;i<80*25;i++)((volatile uint16_t *)0xb8000)[i]=0x0720;
 screen_text(2,0,"VIBRO x86 / Uncompressing kernel...",0x0f);
 screen_text(2,1,"Names below are linked components, not FAT filesystem reads.",7);
 screen_text(2,2,"boot.asm + loader.asm + inflate.c ready. api.h compiled in.",7);
 screen_text(2,3,"font.h unused; smooth font assets come from art.h.",7);
 progress();uint32_t next_progress=0;
 while(!final&&!bad){final=get(1);int type=get(2);
  if(type==0){get(nbits&7);uint32_t n=get(16),inv=get(16);if(bad||(n^inv)!=65535||limit-dst<(int)n)return 0;while(n--)*dst++=get(8);if(bad)return 0;progress();continue;}
  if(type==1){for(int i=0;i<288;i++)lens[i]=i<144?8:i<256?9:i<280?7:8;if(!build(&lit,lens,288))return 0;for(int i=0;i<32;i++)lens[i]=5;if(!build(&dist,lens,32))return 0;}
  else if(type==2){int nl=get(5)+257,nd=get(5)+1,nc=get(4)+4;if(nl>286||nd>30)return 0;
   static const uint8_t order[19]={16,17,18,0,8,7,9,6,10,5,11,4,10+2,3,13,2,14,1,15};
   for(int i=0;i<19;i++)lens[i]=0;for(int i=0;i<nc;i++)lens[order[i]]=get(3);if(!build(&cl,lens,19))return 0;
   int i=0;while(i<nl+nd&&!bad){int s=decode(&cl);if(s<16)lens[i++]=s;else{int n;uint8_t v=0;if(s==16){if(!i)return 0;v=lens[i-1];n=get(2)+3;}else if(s==17)n=get(3)+3;else if(s==18)n=get(7)+11;else return 0;if(i+n>nl+nd)return 0;while(n--)lens[i++]=v;}}
   if(!lens[256]||!build(&lit,lens,nl)||!build(&dist,lens+nl,nd))return 0;
  }else return 0;
  for(;;){if((uint32_t)(dst-start)>=next_progress){progress();next_progress=(uint32_t)(dst-start)+16384;}if(bad)return 0;int s=decode(&lit);if(s<256){if(dst==limit)return 0;*dst++=s;}else if(s==256)break;else{if(s<257||s>285)return 0;s-=257;uint32_t n=length_base[s]+get(length_bits[s]);int d=decode(&dist);if(d>29)return 0;uint32_t distance=dist_base[d]+get(dist_bits[d]);if(bad||distance>(uint32_t)(dst-start)||n>(uint32_t)(limit-dst))return 0;if(distance>=4)while(n>=4){*(uint32_t *)dst=*(const uint32_t *)(dst-distance);dst+=4;n-=4;}while(n--){*dst=dst[-(int)distance];dst++;}}}
 }
 progress();screen_line("native image restored; initializing RAM and hardware");return !bad&&dst==limit;
}
