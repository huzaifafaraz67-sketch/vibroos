#include "api.h"
#include "art.h"

/* The entire desktop is CPU rasterized inside the native kernel. No DOM, CSS, JS,
 * GPU API, imported font, imported draw call, or host-side app logic.
 * The native hardware adapter supplies SVGA, PS/2 and PC speaker access.
 */
#define WIDTH 1100
#define HEIGHT 720
#define APPS 11
#define FILE_LIMIT 16000
#define TEXT 0xfff8efe5
#define MUTED 0xffd2b49f
#define CYAN 0xfff8d638
#define PANEL 0xdc281609
#define BACK 0xf0221307
#define APP_FILES 0
#define APP_TERM 1
#define APP_NOTES 2
#define APP_CALC 3
#define APP_MUSIC 4
#define APP_WP 5
#define APP_ABOUT 6
#define APP_EDITOR 7
#define APP_MONITOR 8
#define APP_EVENTS 9
#define APP_GUIDE 10

typedef struct {int x,y,w,h;} Rect;
typedef struct {
    int open,minimized,maximized,x,y,w,h,z,scroll;
    uint32_t task,cap_files,cap_calc,reply_files,reply_calc;
} Window;
typedef struct {
    uint32_t action;
    char path[240];
    char to[240];
    uint32_t size;
    char data[FILE_LIMIT];
} Request;
static uint32_t pixels[WIDTH * HEIGHT];
static uint32_t wallpaper_pixels[WIDTH * HEIGHT];
static Window windows[APPS];
static const char *titles[APPS]={"Files","Terminal","Notes","Calculator","Audio Synth","Wallpapers","About Vibro","Text Editor","System Monitor","Kernel Events","Guide"};
static const char *tags[APPS]={"FM",">_","NT","+-","~","WP","V","ED","SYS","LOG","?"};
static uint32_t root,files_task,calc_task;
static int active=-1,next_z=10,wallpaper=0,start_open,locked,search_open;
static int mouse_x,mouse_y,dragging=-1,resizing=-1,drag_dx,drag_dy;
static int hours=12,minutes=0,seconds=0;
static uint64_t elapsed_ms;
static uint64_t cpu_counter;
static Rect clip={0,0,WIDTH,HEIGHT};
static char io[65536],status[180],cwd[240]="/home";
static char editor[FILE_LIMIT+1],notes[FILE_LIMIT+1],edit_path[240]="/home/notes.txt";
static int editor_cursor,notes_cursor,editor_dirty,notes_dirty;
static uint32_t editor_generation,editor_sent_generation,notes_generation,notes_sent_generation;
static uint64_t notes_due;
static char terminal_input[1024],terminal_log[12000]="Vibro x86 shell\nType help. All commands execute inside the native kernel.\n";
static int terminal_length,history_cursor;
static char history[16][1024];
static int history_count;
static char calculation[1024],calc_display[180]="0";
static int selected=-1,modal_action;
static char modal_input[240],modal_title[80];
static uint32_t host_request;
static uint32_t export_size;
static char export_name[240],export_data[FILE_LIMIT];
static int16_t audio[6000];
static uint32_t audio_length;
static int held_blocks[16],held_count;
static uint32_t service_sequence;
static int service_result;
static char result_data[FILE_LIMIT+1];
static int pending_action,pending_app;
static char search[80];
static uint64_t toast_until;

static int min(int a,int b){return a<b?a:b;}
static int max(int a,int b){return a>b?a:b;}
static uint32_t len(const char *s){uint32_t n=0;while(s[n])n++;return n;}
static void memcopy(void *dst,const void *src,uint32_t n){uint8_t *d=dst;const uint8_t *s=src;for(uint32_t i=0;i<n;i++)d[i]=s[i];}
static void clear(void *dst,uint32_t n){uint8_t *d=dst;for(uint32_t i=0;i<n;i++)d[i]=0;}
static void strcopy(char *dst,const char *src,uint32_t capacity){uint32_t n=len(src);if(n>=capacity)n=capacity-1;memcopy(dst,src,n);dst[n]=0;}
static int ui_equal(const char *a,const char *b){while(*a&&*b){if(*a++!=*b++)return 0;}return *a==*b;}
static void append(char *dst,const char *src,uint32_t capacity){uint32_t n=len(dst);if(n<capacity)strcopy(dst+n,src,capacity-n);}
static void uint_text(char *dst,uint32_t v){char t[16];int n=0;do{t[n++]=(char)('0'+v%10);v/=10;}while(v);for(int i=0;i<n;i++)dst[i]=t[n-i-1];dst[n]=0;}
static void add_number(char *dst,uint32_t value,uint32_t capacity){char number[16];uint_text(number,value);append(dst,number,capacity);}
static void double_text(char *dst,double value){
    dst[0]=0;
    if(value<0){append(dst,"-",180);value=-value;}
    int exponent=0,scientific=value>1000000000||(value>0&&value<0.000001);
    if(scientific){while(value>=10){value/=10;exponent++;}while(value>0&&value<1){value*=10;exponent--;}}
    uint32_t integer=(uint32_t)value;
    uint32_t fraction=(uint32_t)((value-integer)*1000000+0.5);
    if(fraction>=1000000){integer++;fraction=0;}
    add_number(dst,integer,180);
    if(fraction){append(dst,".",180);char digits[7];for(int i=5;i>=0;i--){digits[i]=(char)('0'+fraction%10);fraction/=10;}digits[6]=0;int n=6;while(n>0&&digits[n-1]=='0')digits[--n]=0;append(dst,digits,180);}
    if(scientific){append(dst,"e",180);if(exponent<0){append(dst,"-",180);exponent=-exponent;}else append(dst,"+",180);add_number(dst,exponent,180);}
}
static char uppercase(char c){return c>='a'&&c<='z'?c-32:c;}
static int matches(const char *haystack,const char *needle){
    if(!needle[0])return 1;
    for(uint32_t i=0;haystack[i];i++){uint32_t j=0;while(needle[j]&&haystack[i+j]&&uppercase(needle[j])==uppercase(haystack[i+j]))j++;if(!needle[j])return 1;}return 0;
}
static int search_result(int row){int found=0;for(int i=0;i<APPS;i++)if(matches(titles[i],search)||matches(tags[i],search)){if(found++==row)return i;}return -1;}
static int contains(int x,int y,int w,int h){return mouse_x>=x&&mouse_x<x+w&&mouse_y>=y&&mouse_y<y+h;}
static void notify(const char *message){strcopy(status,message,sizeof(status));toast_until=elapsed_ms+4000;}
static const char *error_text(int code){
    switch(code){case -1:return "Invalid handle";case -2:return "Capability denied";case -3:return "Kernel resource full";case -5:return "Service busy";case -6:return "Service suspended";case -10:return "File / parent not found";case -11:return "Name already exists";case -12:return "Invalid path";case -13:return "Disk full";case -14:return "Parent is not a folder";case -15:return "Folder is not empty";case -16:return "Path is a directory";case -17:return "File too large";default:return "Operation failed";}
}
static void path_set(const char *p){strcopy((char *)(uintptr_t)vfs_path_ptr(),p,240);}
static void parent_path(char *p){int n=(int)len(p);while(n>1&&p[n-1]!='/')n--;if(n<=1)p[1]=0;else p[n-1]=0;}
static void child_path(char *dst,const char *name){strcopy(dst,cwd,240);if(!ui_equal(dst,"/"))append(dst,"/",240);append(dst,name,240);}
static const char *basename(const char *p){const char *s=p;while(*p){if(*p=='/')s=p+1;p++;}return s;}
static int direct_child(const char *p){char parent[240];strcopy(parent,p,240);parent_path(parent);return !ui_equal(p,"/")&&ui_equal(parent,cwd);}

