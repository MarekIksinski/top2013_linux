/* top2013d — native libusb daemon for TOP2013 programmer (2472:0103)
 * TCP 127.0.0.1:19103, line protocol:
 *   OPEN <vid> <pid>      -> OK | ERR <msg>
 *   CLAIM <n>             -> OK | ERR <msg>
 *   W <ep> <len> <hex>    -> OK <n> | ERR <msg>
 *   R <ep> <len>          -> OK <n> <hexbytes> | ERR <msg>
 *   CLOSE                 -> OK
 *   PING                  -> OK
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <libusb-1.0/libusb.h>

static libusb_context *ctx;
static libusb_device_handle *h;

static int hexval(char c){ if(c>='0'&&c<='9')return c-'0'; c&=0xDF; return c-'A'+10; }

int main(void){
    if(libusb_init(&ctx)){ fprintf(stderr,"libusb_init failed\n"); return 1; }
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    int one=1; setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a,0,sizeof a);
    a.sin_family=AF_INET; a.sin_port=htons(19103); a.sin_addr.s_addr=htonl(0x7f000001);
    if(bind(srv,(struct sockaddr*)&a,sizeof a) || listen(srv,1)){ perror("bind"); return 1; }
    fprintf(stderr,"top2013d listening on 127.0.0.1:19103\n");

    for(;;){
        int c = accept(srv, 0, 0);
        if(c<0){ if(errno==EINTR) continue; perror("accept"); continue; }
        fprintf(stderr,"client connected\n");
        FILE *f = fdopen(c, "r+");
        char line[70000];
        while(fgets(line, sizeof line, f)){
            line[strcspn(line,"\r\n")]=0;
            if(!line[0]) continue;
            if(getenv("TOPD_LOG")) fprintf(stderr,"CMD: %s\n", strlen(line)<160? line : "W <binary>");
            if(!strncmp(line,"PING",4)){
                fprintf(f,"OK\n");
            } else if(!strncmp(line,"OPEN",4)){
                int vid=0,pid=0; sscanf(line+4,"%x %x",&vid,&pid);
                if(h){ libusb_close(h); h=NULL; }
                h = libusb_open_device_with_vid_pid(ctx, vid, pid);
                if(!h) fprintf(f,"ERR device not found\n");
                else { libusb_set_auto_detach_kernel_driver(h,1); fprintf(f,"OK\n"); }
            } else if(!strncmp(line,"CLAIM",5)){
                int n=0; sscanf(line+5,"%d",&n);
                if(!h){ fprintf(f,"ERR no device\n"); }
                else {
                    int r = 0;
                    /* claim the requested interface AND interface 1 (bulk eps live there) */
                    for(int k=0;k<2;k++){
                        int i = (k==0)? n : 1;
                        if(i==n && k==1) continue;
                        int rr = libusb_claim_interface(h,i);
                        if(rr==LIBUSB_ERROR_BUSY){ libusb_detach_kernel_driver(h,i); rr = libusb_claim_interface(h,i); }
                        if(rr && rr!=LIBUSB_ERROR_NOT_FOUND && rr!=LIBUSB_ERROR_ACCESS) r = rr;
                    }
                    if(r) fprintf(f,"ERR %s\n", libusb_strerror(r)); else fprintf(f,"OK\n");
                }
            } else if(!strncmp(line,"W ",2)){
                unsigned int ep=0; int len=0;
                sscanf(line+2,"%x %d",&ep,&len);
                char *sp = strchr(line+2,' '); sp = sp? strchr(sp+1,' '):0;
                static unsigned char buf[1<<16];
                if(!sp || len<0 || len>(int)sizeof buf){ fprintf(f,"ERR bad\n"); }
                else {
                    for(int i=0;i<len;i++) buf[i]=(unsigned char)((hexval(sp[1+2*i])<<4)|hexval(sp[2+2*i]));
                    int t=0; int r = h? libusb_bulk_transfer(h,ep&0xff,buf,len,&t,5000):LIBUSB_ERROR_NOT_FOUND;
                    if(r) fprintf(f,"ERR %s\n", libusb_strerror(r)); else fprintf(f,"OK %d\n",t);
                }
            } else if(!strncmp(line,"R ",2)){
                unsigned int ep=0; int len=0;
                sscanf(line+2,"%x %d",&ep,&len);
                static unsigned char buf[1<<16];
                if(len<0 || len>(int)sizeof buf){ fprintf(f,"ERR bad\n"); }
                else {
                    int t=0; int r = h? libusb_bulk_transfer(h,ep&0x8f,buf,len,&t,5000):LIBUSB_ERROR_NOT_FOUND;
                    if(r) fprintf(f,"ERR %s\n", libusb_strerror(r));
                    else { fprintf(f,"OK %d ",t); for(int i=0;i<t;i++) fprintf(f,"%02x",buf[i]); fprintf(f,"\n"); }
                }
            } else if(!strncmp(line,"CLOSE",5)){
                if(h){ libusb_close(h); h=NULL; }
                fprintf(f,"OK\n");
            } else fprintf(f,"ERR unknown\n");
            fflush(f);
        }
        fprintf(stderr,"client gone\n");
        fclose(f);
    }
    return 0;
}
