/* libusb0_x86.dll shim: implements the exact subset of libusb-0.1 that
 * Topall.exe resolves (usb_init, usb_find_busses, usb_find_devices,
 * usb_get_busses, usb_open, usb_close, usb_claim_interface,
 * usb_bulk_write, usb_bulk_read, usb_strerror) and forwards to
 * top2013d, a native Linux libusb daemon on 127.0.0.1:19103.
 *
 * Struct layouts match Topall.exe's hardcoded offsets:
 *   bus.devices  at 520
 *   dev.idVendor at 532, idProduct at 534
 */
#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef struct usb_bus {
    struct usb_bus *next, *prev;
    char pad[512];
    struct usb_device *devices;   /* offset 520 */
} usb_bus;

typedef struct usb_device {
    struct usb_device *next, *prev;
    struct usb_bus *bus;
    char pad[520];
    unsigned short idVendor;      /* offset 532 */
    unsigned short idProduct;     /* offset 534 */
} usb_device;

typedef struct usb_dev_handle { usb_device *device; } usb_dev_handle;

static usb_bus the_bus;
static usb_device the_dev;
static usb_dev_handle the_handle;
static char errbuf[256] = "No error";
static SOCKET sock = INVALID_SOCKET;

static int ensure_conn(void){
    if(sock != INVALID_SOCKET) return 0;
    WSADATA w; WSAStartup(0x0202, &w);
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if(sock == INVALID_SOCKET) return -1;
    struct sockaddr_in a; memset(&a,0,sizeof a);
    a.sin_family=AF_INET; a.sin_port=htons(19103);
    a.sin_addr.s_addr = inet_addr("127.0.0.1");
    if(connect(sock,(struct sockaddr*)&a,sizeof a)<0){
        closesocket(sock); sock=INVALID_SOCKET;
        strcpy(errbuf,"cannot reach top2013d daemon");
        return -1;
    }
    return 0;
}

/* send a command line, read one response line */
static int xfer(const char *cmd, char *resp, int respsz){
    if(ensure_conn()) return -1;
    DWORD t0 = GetTickCount();
    send(sock, cmd, (int)strlen(cmd), 0);
    send(sock, "\n", 1, 0);
    int n=0; char c;
    while(n < respsz-1){
        int r = recv(sock, &c, 1, 0);
        if(r<=0){ closesocket(sock); sock=INVALID_SOCKET; strcpy(errbuf,"daemon disconnected"); return -1; }
        if(c=='\n') break;
        resp[n++]=c;
        if(GetTickCount()-t0 > 15000) break;
    }
    resp[n]=0;
    return 0;
}

int usb_init(void){ return 0; }
int usb_find_busses(void){ return 1; }

int usb_find_devices(void){
    char resp[512];
    if(xfer("OPEN 2472 0103", resp, sizeof resp) < 0) return 0;
    if(strncmp(resp,"OK",2)) return 0;
    return 1;
}

usb_bus *usb_get_busses(void){ return &the_bus; }

usb_dev_handle *usb_open(usb_device *dev){
    (void)dev;
    return &the_handle;
}

int usb_close(usb_dev_handle *h){
    (void)h;
    char resp[64]; xfer("CLOSE", resp, sizeof resp);
    return 0;
}

int usb_claim_interface(usb_dev_handle *h, int iface){
    (void)h;
    char cmd[32], resp[512];
    sprintf(cmd,"CLAIM %d", iface);
    if(xfer(cmd, resp, sizeof resp)<0) return -1;
    if(strncmp(resp,"OK",2)){ strcpy(errbuf, resp+4); return -1; }
    return 0;
}

int usb_bulk_write(usb_dev_handle *h, int ep, const char *bytes, int size, int timeout){
    (void)timeout;
    char cmd[131100], resp[512];
    sprintf(cmd,"W %x %d ", (unsigned)ep, size);
    int p = (int)strlen(cmd);
    for(int i=0;i<size;i++) sprintf(cmd+p+2*i, "%02x", (unsigned char)bytes[i]);
    if(xfer(cmd, resp, sizeof resp)<0) return -1;
    if(strncmp(resp,"OK",2)){ strcpy(errbuf, resp+4); return -1; }
    return 0;   /* libusb-0.1: bulk_write returns 0 on success */
}

int usb_bulk_read(usb_dev_handle *h, int ep, char *bytes, int size, int timeout){
    (void)timeout;
    char cmd[64], resp[200000];
    sprintf(cmd,"R %x %d", (unsigned)ep, size);
    if(xfer(cmd, resp, sizeof resp)<0) return -1;
    if(strncmp(resp,"OK",2)){ strcpy(errbuf, resp+4); return -1; }
    int n = atoi(resp+3);
    char *sp = strchr(resp,' '); sp = sp? strchr(sp+1,' '):0;
    if(!sp) return 0;
    for(int i=0;i<n;i++){
        char hi=sp[1+2*i], lo=sp[2+2*i];
        bytes[i] = (char)(((hi<='9'?hi-'0':(hi&0xDF)-'A'+10)<<4) | (lo<='9'?lo-'0':(lo&0xDF)-'A'+10));
    }
    return n;
}

char *usb_strerror(void){ return errbuf; }

/* keep the bus/device graph consistent */
static void init_graph(void){
    the_bus.next=0; the_bus.prev=0; the_bus.devices=&the_dev;
    the_dev.next=0; the_dev.prev=0; the_dev.bus=&the_bus;
    the_dev.idVendor=0x2472; the_dev.idProduct=0x0103;
    the_handle.device=&the_dev;
}
BOOL WINAPI DllMain(HINSTANCE h, DWORD r, void *p){
    if(r==DLL_PROCESS_ATTACH) init_graph();
    return TRUE;
}