/* CPU software renderer, using packed little-endian RGBA. */
static uint32_t blend(uint32_t dst,uint32_t color){
    uint32_t a=color>>24;if(a==255)return color;if(!a)return dst;
    uint32_t r=((color&255)*a+(dst&255)*(255-a))/255;
    uint32_t g=(((color>>8)&255)*a+((dst>>8)&255)*(255-a))/255;
    uint32_t b=(((color>>16)&255)*a+((dst>>16)&255)*(255-a))/255;
    return 0xff000000|(b<<16)|(g<<8)|r;
}
static void pixel(int x,int y,uint32_t c){if(x<clip.x||y<clip.y||x>=clip.x+clip.w||y>=clip.y+clip.h||x<0||y<0||x>=WIDTH||y>=HEIGHT)return;uint32_t *p=&pixels[y*WIDTH+x];*p=blend(*p,c);}
static void rectangle(int x,int y,int w,int h,uint32_t c){int left=max(x,max(0,clip.x)),right=min(x+w,min(WIDTH,clip.x+clip.w));int top=max(y,max(0,clip.y)),bottom=min(y+h,min(HEIGHT,clip.y+clip.h));for(int yy=top;yy<bottom;yy++)for(int xx=left;xx<right;xx++)pixel(xx,yy,c);}
static void rounded(int x,int y,int w,int h,int radius,uint32_t color){
    for(int yy=0;yy<h;yy++)for(int xx=0;xx<w;xx++){
        int dx=xx<radius?radius-xx:(xx>=w-radius?xx-(w-radius-1):0);
        int dy=yy<radius?radius-yy:(yy>=h-radius?yy-(h-radius-1):0);
        if(dx*dx+dy*dy<=radius*radius)pixel(x+xx,y+yy,color);
    }
}
static void line(int x,int y,int x2,int y2,uint32_t color){int dx=x2-x,dy=y2-y,steps=max(dx<0?-dx:dx,dy<0?-dy:dy);if(!steps){pixel(x,y,color);return;}for(int i=0;i<=steps;i++)pixel(x+dx*i/steps,y+dy*i/steps,color);}
static void character(int x,int y,unsigned char ch,int scale,uint32_t color){
    if(ch<32||ch>126)ch='?';if(scale<1||scale>5)scale=1;
    int w=scale*6,h=scale*10;
    const unsigned char *mask=smooth_fonts[scale-1]+(ch-32)*w*h;
    for(int yy=0;yy<h;yy++)for(int xx=0;xx<w;xx++){
        uint32_t a=mask[yy*w+xx];if(a)pixel(x+xx,y+yy,(color&0xffffff)|((((color>>24)*a)/255)<<24));
    }
}
static void text(int x,int y,const char *s,int scale,uint32_t color){int ox=x;while(*s){unsigned char ch=(unsigned char)*s++;if(ch=='\n'){y+=scale*10;x=ox;continue;}character(x,y,ch,scale,color);x+=scale*6;}}
static void paragraph(int x,int y,int w,int h,const char *s,int scale,uint32_t color,int skip){
    Rect old=clip;clip=(Rect){x,y,w,h};int column=0,row=0,cols=max(1,w/(scale*6));
    for(uint32_t i=0;s[i];i++){
        if(s[i]=='\n'){row++;column=0;continue;}
        if(column>=cols){row++;column=0;}
        if(row>=skip&&row<skip+h/(scale*10))character(x+column*scale*6,y+(row-skip)*scale*10,(unsigned char)s[i],scale,color);
        column++;
    }
    clip=old;
}
static void button(int x,int y,int w,const char *label,int selected_button){rounded(x,y,w,27,7,selected_button?0xff6c4a21:contains(x,y,w,27)?0xff493322:0xc9322011);text(x+9,y+9,label,1,TEXT);}
static void outline(int x,int y,int w,int h,uint32_t c){rectangle(x,y,w,1,c);rectangle(x,y+h-1,w,1,c);rectangle(x,y,1,h,c);rectangle(x+w-1,y,1,h,c);}
static void wallpaper_build(void){
    const unsigned char *data=old_shells[wallpaper];uint32_t position=0,offset=0;
    while(position<WIDTH*HEIGHT){uint32_t n=data[offset++];uint32_t r=data[offset++],g=data[offset++],b=data[offset++];uint32_t color=0xff000000|(b<<16)|(g<<8)|r;while(n--&&position<WIDTH*HEIGHT)wallpaper_pixels[position++]=color;}
}
static uint32_t blurred_pixel(int x,int y){
    x=max(0,min(WIDTH-1,x));y=max(0,min(HEIGHT-1,y));uint32_t offset=((y/4)*275+x/4)*3;
    const unsigned char *p=glass_blurs[wallpaper]+offset;return 0xff000000|((uint32_t)p[2]<<16)|((uint32_t)p[1]<<8)|p[0];
}
static void glass_panel(int x,int y,int w,int h,int radius){
    for(int yy=0;yy<h;yy++)for(int xx=0;xx<w;xx++){
        int dx=xx<radius?radius-xx:(xx>=w-radius?xx-(w-radius-1):0);
        int dy=yy<radius?radius-yy:(yy>=h-radius?yy-(h-radius-1):0);
        if(dx*dx+dy*dy<=radius*radius){uint32_t blurred=blurred_pixel(x+xx,y+yy);pixel(x+xx,y+yy,blend(blurred,0xdc1b0f06));}
    }
}
static void blue_cursor(void){
    int x=mouse_x,y=mouse_y;
    for(int yy=0;yy<22;yy++)for(int xx=0;xx<16;xx++){
        int inside=(yy<17&&xx<=yy*3/5)||(yy>=12&&yy<22&&xx>=5&&xx<=8);
        if(inside){int edge=xx==0||xx==yy*3/5||yy==0||(yy>=17&&(xx==5||xx==8||yy==21));pixel(x+xx+1,y+yy+1,0x80000000);pixel(x+xx,y+yy,edge?0xfff9db99:0xffffa91f);}
    }
}
static void icon(int id,int x,int y){
    static const uint32_t color[APPS]={0xffc58033,0xffc1c94f,0xff438ec2,0xff487bdd,0xffc34ca9,0xffdc7a9f,0xffc88235,0xff7aaf37,0xffb09042,0xffb5bf4b,0xffb38287};
    rounded(x,y,44,44,12,color[id]);
    if(id==APP_FILES){outline(x+10,y+16,25,17,TEXT);rectangle(x+10,y+11,11,5,TEXT);}
    else if(id==APP_TERM){line(x+10,y+14,x+18,y+21,TEXT);line(x+18,y+21,x+10,y+28,TEXT);line(x+22,y+29,x+34,y+29,TEXT);}
    else if(id==APP_NOTES||id==APP_EDITOR){outline(x+12,y+8,21,29,TEXT);line(x+17,y+17,x+28,y+17,TEXT);line(x+17,y+23,x+28,y+23,TEXT);line(x+17,y+29,x+25,y+29,TEXT);}
    else if(id==APP_CALC){outline(x+11,y+7,22,30,TEXT);outline(x+15,y+11,14,6,TEXT);for(int row=0;row<2;row++)for(int col=0;col<3;col++)rectangle(x+15+col*5,y+23+row*6,2,2,TEXT);}
    else if(id==APP_WP){outline(x+8,y+10,28,25,TEXT);line(x+9,y+32,x+21,y+20,TEXT);line(x+21,y+20,x+35,y+31,TEXT);rectangle(x+27,y+15,3,3,TEXT);}
    else if(id==APP_MUSIC){for(int i=0;i<7;i++)rectangle(x+8+i*4,y+15+(i%3)*3,2,20-(i%3)*6,TEXT);}
    else if(id==APP_MONITOR){outline(x+8,y+9,28,22,TEXT);line(x+14,y+26,x+18,y+17,TEXT);line(x+18,y+17,x+23,y+26,TEXT);line(x+23,y+26,x+30,y+14,TEXT);rectangle(x+15,y+34,14,2,TEXT);}
    else {int scale=len(tags[id])>2?1:2;text(x+(44-(int)len(tags[id])*6*scale)/2,y+16,tags[id],scale,TEXT);}
}

