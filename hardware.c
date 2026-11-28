#include <stdint.h>
#include <stddef.h>
extern void gui_init(void),gui_render(void),gui_update(uint32_t),gui_event(int,int,int,int),gui_text(uint32_t),gui_clock(int,int,int),gui_host_result(uint32_t,int,uint32_t);
extern uintptr_t gui_input_ptr(void),gui_framebuffer_ptr(void),gui_audio_ptr(void);
extern uint32_t gui_host_request(void),gui_audio_samples(void);
extern void irq_timer(void),fault_stop(void);
extern int gui_drag_active(void);
static inline void outb(uint16_t p,uint8_t v){__asm__ volatile("{outb %0,%1|out %1,%0}"::"a"(v),"Nd"(p));}
static inline uint8_t inb(uint16_t p){uint8_t v;__asm__ volatile("{inb %1,%0|in %0,%1}":"=a"(v):"Nd"(p));return v;}
static inline void outw(uint16_t p,uint16_t v){__asm__ volatile("{outw %0,%1|out %1,%0}"::"a"(v),"Nd"(p));}
static inline uint16_t inw(uint16_t p){uint16_t v;__asm__ volatile("{inw %1,%0|in %0,%1}":"=a"(v):"Nd"(p));return v;}
static inline void outl(uint16_t p,uint32_t v){__asm__ volatile("{outl %0,%1|out %1,%0}"::"a"(v),"Nd"(p));}
static inline uint32_t inl(uint16_t p){uint32_t v;__asm__ volatile("{inl %1,%0|in %0,%1}":"=a"(v):"Nd"(p));return v;}
volatile uint32_t hardware_ticks;
static uint32_t speaker_until;
struct Gate{uint16_t lo,cs;uint8_t zero,flags;uint16_t hi;}__attribute__((packed));
static struct Gate idt[256];
static void gate(int i,void(*fn)(void)){uintptr_t a=(uintptr_t)fn;idt[i]=(struct Gate){a,8,0,0x8e,a>>16};}
static void timer_init(void){
 for(int i=0;i<256;i++)gate(i,fault_stop);gate(32,irq_timer);
 struct{uint16_t size;uint32_t ptr;}__attribute__((packed)) reg={sizeof(idt)-1,(uint32_t)idt};
 __asm__ volatile("lidt %0"::"m"(reg));
 outb(0x20,0x11);outb(0xa0,0x11);outb(0x21,32);outb(0xa1,40);outb(0x21,4);outb(0xa1,2);outb(0x21,1);outb(0xa1,1);outb(0x21,0xfe);outb(0xa1,0xff);
 uint16_t divisor=1193182/50;outb(0x43,0x36);outb(0x40,divisor);outb(0x40,divisor>>8);
}
static int wait_write(void){for(int i=0;i<100000;i++)if(!(inb(0x64)&2))return 1;return 0;}
static int wait_read(void){for(int i=0;i<100000;i++)if(inb(0x64)&1)return 1;return 0;}
static void command(uint8_t v){if(wait_write())outb(0x64,v);}
static void data(uint8_t v){if(wait_write())outb(0x60,v);}
static void mouse_command(uint8_t v){command(0xd4);data(v);if(wait_read())inb(0x60);}
static void input_init(void){
 command(0xad);command(0xa7);for(int i=0;i<128&&(inb(0x64)&1);i++)inb(0x60);
 command(0x20);uint8_t cfg=wait_read()?inb(0x60):0;cfg=(cfg|0x40)&~0x33;command(0x60);data(cfg);
 command(0xae);command(0xa8);data(0xf4);if(wait_read())inb(0x60);mouse_command(0xf6);mouse_command(0xf4);
}
static uint32_t pci_lfb(void){
 for(uint32_t bus=0;bus<2;bus++)for(uint32_t slot=0;slot<32;slot++){
  uint32_t addr=0x80000000|(bus<<16)|(slot<<11);outl(0xcf8,addr);uint32_t id=inl(0xcfc);
  if((id&0xffff)==0x1234&&(id>>16)==0x1111){outl(0xcf8,addr|0x10);uint32_t bar=inl(0xcfc)&~15u;outl(0xcf8,addr|4);uint32_t cmd=inl(0xcfc);outl(0xcfc,cmd|2);return bar;}
 }return 0xe0000000;
}
static void dispi(uint16_t i,uint16_t v){outw(0x1ce,i);outw(0x1cf,v);}
static volatile uint32_t *lfb;
static void video_init(void){lfb=(volatile uint32_t *)(uintptr_t)pci_lfb();dispi(4,0);dispi(1,1100);dispi(2,720);dispi(3,32);dispi(6,1100);dispi(8,0);dispi(9,0);dispi(4,0x41);}
static uint32_t screen_cache[1100*720];
static int cursor_x=-50,cursor_y=-50;
static void cursor_restore(void){for(int yy=0;yy<24;yy++)for(int xx=0;xx<18;xx++){int x=cursor_x+xx,y=cursor_y+yy;if(x>=0&&x<1100&&y>=0&&y<720)lfb[y*1100+x]=screen_cache[y*1100+x];}}
static void cursor_draw(int x,int y){cursor_x=x;cursor_y=y;for(int yy=0;yy<22;yy++)for(int xx=0;xx<16;xx++){
 int inside=(yy<17&&xx<=yy*3/5)||(yy>=12&&yy<22&&xx>=5&&xx<=8);if(!inside||x+xx>=1100||y+yy>=720)continue;
 int edge=xx==0||xx==yy*3/5||yy==0||(yy>=17&&(xx==5||xx==8||yy==21));lfb[(y+yy)*1100+x+xx]=edge?0x0099dbf9:0x001fa9ff;
}}
static void present(void){const uint32_t *p=(const uint32_t *)gui_framebuffer_ptr();cursor_restore();for(uint32_t i=0;i<1100*720;i++){uint32_t c=p[i];c=(c&0xff00ff00)|((c&255)<<16)|((c>>16)&255);if(c!=screen_cache[i]){screen_cache[i]=c;lfb[i]=c;}}}
static const char normal[128]={
 [2]='1',[3]='2',[4]='3',[5]='4',[6]='5',[7]='6',[8]='7',[9]='8',[10]='9',[11]='0',[12]='-',[13]='=',
 [16]='q',[17]='w',[18]='e',[19]='r',[20]='t',[21]='y',[22]='u',[23]='i',[24]='o',[25]='p',[26]='[',[27]=']',
 [30]='a',[31]='s',[32]='d',[33]='f',[34]='g',[35]='h',[36]='j',[37]='k',[38]='l',[39]=';',[40]='\'',[41]='`',[43]='\\',
 [44]='z',[45]='x',[46]='c',[47]='v',[48]='b',[49]='n',[50]='m',[51]=',',[52]='.',[53]='/',[57]=' ',
 [71]='7',[72]='8',[73]='9',[75]='4',[76]='5',[77]='6',[79]='1',[80]='2',[81]='3',[82]='0',[83]='.',[55]='*',[74]='-',[78]='+'};