static void load_editor(const char *path){path_set(path);int n=vfs_read();if(n<0){notify(error_text(n));return;}memcopy(editor,(void *)(uintptr_t)vfs_data_ptr(),n);editor[n]=0;editor_cursor=n;editor_dirty=0;strcopy(edit_path,path,240);}
static void load_notes(void){path_set("/home/notes.txt");int n=vfs_read();if(n>=0){memcopy(notes,(void *)(uintptr_t)vfs_data_ptr(),n);notes[n]=0;notes_cursor=n;}}
static void log_append(const char *s){uint32_t total=len(terminal_log),extra=len(s);if(total+extra>=sizeof(terminal_log)){uint32_t remove=total/2;for(uint32_t i=0;i<=total-remove;i++)terminal_log[i]=terminal_log[i+remove];}append(terminal_log,s,sizeof(terminal_log));}
static void open_app(int id){
    if(id<0||id>=APPS)return;
    Window *w=&windows[id];
    if(!w->open){
        w->task=task_create(root,10+id,3);
        if((int)w->task<0){notify("Task table full");return;}
        w->cap_files=capability_grant(root,w->task,files_task,1);w->cap_calc=capability_grant(root,w->task,calc_task,1);
        w->reply_files=capability_grant(root,files_task,w->task,1);w->reply_calc=capability_grant(root,calc_task,w->task,1);
        w->open=1;w->w=680;w->h=475;w->x=320+(id%3)*18;w->y=95+(id%4)*16;w->scroll=0;
        if(id==APP_NOTES)load_notes();if(id==APP_EDITOR)load_editor(edit_path);
    }
    w->minimized=0;w->z=++next_z;active=id;start_open=0;search_open=0;
}
static void request_file(int app,uint32_t action,const char *path,const char *to,const char *data);
static void close_app(int id){
    if(editor_dirty&&id==APP_EDITOR){notify("Save editor changes first (Ctrl+S), or use DISCARD");return;}
    Window *w=&windows[id];if(!w->open)return;
    if(pending_action&&pending_app==id){notify("Wait for the service reply before closing");return;}
    if(id==APP_NOTES&&notes_dirty){request_file(APP_NOTES,1,"/home/notes.txt",0,notes);notify("Saving notes; close again after the reply");return;}
    task_destroy(root,w->task);clear(w,sizeof(Window));if(id==APP_MONITOR)held_count=0;
    active=-1;int z=-1;for(int i=0;i<APPS;i++)if(windows[i].open&&!windows[i].minimized&&windows[i].z>z){active=i;z=windows[i].z;}
}
static void request_file(int app,uint32_t action,const char *path,const char *to,const char *data){
    if(pending_action){notify("Wait for the pending service request");return;}
    Request request;clear(&request,sizeof(request));request.action=action;if(path)strcopy(request.path,path,240);if(to)strcopy(request.to,to,240);if(data){request.size=len(data);if(request.size>FILE_LIMIT){notify("Maximum file size is 16000 bytes");return;}memcopy(request.data,data,request.size);}
    memcopy((void *)(uintptr_t)buffer_ptr(),&request,sizeof(request));Window *w=&windows[app];
    int result=ipc_send(w->task,w->cap_files,1,++service_sequence,sizeof(request));
    if(result<0){notify(error_text(result));return;}pending_action=action;pending_app=app;
    if(app==APP_EDITOR&&action==1)editor_sent_generation=editor_generation;
    if(app==APP_NOTES&&action==1)notes_sent_generation=notes_generation;
}
static void calculate_request(const char *expression,int app){
    if(pending_action){notify("A service request is already pending");return;}
    uint32_t n=len(expression);if(n>=1024){notify("Expression too long");return;}
    memcopy((void *)(uintptr_t)buffer_ptr(),expression,n+1);Window *w=&windows[app];int result=ipc_send(w->task,w->cap_calc,2,++service_sequence,n+1);
    if(result<0){notify(error_text(result));return;}pending_action=20;pending_app=app;
}
static void service_reply(int slot,int result,const char *data){
    uint32_t target=message_info(slot,1),source=message_info(slot,0),token=message_info(slot,3);int app=-1;
    for(int i=0;i<APPS;i++)if(windows[i].open&&windows[i].task==source)app=i;
    ipc_complete(root,slot);if(app<0)return;
    char *buffer=(char *)(uintptr_t)buffer_ptr();memcopy(buffer,&result,4);uint32_t n=data?len(data):0;if(n>FILE_LIMIT)n=FILE_LIMIT;memcopy(buffer+4,data?data:"",n);buffer[4+n]=0;
    uint32_t cap=target==files_task?windows[app].reply_files:windows[app].reply_calc;
    int sent=ipc_send(target,cap,3,token,n+5);if(sent<0){pending_action=0;notify(error_text(sent));}
}
static void process_services(void){
    for(int count=0;count<8;count++){
        int task=scheduler_next(root);if(task<=0)break;int slot=ipc_receive(task);if(slot<0)break;
        int op=message_info(slot,2),size=message_info(slot,4);char *bytes=(char *)(uintptr_t)message_info(slot,5);
        if(op==1&&task==(int)files_task){
            if(size!=(int)sizeof(Request)){service_reply(slot,-12,"");continue;}
            Request *r=(Request *)(void *)bytes;r->path[239]=0;r->to[239]=0;
            if(r->size>FILE_LIMIT){service_reply(slot,-17,"");continue;}
            path_set(r->path);strcopy((char *)(uintptr_t)vfs_destination_ptr(),r->to,240);int result=-12;result_data[0]=0;
            if(r->action==1){memcopy((void *)(uintptr_t)vfs_data_ptr(),r->data,r->size);result=vfs_write(r->size);}
            else if(r->action==2)result=vfs_create(1);
            else if(r->action==3)result=vfs_remove();
            else if(r->action==4)result=vfs_rename();
            else if(r->action==5){result=vfs_read();if(result>=0){memcopy(result_data,(void *)(uintptr_t)vfs_data_ptr(),result);result_data[result]=0;}}
            service_reply(slot,result,result_data);
        }else if(op==2&&task==(int)calc_task){
            if(size<1||size>1024){service_reply(slot,-12,"");continue;}
            memcopy((void *)(uintptr_t)calc_input_ptr(),bytes,size);((char *)(uintptr_t)calc_input_ptr())[size-1]=0;int error=calc_evaluate();
            if(error){const char *message=error==2?"Division by zero":error==3?"Nesting too deep":error==4?"Number out of range":"Invalid expression";service_reply(slot,-100-error,message);}
            else{double_text(result_data,calc_result());service_reply(slot,0,result_data);}
        }else if(op==3){
            if(size<5){ipc_complete(root,slot);continue;}
            memcopy(&service_result,bytes,4);strcopy(result_data,bytes+4,FILE_LIMIT+1);ipc_complete(root,slot);
            int action=pending_action,app=pending_app;pending_action=0;
            if(service_result<0){notify(action==20?result_data:error_text(service_result));if(app==APP_TERM){log_append("Error: ");log_append(action==20?result_data:error_text(service_result));log_append("\n");}}
            else if(action==20){strcopy(calc_display,result_data,180);if(app==APP_TERM){log_append(result_data);log_append("\n");}}
            else if(action==5){if(app==APP_TERM){log_append(result_data);log_append("\n");}}
            else{notify("Saved / operation completed inside the native kernel");if(app==APP_EDITOR&&editor_sent_generation==editor_generation)editor_dirty=0;
                if(app==APP_NOTES&&notes_sent_generation==notes_generation)notes_dirty=0;if(app==APP_TERM)log_append("Done\n");}
        }else ipc_complete(root,slot);
    }
}

static void modal(int action,const char *title,const char *initial){modal_action=action;strcopy(modal_title,title,80);strcopy(modal_input,initial?initial:"",240);}
static void export_selected(void){if(selected<0)return;int n=vfs_node_info(selected,1);if(n<0||vfs_node_info(selected,0))return;export_size=n;memcopy(export_data,(void *)(uintptr_t)vfs_node_info(selected,4),n);strcopy(export_name,basename((char *)(uintptr_t)vfs_node_info(selected,3)),240);host_request=2;}
static void modal_commit(void){
    char target[240],source[240];int action=modal_action;modal_action=0;
    if(action==6){if(selected>=0){strcopy(source,(char *)(uintptr_t)vfs_node_info(selected,3),240);request_file(APP_FILES,3,source,0,0);}return;}
    if(!modal_input[0])return;
    if(action==4){strcopy(target,modal_input,240);load_editor(target);return;}
    if(action==5){strcopy(edit_path,modal_input,240);request_file(APP_EDITOR,1,edit_path,0,editor);return;}
    for(uint32_t i=0;modal_input[i];i++)if(modal_input[i]=='/'||modal_input[i]=='\\'){notify("Enter a name without slashes");return;}
    child_path(target,modal_input);
    if(action==1){path_set(target);if(vfs_lookup()>=0){notify("File already exists");return;}request_file(APP_FILES,1,target,0,"");}
    else if(action==2)request_file(APP_FILES,2,target,0,0);
    else if(action==3&&selected>=0){strcopy(source,(char *)(uintptr_t)vfs_node_info(selected,3),240);request_file(APP_FILES,4,source,target,0);}
}

static void edit_insert(char *dst,int *cursor,uint32_t capacity,const char *bytes,uint32_t size){
    uint32_t n=len(dst);if(n+size>=capacity){notify("Text limit reached");return;}int at=max(0,min(*cursor,n));
    for(int i=(int)n;i>=at;i--)dst[i+size]=dst[i];memcopy(dst+at,bytes,size);*cursor=at+size;
}
static int prev_utf8(const char *s,int cursor){if(cursor<=0)return 0;cursor--;while(cursor>0&&((unsigned char)s[cursor]&0xc0)==0x80)cursor--;return cursor;}
static int next_utf8(const char *s,int cursor){if(!s[cursor])return cursor;cursor++;while(s[cursor]&&((unsigned char)s[cursor]&0xc0)==0x80)cursor++;return cursor;}
static void edit_key(char *dst,int *cursor,int key){
    int n=len(dst);*cursor=max(0,min(*cursor,n));
    if(key==2&&*cursor>0){int previous=prev_utf8(dst,*cursor);int removed=*cursor-previous;for(int i=previous;i<=n-removed;i++)dst[i]=dst[i+removed];*cursor=previous;}
    else if(key==3&&*cursor<n){int next=next_utf8(dst,*cursor),removed=next-*cursor;for(int i=*cursor;i<=n-removed;i++)dst[i]=dst[i+removed];}
    else if(key==4)*cursor=prev_utf8(dst,*cursor);
    else if(key==5)*cursor=next_utf8(dst,*cursor);
    else if(key==6)*cursor=0;
    else if(key==7)*cursor=n;
}
static void simple_key(char *s,int key){int n=len(s);if(key==2&&n)s[prev_utf8(s,n)]=0;}
static void simple_insert(char *s,uint32_t capacity,const char *bytes,uint32_t n){int cursor=len(s);edit_insert(s,&cursor,capacity,bytes,n);}
static void synthesize(int hz){
    audio_length=5000;uint32_t phase=0,step=(uint32_t)hz*65536/22050;
    for(uint32_t i=0;i<audio_length;i++){phase=(phase+step)&65535;int32_t t=(int32_t)phase;int32_t sample=t<32768?t*2-32768:98304-t*2;sample=sample*(int32_t)(audio_length-i)/(int32_t)audio_length;audio[i]=(int16_t)(sample/4);}host_request=5;
}

/* Command parser and shell are also compiled into this x86 binary. */
static char tokens[8][1024];
static int parse(const char *raw){int count=0,pos=0;char quote=0;clear(tokens,sizeof(tokens));for(uint32_t i=0;;i++){
    char c=raw[i];if(!c){if(quote)return -1;if(pos)count++;break;}
    if(quote){if(c==quote)quote=0;else if(pos<1023)tokens[count][pos++]=c;}
    else if(c=='"'||c=='\'')quote=c;
    else if(c==' '){if(pos){count++;pos=0;if(count>=8)break;}}
    else if(pos<1023)tokens[count][pos++]=c;
}return count;}
static uint32_t number(const char *s){uint32_t v=0;for(uint32_t i=0;s[i]>='0'&&s[i]<='9';i++)v=v*10+(s[i]-'0');return v;}
static void terminal_path(char *dst,const char *raw){if(raw[0]=='/')strcopy(dst,raw,240);else child_path(dst,raw);}
static void terminal_command(void){
    if(pending_action){notify("Wait for service reply");return;}
    log_append("\n");log_append(cwd);log_append(" $ ");log_append(terminal_input);log_append("\n");
    if(history_count<16)strcopy(history[history_count++],terminal_input,1024);else{for(int i=0;i<15;i++)strcopy(history[i],history[i+1],1024);strcopy(history[15],terminal_input,1024);}history_cursor=history_count;
    int count=parse(terminal_input);terminal_input[0]=0;if(count<1){log_append("Invalid / unclosed quote\n");return;}
    const char *cmd=tokens[0];char path[240],to[240],out[1024];terminal_path(path,count>1?tokens[1]:cwd);
    if(ui_equal(cmd,"help"))log_append("FILES: ls [path], cd path, pwd, cat path\nmkdir path, touch path, write path \"text\"\nmv old new, rm path, export path\nSYSTEM: ps, mem, caps, stat, dmesg\npause handle, resume handle, calc expression\nwp 1..4, open app, time, clear, bootlog, backup\nNo native host commands are executed.\n");
    else if(ui_equal(cmd,"bootlog")){log_append((const char *)0x70000);}
    else if(ui_equal(cmd,"clear"))terminal_log[0]=0;
    else if(ui_equal(cmd,"pwd")){log_append(cwd);log_append("\n");}
    else if(ui_equal(cmd,"ls")){
        for(int i=0;i<80;i++){if(vfs_node_info(i,0)<0)continue;const char *p=(char *)(uintptr_t)vfs_node_info(i,3);char parent[240];strcopy(parent,p,240);parent_path(parent);if(!ui_equal(p,"/")&&ui_equal(parent,path)){log_append(vfs_node_info(i,0)?"DIR  ":"TXT  ");log_append(basename(p));log_append("\n");}}
    }else if(ui_equal(cmd,"cd")){if(ui_equal(tokens[1],"..")){parent_path(cwd);return;}path_set(path);int index=vfs_lookup();if(index>=0&&vfs_node_info(index,0))strcopy(cwd,path,240);else log_append("Directory not found\n");}
    else if(ui_equal(cmd,"cat")&&count>=2)request_file(APP_TERM,5,path,0,0);
    else if(ui_equal(cmd,"mkdir")&&count>=2)request_file(APP_TERM,2,path,0,0);
    else if(ui_equal(cmd,"touch")&&count>=2){path_set(path);if(vfs_lookup()<0)request_file(APP_TERM,1,path,0,"");}
    else if(ui_equal(cmd,"write")&&count>=3)request_file(APP_TERM,1,path,0,tokens[2]);
    else if(ui_equal(cmd,"rm")&&count>=2)request_file(APP_TERM,3,path,0,0);
    else if(ui_equal(cmd,"mv")&&count>=3){terminal_path(to,tokens[2]);request_file(APP_TERM,4,path,to,0);}
    else if(ui_equal(cmd,"calc")&&count>=2){out[0]=0;for(int i=1;i<count;i++){append(out,tokens[i],1024);append(out," ",1024);}calculate_request(out,APP_TERM);}
    else if(ui_equal(cmd,"ps")){
        for(int i=0;i<48;i++){int h=task_handle_at(i);if(!h)continue;out[0]=0;add_number(out,h,1024);append(out,"  ",1024);if(h==(int)root)append(out,"root.supervisor",1024);else if(h==(int)files_task)append(out,"file.server",1024);else if(h==(int)calc_task)append(out,"calc.server",1024);else for(int a=0;a<APPS;a++)if(windows[a].open&&windows[a].task==(uint32_t)h)append(out,titles[a],1024);append(out,task_info(h,0)==2?" paused\n":" ready\n",1024);log_append(out);}
    }else if(ui_equal(cmd,"pause")||ui_equal(cmd,"resume")){int r=task_state(root,number(tokens[1]),ui_equal(cmd,"pause")?2:1);log_append(r<0?error_text(r):"Task state changed");log_append("\n");}
    else if(ui_equal(cmd,"mem")||ui_equal(cmd,"caps")||ui_equal(cmd,"stat")){out[0]=0;append(out,"Tasks ",1024);add_number(out,kernel_stat(1),1024);append(out,"  caps ",1024);add_number(out,kernel_stat(2),1024);append(out,"  allocated ",1024);add_number(out,kernel_stat(4),1024);append(out," B\nDisk ",1024);add_number(out,vfs_stat(0),1024);append(out,"/80 nodes, ",1024);add_number(out,vfs_stat(1),1024);append(out," bytes\n",1024);log_append(out);}
    else if(ui_equal(cmd,"dmesg")){uint32_t total=event_total();for(uint32_t i=total>30?total-30:0;i<total;i++){out[0]=0;add_number(out,event_info(i,0),1024);append(out," ms type=",1024);add_number(out,event_info(i,1),1024);append(out," task=",1024);add_number(out,event_info(i,2),1024);append(out,"\n",1024);log_append(out);}}
    else if(ui_equal(cmd,"wp")){int n=number(tokens[1]);if(n>=1&&n<=4){wallpaper=n-1;wallpaper_build();}else log_append("Use wp 1..4\n");}
    else if(ui_equal(cmd,"open")){const char *names[APPS]={"files","terminal","notes","calculator","music","settings","about","editor","monitor","events","guide"};for(int a=0;a<APPS;a++)if(ui_equal(tokens[1],names[a]))open_app(a);}
    else if(ui_equal(cmd,"backup")){host_request=3;log_append("Disk export is unavailable in the floppy edition\n");}
    else if(ui_equal(cmd,"time")){out[0]=0;add_number(out,hours,1024);append(out,":",1024);add_number(out,minutes,1024);append(out,":",1024);add_number(out,seconds,1024);append(out,"\n",1024);log_append(out);}
    else if(ui_equal(cmd,"export")&&count>=2){path_set(path);int index=vfs_lookup();if(index>=0&&!vfs_node_info(index,0)){selected=index;export_selected();}else log_append("Text file not found\n");}
    else log_append("Unknown command / missing arguments. Type help.\n");
    windows[APP_TERM].scroll=100000;
}