static const char shifted[128]={ [2]='!',[3]='@',[4]='#',[5]='$',[6]='%',[7]='^',[8]='&',[9]='*',[10]='(',[11]=')',[12]='_',[13]='+',[26]='{',[27]='}',[39]=':',[40]='"',[41]='~',[43]='|',[51]='<',[52]='>',[53]='?'};
static int shift,ctrl,extended,caps,mx=550,my=360,buttons;
static uint32_t last_click;
static uint8_t packet[3];static int packet_n;
static void keyboard(uint8_t raw){
 if(raw==0xe0){extended=1;return;}if(raw==0xfa||raw==0xfe)return;
 int released=raw&128,code=raw&127,ext=extended;extended=0;
 if(code==42||code==54){shift=released?0:1;return;}if(code==29){ctrl=released?0:1;return;}if(released)return;
 if(code==58){caps=!caps;return;}
 int key=0;if(code==1)key=9;else if(code==28)key=1;else if(code==14)key=2;
 else if(ctrl&&code==31)key=10;else if(ctrl&&code==37)key=11;
 else if(ext&&code==83)key=3;else if(ext&&code==75)key=4;else if(ext&&code==77)key=5;else if(ext&&code==71)key=6;else if(ext&&code==79)key=7;
 else if(ext&&code==72)key=12;else if(ext&&code==80)key=13;
 if(key){gui_event(5,key,0,0);return;}
 if(ext||ctrl)return;char c=normal[code];if(shift&&shifted[code])c=shifted[code];else if(c>='a'&&c<='z'&&(shift^caps))c-=32;
 if(c){*(char *)gui_input_ptr()=c;gui_text(1);}
}
static void mouse_byte(uint8_t b){
 if(!packet_n&&!(b&8))return;packet[packet_n++]=b;if(packet_n<3)return;packet_n=0;
 if(!(packet[0]&0xc0)){
  int dx=packet[1]-((packet[0]&0x10)?256:0),dy=packet[2]-((packet[0]&0x20)?256:0);mx+=dx;my-=dy;
  if(mx<0)mx=0;if(mx>1099)mx=1099;if(my<0)my=0;if(my>719)my=719;
  gui_event(1,mx,my,0);
 }
 int now=packet[0]&7;if((now&1)&&!(buttons&1)){int dbl=hardware_ticks-last_click<15;gui_event(2,mx,my,dbl);last_click=hardware_ticks;}
 if(!(now&1)&&(buttons&1))gui_event(3,mx,my,0);
 if((now&2)&&!(buttons&2))gui_event(6,-1,0,0);if((now&4)&&!(buttons&4))gui_event(6,1,0,0);buttons=now;
}
static uint8_t cmos(uint8_t r){outb(0x70,r);return inb(0x71);}
static int bcd(uint8_t b){return (b>>4)*10+(b&15);}
static void clock_update(void){if(cmos(0x0a)&128)return;uint8_t mode=cmos(0x0b),h=cmos(4),m=cmos(2),s=cmos(0);int pm=h&128;h&=127;if(!(mode&4)){h=bcd(h);m=bcd(m);s=bcd(s);}if(!(mode&2))h=(h%12)+(pm?12:0);gui_clock(h,m,s);}
static void host_action(void){uint32_t r=gui_host_request();if(!r)return;
 if(r==5){const int16_t *a=(const int16_t *)gui_audio_ptr();uint32_t n=gui_audio_samples(),crossings=0;for(uint32_t i=1;i<n;i++)if(a[i-1]<0&&a[i]>=0)crossings++;uint32_t hz=n?crossings*22050/n:440;if(hz<50)hz=262;uint16_t d=1193182/hz;outb(0x43,0xb6);outb(0x42,d);outb(0x42,d>>8);outb(0x61,inb(0x61)|3);speaker_until=hardware_ticks+12;gui_host_result(5,0,0);
 }else gui_host_result(r,-1,0);
}
static void boot_status(const char *s){char *log=(char *)0x70000;uint32_t n=0;while(n<4095&&log[n])n++;while(*s&&n<4080)log[n++]=*s++;const char *suffix=" [OK]\n";while(*suffix&&n<4095)log[n++]=*suffix++;log[n]=0;}
void native_main(void){
 outb(0x3f8+3,0x80);outb(0x3f8,1);outb(0x3f8+1,0);outb(0x3f8+3,3);outb(0x3f8+2,0xc7);outb(0x3f8+4,0x0b);
 boot_status("RAM zeroed and x87 floating point ready");timer_init();boot_status("PIC + PIT interrupt timer");input_init();boot_status("PS/2 keyboard and mouse");video_init();boot_status("SVGA 1100x720 framebuffer");gui_init();boot_status("RAM filesystem and eleven desktop apps initialized");clock_update();present();cursor_draw(mx,my);boot_status("Desktop ready; Terminal bootlog keeps this complete list");
 const char *msg="VIBRO_NATIVE_READY\n";for(;*msg;msg++)outb(0x3f8,*msg);
 uint32_t previous=hardware_ticks,rendered=previous;int last_mx=mx,last_my=my;__asm__ volatile("sti");
 for(;;){__asm__ volatile("hlt");uint32_t now=hardware_ticks;int dirty=0;
  for(int i=0;i<128;i++){uint8_t status=inb(0x64);if(!(status&1))break;uint8_t b=inb(0x60);if(status&0x20){int prior_buttons=buttons;mouse_byte(b);if(buttons!=prior_buttons||gui_drag_active())dirty=1;}else{keyboard(b);dirty=1;}}
  uint32_t dt=(now-previous)*20;previous=now;gui_update(dt);host_action();
  if(speaker_until&&now>=speaker_until){outb(0x61,inb(0x61)&~3);speaker_until=0;}
  if(now%50==0)clock_update();
  if(dirty||now-rendered>=25){gui_render();present();cursor_draw(mx,my);rendered=now;}else if(mx!=last_mx||my!=last_my){cursor_restore();cursor_draw(mx,my);}last_mx=mx;last_my=my;
 }
}
/* GCC emits these helpers for 64-bit counters on 32-bit x86. */
uint64_t __udivmoddi4(uint64_t n,uint64_t d,uint64_t *rem){uint64_t q=0,r=0;for(int i=63;i>=0;i--){uint64_t hi=r>>63;r=(r<<1)|((n>>i)&1);if(hi||r>=d){r-=d;q|=(uint64_t)1<<i;}}if(rem)*rem=r;return q;}
uint64_t __udivdi3(uint64_t n,uint64_t d){return __udivmoddi4(n,d,0);}
uint64_t __umoddi3(uint64_t n,uint64_t d){uint64_t r;__udivmoddi4(n,d,&r);return r;}