static void text_cursor_visible(int id){
    if(id!=APP_EDITOR&&id!=APP_NOTES)return;
    Window *w=&windows[id];const char *s=id==APP_EDITOR?editor:notes;
    int cursor=id==APP_EDITOR?editor_cursor:notes_cursor;
    int cols=max(1,(w->w-50)/6),rows=max(1,(w->h-(id==APP_EDITOR?153:129))/10-1),row=0,column=0;
    for(int i=0;i<cursor;i++){if(s[i]=='\n'){row++;column=0;}else if(++column>=cols){row++;column=0;}}
    if(row<w->scroll)w->scroll=row;
    if(row>=w->scroll+rows)w->scroll=max(0,row-rows+1);
}
static void click_text_cursor(int id,Window *w){
    int left=w->x+25,top=w->y+53+(id==APP_EDITOR?59:38)+10;
    int cols=max(1,(w->w-50)/6);
    int target_row=max(0,(mouse_y-top)/10)+w->scroll,target_col=max(0,min(cols-1,(mouse_x-left)/6));
    const char *s=id==APP_EDITOR?editor:notes;int row=0,col=0,i=0;
    while(s[i]){if(row>target_row||(row==target_row&&col>=target_col))break;
        if(s[i]=='\n'){if(row==target_row)break;row++;col=0;}
        else if(++col>=cols){row++;col=0;}i++;
    }
    while(i>0&&((unsigned char)s[i]&0xc0)==0x80)i--;
    if(id==APP_EDITOR)editor_cursor=i;else notes_cursor=i;
}
static void draw_text_area(Window *w,int id,int x,int y,int width,int height){
    const char *content=id==APP_NOTES?notes:editor;int cursor=id==APP_NOTES?notes_cursor:editor_cursor;
    rounded(x,y,width,height,8,0xeb190d04);
    int cols=max(1,(width-18)/6),rows=height/10-1,row=0,column=0;
    for(int i=0;i<cursor;i++){if(content[i]=='\n'){row++;column=0;}else{column++;if(column>=cols){column=0;row++;}}}
    /* Wheel scrolling is independent of cursor movement. */
    paragraph(x+9,y+10,width-18,height-16,content,1,TEXT,w->scroll);
    if(active==id&&(elapsed_ms/500)%2==0)rectangle(x+9+column*6,y+10+(row-w->scroll)*10,1,8,CYAN);
}
static int node_at_row(int row){int n=0;for(int i=0;i<80;i++){if(vfs_node_info(i,0)<0)continue;const char *path=(char *)(uintptr_t)vfs_node_info(i,3);if(direct_child(path)){if(n++==row)return i;}}return -1;}
static int node_count(void){int n=0;for(int i=0;i<80;i++)if(vfs_node_info(i,0)>=0&&direct_child((char *)(uintptr_t)vfs_node_info(i,3)))n++;return n;}
static void draw_app(int id,Window *w){
    int x=w->x+16,y=w->y+53,width=w->w-32,height=w->h-70;char out[500];
    Rect old=clip;clip=(Rect){x,y,width,height};
    if(id==APP_FILES){
        button(x,y,46,"UP",0);rounded(x+55,y,width-55,27,7,BACK);text(x+65,y+9,cwd,1,CYAN);
        const char *labels[]={"NEW FILE","FOLDER","RENAME","DELETE","IMPORT","EXPORT"};int widths[]={78,66,66,66,66,66},bx=x;
        for(int i=0;i<6;i++){button(bx,y+37,widths[i],labels[i],0);bx+=widths[i]+7;}
        int visible=max(1,(height-110)/34);w->scroll=min(w->scroll,max(0,node_count()-visible));
        for(int row=0;row<visible;row++){int node=node_at_row(row+w->scroll);if(node<0)break;int ry=y+80+row*34;rounded(x,ry,width,30,6,node==selected?0xc96e421c:0x601b0c03);const char *p=(char *)(uintptr_t)vfs_node_info(node,3);text(x+10,ry+10,vfs_node_info(node,0)?"[DIR]":"[TXT]",1,CYAN);text(x+53,ry+10,basename(p),1,TEXT);out[0]=0;add_number(out,vfs_node_info(node,1),500);append(out," B",500);text(x+width-70,ry+10,out,1,MUTED);}
        out[0]=0;add_number(out,vfs_stat(0),500);append(out," / 80 NODES  |  ",500);add_number(out,vfs_stat(1),500);append(out," BYTES  | DOUBLE-CLICK TO OPEN",500);text(x,y+height-12,out,1,MUTED);
    }else if(id==APP_EDITOR||id==APP_NOTES){
        if(id==APP_EDITOR){button(x,y,52,"OPEN",0);button(x+60,y,52,"SAVE",0);button(x+120,y,68,"SAVE AS",0);button(x+196,y,62,"EXPORT",0);button(x+266,y,68,"DISCARD",0);text(x,y+39,edit_path,1,CYAN);draw_text_area(w,id,x,y+59,width,height-83);text(x,y+height-11,editor_dirty?"UNSAVED  |  CTRL+S TO SAVE":"SAVED  |  x86 VIRTUAL DISK",1,MUTED);}
        else{button(x,y,82,"SAVE NOW",0);text(x+94,y+10,"/home/notes.txt",1,CYAN);draw_text_area(w,id,x,y+38,width,height-59);text(x,y+height-11,"TYPE TO EDIT  |  AUTO-SAVED AFTER CHANGES",1,MUTED);}
    }else if(id==APP_TERM){
        int rows=max(1,(height-52)/10),cols=max(1,width/6),total=0,col=0;for(uint32_t i=0;terminal_log[i];i++){if(terminal_log[i]=='\n'){total++;col=0;}else if(++col>=cols){total++;col=0;}}
        w->scroll=min(w->scroll,max(0,total-rows+1));rounded(x,y,width,height-42,8,0xec160b03);paragraph(x+10,y+10,width-20,height-61,terminal_log,1,CYAN,w->scroll);
        rounded(x,y+height-32,width,29,7,BACK);text(x+10,y+height-21,"$",1,CYAN);text(x+27,y+height-21,terminal_input,1,TEXT);if(active==id&&(elapsed_ms/500)%2==0)rectangle(x+27+min((int)len(terminal_input),100)*6,y+height-23,1,10,CYAN);
    }else if(id==APP_CALC){
        rounded(x,y,width,66,10,BACK);text(x+15,y+15,calc_display,2,CYAN);text(x+15,y+46,calculation,1,MUTED);
        const char *keys[]={"7","8","9","/","4","5","6","*","1","2","3","-","C","0","=","+","(",")",".","BACK"};
        for(int i=0;i<20;i++){int bx=x+(i%4)*(width/4),by=y+85+(i/4)*43;button(bx,by,width/4-10,keys[i],0);}text(x,y+height-10,"C PARSER / FLOAT64 / NO EVAL / x86 CPU",1,MUTED);
    }else if(id==APP_MUSIC){
        text(x,y,"CPU-GENERATED AUDIO SAMPLES",2,CYAN);text(x,y+34,"The PC speaker plays the selected note.",1,MUTED);
        const char *pads[]={"C4 PULSE","E4 CHIME","G4 SPARK","C5 BELL"};for(int i=0;i<4;i++){rounded(x+(i%2)*(width/2),y+80+(i/2)*100,width/2-14,84,13,0xc7652441);text(x+22+(i%2)*(width/2),y+113+(i/2)*100,pads[i],2,TEXT);}
    }else if(id==APP_WP){
        text(x,y,"FOUR CPU-RENDERED WALLPAPERS",2,CYAN);for(int i=0;i<4;i++){int bx=x+(i%2)*(width/2),by=y+48+(i/2)*128;rounded(bx,by,width/2-16,112,11,0xff31201a+i*0x000b1110);out[0]=0;append(out,"WALLPAPER ",500);add_number(out,i+1,500);text(bx+16,by+46,out,2,TEXT);if(wallpaper==i)outline(bx,by,width/2-16,112,CYAN);}
    }else if(id==APP_MONITOR){
        const char *labels[]={"TASKS","CAPABILITIES","IPC SENDS","QUEUE","ALLOCATED B","DENIED"};int fields[]={1,2,5,3,4,6};
        for(int i=0;i<6;i++){int bx=x+(i%3)*(width/3),by=y+(i/3)*72;rounded(bx,by,width/3-10,62,9,0xbb392313);out[0]=0;add_number(out,kernel_stat(fields[i]),500);text(bx+14,by+10,out,3,CYAN);text(bx+14,by+43,labels[i],1,MUTED);}
        button(x,y+155,100,"ALLOC 256 B",0);button(x+110,y+155,88,"FREE ALL",0);button(x+208,y+155,104,"TEST DENIAL",0);button(x+322,y+155,106,"FILE SERVER",task_info(files_task,0)==2);button(x+438,y+155,106,"CALC SERVER",task_info(calc_task,0)==2);
        int row=0;for(int i=0;i<48&&row<9;i++){int h=task_handle_at(i);if(!h)continue;out[0]=0;add_number(out,h,500);append(out,"  ",500);if(h==(int)root)append(out,"ROOT SUPERVISOR",500);else if(h==(int)files_task)append(out,"FILE SERVER",500);else if(h==(int)calc_task)append(out,"CALC SERVER",500);else for(int a=0;a<APPS;a++)if(windows[a].open&&windows[a].task==(uint32_t)h)append(out,titles[a],500);append(out,task_info(h,0)==2?"  PAUSED":"  READY",500);append(out,"  DISPATCHES ",500);add_number(out,task_info(h,2),500);text(x,y+199+row*20,out,1,TEXT);row++;}
        out[0]=0;append(out,"x86 ADDRESS WIDTH ",500);add_number(out,sizeof(void*)*8,500);append(out," BIT | I64 CPU COUNTER | PC BROWSER",500);text(x,y+height-12,out,1,CYAN);
    }else if(id==APP_EVENTS){
        text(x,y,"KERNEL EVENT RING (LATEST 128)",2,CYAN);uint32_t total=event_total();int visible=max(1,(height-40)/18);uint32_t first=total>(uint32_t)visible?total-visible:0;
        for(uint32_t i=first;i<total;i++){out[0]=0;add_number(out,event_info(i,0),500);append(out," MS  TYPE ",500);add_number(out,event_info(i,1),500);append(out," TASK ",500);add_number(out,event_info(i,2),500);append(out," VALUE ",500);add_number(out,event_info(i,3),500);text(x,y+35+(i-first)*18,out,1,MUTED);}
    }else if(id==APP_ABOUT){
        text(x,y,"VIBRO / NATIVE x86",3,CYAN);paragraph(x,y+49,width,height-50,"Hardware-bootable 32-bit x86 edition.\n\nThe original C desktop, microkernel, IPC dispatcher, RAM filesystem, arithmetic parser, terminal and renderer are compiled into native x86 assembly.\n\nA BIOS bootloader loads and decompresses the native kernel. The hardware adapter drives SVGA, PS/2 input, PIT timer, CMOS clock and PC speaker.\n\nAll four original wallpapers and font masks are present. Wallpaper colors use 6 bits per channel to fit a 1.44 MB floppy; resolution is unchanged.\n\nFiles live in RAM and reset after reboot. Browser imports, exports, IndexedDB persistence and PCM playback are unavailable. Audio buttons play PC speaker tones instead.\n\nTasks are cooperative logical services in shared memory, not isolated hardware processes.",1,TEXT,w->scroll);
    }else if(id==APP_GUIDE){
        text(x,y,"HOW TO USE VIBRO x86",2,CYAN);paragraph(x,y+40,width,height-42,"1. Click an icon to open an app. Drag its title bar.\n   Minimize, maximize, close, or resize its lower-right edge.\n\n2. Files: UP, NEW FILE, FOLDER, RENAME and DELETE.\n   Select a file and click again to open it in Text Editor.\n   Computer IMPORT/EXPORT are unavailable on this floppy.\n\n3. Editor: OPEN a path, type, SAVE or Ctrl+S.\n   SAVE AS writes a new path. DISCARD reloads RAM data.\n   Notes auto-save to /home/notes.txt in RAM.\n\n4. Terminal: help, ls /home, calc (3+4)*5, ps, mem, dmesg.\n   Up/Down recalls commands. bootlog shows the loading list.\n\n5. Monitor: allocate blocks, free them, test denied IPC,\n   or pause/resume file and calculator services.\n\n6. Ctrl+K opens search. Escape closes menus and dialogs.\n   Enter confirms. Right-click scrolls down; middle-click up.\n\n7. RAM files reset on reboot. Disk backup and restore\n   are unavailable. Audio buttons use PC speaker tones.\n\n8. Lock hides the session; it is not password security.\n   ASCII keyboard supported. Non-ASCII glyphs show '?'.",1,TEXT,w->scroll);
    }
    clip=old;
}

static void draw_window(int id){Window *w=&windows[id];if(!w->open||w->minimized)return;
    if(w->maximized){w->x=12;w->y=55;w->w=WIDTH-24;w->h=HEIGHT-123;}
    rounded(w->x+7,w->y+9,w->w,w->h,16,0x65000000);glass_panel(w->x,w->y,w->w,w->h,20);outline(w->x+1,w->y+1,w->w-2,w->h-2,id==active?0xff9f6836:0xff47311c);
    rounded(w->x+1,w->y+1,w->w-2,37,12,0x9a321c0b);text(w->x+14,w->y+14,tags[id],1,CYAN);text(w->x+53,w->y+14,titles[id],1,TEXT);
    button(w->x+w->w-108,w->y+6,28,"_",0);button(w->x+w->w-72,w->y+6,28,"[]",0);button(w->x+w->w-36,w->y+6,28,"X",0);
    draw_app(id,w);if(!w->maximized){line(w->x+w->w-13,w->y+w->h-3,w->x+w->w-3,w->y+w->h-13,MUTED);line(w->x+w->w-8,w->y+w->h-3,w->x+w->w-3,w->y+w->h-8,MUTED);}
}
void gui_render(void){
    clip=(Rect){0,0,WIDTH,HEIGHT};memcopy(pixels,wallpaper_pixels,sizeof(pixels));
    if(active>=0)text(235,38,titles[active],1,TEXT);
    char clock[40];clock[0]=0;if(hours<10)append(clock,"0",40);add_number(clock,hours,40);append(clock,":",40);if(minutes<10)append(clock,"0",40);add_number(clock,minutes,40);
    text(WIDTH-203,117,clock,5,TEXT);
    int drawn[APPS]={0};for(int pass=0;pass<APPS;pass++){int id=-1,z=2147483647;for(int i=0;i<APPS;i++)if(windows[i].open&&!drawn[i]&&windows[i].z<z){id=i;z=windows[i].z;}if(id<0)break;drawn[id]=1;draw_window(id);}
    button(24,HEIGHT-49,84,"VIBRO",start_open);int bx=120;
    for(int i=0;i<APPS;i++)if(windows[i].open){button(bx,HEIGHT-49,74,tags[i],active==i&&!windows[i].minimized);bx+=79;}
    text(WIDTH-96,HEIGHT-37,clock,1,TEXT);
    if(start_open){rounded(18,HEIGHT-461,304,391,17,0xf12e1a0b);text(38,HEIGHT-439,"VIBRO x86",2,CYAN);for(int i=0;i<APPS;i++)button(36+(i%2)*143,HEIGHT-399+(i/2)*46,132,titles[i],0);}
    if(search_open){rounded(245,150,610,414,17,0xf32a180a);text(268,174,"APPLICATION SEARCH",2,CYAN);rounded(267,207,566,32,8,BACK);text(280,219,search,1,TEXT);for(int row=0;row<APPS;row++){int i=search_result(row);if(i<0)break;button(268+(row%2)*280,255+(row/2)*43,264,titles[i],0);}}
    if(modal_action){rectangle(0,0,WIDTH,HEIGHT,0x90000000);rounded(270,260,560,160,17,0xff382313);text(294,283,modal_title,2,TEXT);rounded(293,315,514,32,7,BACK);text(303,327,modal_input,1,CYAN);button(588,370,100,"OK",0);button(703,370,100,"CANCEL",0);}
    if(pending_action){rounded(420,HEIGHT-100,260,29,9,0xee4e2b12);text(435,HEIGHT-89,"WAITING FOR KERNEL SERVICE...",1,CYAN);}
    if(toast_until>elapsed_ms&&status[0]){rounded(315,HEIGHT-146,520,35,10,0xe9442110);text(328,HEIGHT-133,status,1,TEXT);}
    if(locked){rectangle(0,0,WIDTH,HEIGHT,0xef241305);text(380,230,"SESSION LOCKED",3,CYAN);text(417,298,clock,5,TEXT);button(435,390,230,"ENTER DESKTOP",0);text(350,460,"THIS IS NOT PASSWORD AUTHENTICATION",1,MUTED);}
    /* Native hardware draws the cursor independently, without a desktop redraw. */
}

static void content_click(int id,Window *w,int double_click){
    int x=w->x+16,y=w->y+53,width=w->w-32,height=w->h-70;
    if(id==APP_FILES){
        if(contains(x,y,46,27)){parent_path(cwd);selected=-1;w->scroll=0;return;}
        int widths[]={78,66,66,66,66,66},bx=x;
        for(int i=0;i<6;i++){if(contains(bx,y+37,widths[i],27)){if(i==0)modal(1,"NEW FILE NAME","untitled.txt");if(i==1)modal(2,"NEW FOLDER NAME","new-folder");if(i==2&&selected>=0)modal(3,"RENAME",basename((char *)(uintptr_t)vfs_node_info(selected,3)));if(i==3&&selected>=0)modal(6,"DELETE SELECTED ITEM?","Press Enter to confirm");if(i==4)host_request=1;if(i==5)export_selected();return;}bx+=widths[i]+7;}
        if(contains(x,y+80,width,height-110)){int row=(mouse_y-y-80)/34+w->scroll;int node=node_at_row(row);if(node>=0){int already=selected==node;selected=node;if(double_click||already){const char *path=(char *)(uintptr_t)vfs_node_info(node,3);if(vfs_node_info(node,0)){strcopy(cwd,path,240);selected=-1;w->scroll=0;}else{if(editor_dirty){notify("Save current editor changes first");return;}strcopy(edit_path,path,240);open_app(APP_EDITOR);load_editor(edit_path);}}}}
    }else if(id==APP_EDITOR){if(contains(x,y,52,27))modal(4,"OPEN VIRTUAL FILE PATH",edit_path);else if(contains(x+60,y,52,27))request_file(id,1,edit_path,0,editor);else if(contains(x+120,y,68,27))modal(5,"SAVE AS VIRTUAL PATH",edit_path);else if(contains(x+196,y,62,27)){export_size=len(editor);memcopy(export_data,editor,export_size);strcopy(export_name,basename(edit_path),240);host_request=2;}else if(contains(x+266,y,68,27))load_editor(edit_path);else if(contains(x,y+59,width,height-83))click_text_cursor(id,w);}
    else if(id==APP_NOTES){if(contains(x,y,82,27))request_file(id,1,"/home/notes.txt",0,notes);else if(contains(x,y+38,width,height-59))click_text_cursor(id,w);}
    else if(id==APP_CALC){const char *keys[]={"7","8","9","/","4","5","6","*","1","2","3","-","C","0","=","+","(",")",".","BACK"};for(int i=0;i<20;i++)if(contains(x+(i%4)*(width/4),y+85+(i/4)*43,width/4-10,27)){if(i==12){calculation[0]=0;strcopy(calc_display,"0",180);}else if(i==14)calculate_request(calculation,id);else if(i==19)simple_key(calculation,2);else append(calculation,keys[i],1024);}}
    else if(id==APP_MUSIC){int hz[]={262,330,392,523};for(int i=0;i<4;i++)if(contains(x+(i%2)*(width/2),y+80+(i/2)*100,width/2-14,84))synthesize(hz[i]);}
    else if(id==APP_WP){for(int i=0;i<4;i++)if(contains(x+(i%2)*(width/2),y+48+(i/2)*128,width/2-16,112)){wallpaper=i;wallpaper_build();}}
    else if(id==APP_MONITOR){
        if(contains(x,y+155,100,27)){if(held_count>=16){notify("Monitor allocation quota reached");return;}int b=memory_allocate(w->task);if(b>=0)held_blocks[held_count++]=b;else notify(error_text(b));}
        else if(contains(x+110,y+155,88,27)){for(int i=0;i<held_count;i++)memory_release(w->task,held_blocks[i]);held_count=0;}
        else if(contains(x+208,y+155,104,27)){int r=ipc_send(w->task,0,1,0,0);notify(r==-1?"Invalid capability rejected by x86":"TEST FAILED");}
        else if(contains(x+322,y+155,106,27))task_state(root,files_task,task_info(files_task,0)==2?1:2);
        else if(contains(x+438,y+155,106,27))task_state(root,calc_task,task_info(calc_task,0)==2?1:2);
    }
}
static void mouse_down(int double_click){
    if(locked){if(contains(435,390,230,27))locked=0;return;}
    if(modal_action){if(contains(588,370,100,27))modal_commit();else if(contains(703,370,100,27))modal_action=0;return;}
    if(search_open){for(int row=0;row<APPS;row++){int i=search_result(row);if(i<0)break;if(contains(268+(row%2)*280,255+(row/2)*43,264,27)){open_app(i);return;}}return;}
    if(contains(24,HEIGHT-49,84,27)){start_open=!start_open;return;}
    if(start_open){for(int i=0;i<APPS;i++)if(contains(36+(i%2)*143,HEIGHT-399+(i/2)*46,132,27)){open_app(i);return;}start_open=0;}
    if(contains(WIDTH-154,15,72,27)){search_open=1;return;}if(contains(WIDTH-74,15,54,27)){locked=1;return;}
    int bx=120;for(int i=0;i<APPS;i++)if(windows[i].open){if(contains(bx,HEIGHT-49,74,27)){if(active==i&&!windows[i].minimized){windows[i].minimized=1;active=-1;}else open_app(i);return;}bx+=79;}
    int top=-1,z=-1;for(int i=0;i<APPS;i++){Window *w=&windows[i];if(w->open&&!w->minimized&&contains(w->x,w->y,w->w,w->h)&&w->z>z){top=i;z=w->z;}}
    if(top>=0){Window *w=&windows[top];active=top;w->z=++next_z;
        if(contains(w->x+w->w-36,w->y+6,28,27)){close_app(top);return;}
        if(contains(w->x+w->w-72,w->y+6,28,27)){w->maximized=!w->maximized;if(!w->maximized){w->x=320;w->y=95;w->w=680;w->h=475;}return;}
        if(contains(w->x+w->w-108,w->y+6,28,27)){w->minimized=1;active=-1;return;}
        if(!w->maximized&&contains(w->x+w->w-18,w->y+w->h-18,18,18)){resizing=top;return;}
        if(contains(w->x,w->y,w->w,37)){if(double_click){w->maximized=!w->maximized;return;}if(!w->maximized){dragging=top;drag_dx=mouse_x-w->x;drag_dy=mouse_y-w->y;}return;}
        content_click(top,w,double_click);return;
    }
    for(int i=0;i<APPS;i++)if(contains(20+(i%3)*94,71+(i/3)*95,86,86)){open_app(i);return;}
    for(int i=0;i<4;i++)if(contains(WIDTH-203+i*45,279,36,27)){wallpaper=i;wallpaper_build();}
    active=-1;
}
void gui_event(int type,int a,int b,int c){
    if(type==1){mouse_x=a;mouse_y=b;if(dragging>=0){Window *w=&windows[dragging];w->x=max(0,min(WIDTH-160,mouse_x-drag_dx));w->y=max(48,min(HEIGHT-100,mouse_y-drag_dy));}if(resizing>=0){Window *w=&windows[resizing];w->w=max(570,min(WIDTH-w->x,mouse_x-w->x));w->h=max(380,min(HEIGHT-70-w->y,mouse_y-w->y));}}
    else if(type==2){mouse_x=a;mouse_y=b;mouse_down(c);}
    else if(type==3){dragging=resizing=-1;}
    else if(type==6&&active>=0){windows[active].scroll=max(0,windows[active].scroll-a*3);}
    else if(type==5){
        int key=a;if(key==9){modal_action=0;start_open=search_open=0;return;}if(key==11){search_open=1;search[0]=0;return;}if(locked){if(key==1)locked=0;return;}
        if(modal_action){if(key==1)modal_commit();else simple_key(modal_input,key);return;}
        if(search_open){if(key==1){int i=search_result(0);if(i>=0)open_app(i);return;}simple_key(search,key);return;}
        if(active<0)return;
        if(active==APP_EDITOR||active==APP_NOTES){char *s=active==APP_EDITOR?editor:notes;int *cursor=active==APP_EDITOR?&editor_cursor:&notes_cursor;
            if(key==10){request_file(active,1,active==APP_EDITOR?edit_path:"/home/notes.txt",0,s);return;}
            if(key==1)edit_insert(s,cursor,FILE_LIMIT+1,"\n",1);else edit_key(s,cursor,key);
            text_cursor_visible(active);
            if(key==1||key==2||key==3){if(active==APP_EDITOR){editor_dirty=1;editor_generation++;}else{notes_dirty=1;notes_generation++;notes_due=elapsed_ms+300;}}
        }else if(active==APP_TERM){if(key==1)terminal_command();else if(key==12){history_cursor=max(0,history_cursor-1);strcopy(terminal_input,history[history_cursor],1024);}else if(key==13){history_cursor=min(history_count,history_cursor+1);strcopy(terminal_input,history_cursor<history_count?history[history_cursor]:"",1024);}else simple_key(terminal_input,key);}
        else if(active==APP_CALC){if(key==1)calculate_request(calculation,active);else simple_key(calculation,key);}
    }
}
uintptr_t gui_input_ptr(void){return (uintptr_t)io;}
uint32_t gui_input_capacity(void){return sizeof(io);}
void gui_text(uint32_t size){
    if(size>=sizeof(io))return;
    if(modal_action){simple_insert(modal_input,240,io,size);return;}
    if(search_open){simple_insert(search,80,io,size);return;}if(locked||active<0)return;
    if(active==APP_EDITOR){edit_insert(editor,&editor_cursor,FILE_LIMIT+1,io,size);editor_dirty=1;editor_generation++;}
    else if(active==APP_NOTES){edit_insert(notes,&notes_cursor,FILE_LIMIT+1,io,size);notes_dirty=1;notes_generation++;notes_due=elapsed_ms+300;}
    else if(active==APP_TERM)simple_insert(terminal_input,1024,io,size);
    else if(active==APP_CALC)simple_insert(calculation,1024,io,size);
    text_cursor_visible(active);
}
void gui_host_result(uint32_t kind,int result,uint32_t size){
    if(result<0){notify("Not available on floppy: use RAM files");return;}
    if(kind==1){
        if(size>=sizeof(io))return;uint32_t name_length=0;while(name_length<size&&io[name_length])name_length++;
        if(name_length>=size||name_length>=239){notify("Invalid imported file");return;}uint32_t data_size=size-name_length-1;if(data_size>FILE_LIMIT){notify("Import exceeds 16000 bytes");return;}
        char path[240];child_path(path,io);memcopy(result_data,io+name_length+1,data_size);result_data[data_size]=0;path_set(path);if(vfs_lookup()>=0){notify("Import name exists. Rename it first");return;}request_file(APP_FILES,1,path,0,result_data);
    }else notify(kind==5?"Playing a PC speaker tone":"Browser file export completed");
}
uint32_t gui_host_request(void){uint32_t r=host_request;host_request=0;return r;}
uintptr_t gui_export_ptr(void){return (uintptr_t)export_data;}
uint32_t gui_export_size(void){return export_size;}
uintptr_t gui_export_name_ptr(void){return (uintptr_t)export_name;}
uintptr_t gui_audio_ptr(void){return (uintptr_t)audio;}
uint32_t gui_audio_samples(void){return audio_length;}
void gui_clock(int h,int m,int s){hours=h;minutes=m;seconds=s;}
void gui_update(uint32_t elapsed){if(elapsed>100)elapsed=100;elapsed_ms+=elapsed;cpu_counter+=(uint64_t)elapsed*1000000;kernel_tick(elapsed);process_services();if(notes_dirty&&windows[APP_NOTES].open&&!pending_action&&elapsed_ms>=notes_due)request_file(APP_NOTES,1,"/home/notes.txt",0,notes);}
uintptr_t gui_framebuffer_ptr(void){return (uintptr_t)pixels;}
uint32_t gui_width(void){return WIDTH;}
uint32_t gui_height(void){return HEIGHT;}
int gui_active_app(void){return active;}
int gui_window_info(int id,int field){if(id<0||id>=APPS)return -1;Window *w=&windows[id];switch(field){case 0:return w->open;case 1:return w->x;case 2:return w->y;case 3:return w->w;case 4:return w->h;case 5:return w->task;case 6:return w->minimized;default:return -1;}}
uintptr_t gui_editor_ptr(void){return (uintptr_t)editor;}
uintptr_t gui_terminal_ptr(void){return (uintptr_t)terminal_log;}
uintptr_t gui_calc_display_ptr(void){return (uintptr_t)calc_display;}
int gui_pending(void){return pending_action;}
void gui_open(int id){open_app(id);}
void gui_close(int id){if(id>=0&&id<APPS)close_app(id);}
void gui_init(void){
    root=kernel_init();files_task=task_create(root,1,5);calc_task=task_create(root,2,5);clear(windows,sizeof(windows));vfs_init();
    const char *dirs[]={"/home","/home/documents","/system"};for(int i=0;i<3;i++){path_set(dirs[i]);vfs_create(1);}
    path_set("/home/notes.txt");const char *welcome="Welcome to Vibro x86.\nAll graphics and app logic run inside one x86 module.\nUse Files, Terminal, Editor and System Monitor.";memcopy((void *)(uintptr_t)vfs_data_ptr(),welcome,len(welcome));vfs_write(len(welcome));
    path_set("/system/readme.txt");const char *readme="Vibro Native x86 Edition\nNative CPU-rendered desktop. No browser adapter required.\nCPU-rendered RGBA framebuffer, C microkernel, filesystem and apps.\nPS/2 keyboard and mouse. RAM files reset after reboot.\nHardware-bootable x86 edition for v86.";memcopy((void *)(uintptr_t)vfs_data_ptr(),readme,len(readme));vfs_write(len(readme));
    elapsed_ms=0;cpu_counter=0;mouse_x=WIDTH/2;mouse_y=HEIGHT/2;pending_action=0;active=-1;wallpaper=0;wallpaper_build();gui_render();
}

uint32_t gui_address_bits(void){return sizeof(void*)*8;}
uint64_t gui_cpu_counter(void){return cpu_counter;}
uint64_t gui_uptime_ms(void){return elapsed_ms;}

void gui_frame(uint32_t elapsed){gui_update(elapsed);gui_render();}

int gui_drag_active(void){return dragging>=0||resizing>=0;}
