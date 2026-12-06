#include "internal.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <limits.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET NativeSocket;
typedef int SocketLength;
#else
#include <unistd.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
typedef int NativeSocket;
typedef socklen_t SocketLength;
#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
#define closesocket close
#endif
#define TRY(call) do {Y1Status _status=(call); if(_status) return _status;} while(0)
struct Y1Socket {Y1Resource resource; NativeSocket value; int family,kind;};
static bool close_socket(Y1Resource *r) {return closesocket(((Y1Socket *)r)->value)==0;}
static Y1Status valid(Y1Context *ctx,Y1Socket *s) {return y1_rt_resource_check(ctx,(Y1Resource *)s,Y1_RESOURCE_SOCKET,false);}
static Y1Status start(Y1Context *ctx) {
#ifdef _WIN32
    if(!ctx->sockets_started) {WSADATA data; if(WSAStartup(MAKEWORD(2,2),&data)) return y1_rt_error(ctx,Y1_ERROR_IO,"socket initialization failed"); ctx->sockets_started=true;}
#else
    (void)ctx;
#endif
    return Y1_OK;
}
static Y1Status wrap(Y1Context *ctx,NativeSocket value,int family,int kind,Y1Socket **out) {
    *out=NULL; if(value==INVALID_SOCKET) return Y1_OK;
    Y1Socket *s=y1_alloc(ctx,sizeof(*s)); if(!s) {closesocket(value); return Y1_ERROR_MEMORY;}
    s->value=value; s->family=family; s->kind=kind; y1_rt_resource_init(ctx,&s->resource,Y1_RESOURCE_SOCKET,close_socket); *out=s; return Y1_OK;
}
Y1Status y1_socket_open(Y1Context *ctx,Y1String family,Y1String kind,Y1Socket **out) {
    TRY(start(ctx)); char *af,*type; TRY(y1_rt_os_text(ctx,family,&af));
    Y1Status status=y1_rt_os_text(ctx,kind,&type); if(status) {y1_free(ctx,af); return status;}
    int f=!strcmp(af,"ipv4")?AF_INET:!strcmp(af,"ipv6")?AF_INET6:0;
    int t=!strcmp(type,"tcp")?SOCK_STREAM:!strcmp(type,"udp")?SOCK_DGRAM:0;
    y1_free(ctx,af); y1_free(ctx,type);
    if(!f||!t) return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"invalid socket family or kind");
    return wrap(ctx,socket(f,t,0),f,t,out);
}
Y1Status y1_socket_pair(Y1Context *ctx,Y1Socket **left,Y1Socket **right) {
    TRY(start(ctx)); NativeSocket listener=socket(AF_INET,SOCK_STREAM,0),a=INVALID_SOCKET,b=INVALID_SOCKET;
    struct sockaddr_in address={0}; address.sin_family=AF_INET; address.sin_addr.s_addr=htonl(INADDR_LOOPBACK); SocketLength n=sizeof(address);
    if(listener!=INVALID_SOCKET&&!bind(listener,(struct sockaddr *)&address,sizeof(address))&&!listen(listener,1)&&!getsockname(listener,(struct sockaddr *)&address,&n)) {
        a=socket(AF_INET,SOCK_STREAM,0);
        if(a!=INVALID_SOCKET&&!connect(a,(struct sockaddr *)&address,sizeof(address))) b=accept(listener,NULL,NULL);
    }
    if(listener!=INVALID_SOCKET) closesocket(listener);
    if(b==INVALID_SOCKET&&a!=INVALID_SOCKET) {closesocket(a); a=INVALID_SOCKET;}
    Y1Status status=wrap(ctx,a,AF_INET,SOCK_STREAM,left);
    if(status) {if(b!=INVALID_SOCKET) closesocket(b); return status;}
    status=wrap(ctx,b,AF_INET,SOCK_STREAM,right);
    if(status&&*left) {bool closed; y1_socket_close(ctx,*left,&closed); *left=NULL;}
    return status;
}
Y1Status y1_socket_close(Y1Context *ctx,Y1Socket *s,bool *out) {
    TRY(y1_rt_resource_check(ctx,(Y1Resource *)s,Y1_RESOURCE_SOCKET,true)); return y1_resource_close(ctx,(Y1Resource *)s,out);
}
static Y1Status address_operation(Y1Context *ctx,Y1Socket *s,Y1String host,int32_t port,bool binding,bool *out) {
    TRY(valid(ctx,s)); if(port<0||port>65535) return y1_rt_error(ctx,Y1_ERROR_RANGE,"port out of range");
    char *name; TRY(y1_rt_os_text(ctx,host,&name)); char service[8]; snprintf(service,sizeof(service),"%d",(int)port);
    struct addrinfo hints={0},*addresses=NULL; hints.ai_family=s->family; hints.ai_socktype=s->kind; hints.ai_flags=binding?AI_PASSIVE:0;
    int code=getaddrinfo(host.size?name:NULL,service,&hints,&addresses); y1_free(ctx,name); *out=false;
    if(!code) {
        for(struct addrinfo *p=addresses;p&&!*out;p=p->ai_next)
            *out=(binding?bind(s->value,p->ai_addr,(SocketLength)p->ai_addrlen):connect(s->value,p->ai_addr,(SocketLength)p->ai_addrlen))==0;
        freeaddrinfo(addresses);
    }
    return Y1_OK;
}
Y1Status y1_socket_bind(Y1Context *ctx,Y1Socket *s,Y1String host,int32_t port,bool *out) {return address_operation(ctx,s,host,port,true,out);}
Y1Status y1_socket_connect(Y1Context *ctx,Y1Socket *s,Y1String host,int32_t port,bool *out) {return address_operation(ctx,s,host,port,false,out);}
Y1Status y1_socket_listen(Y1Context *ctx,Y1Socket *s,int32_t backlog,bool *out) {TRY(valid(ctx,s)); *out=listen(s->value,backlog)==0; return Y1_OK;}
Y1Status y1_socket_accept(Y1Context *ctx,Y1Socket *s,Y1Socket **out) {TRY(valid(ctx,s)); return wrap(ctx,accept(s->value,NULL,NULL),s->family,s->kind,out);}
Y1Status y1_socket_send(Y1Context *ctx,Y1Socket *s,Y1Bytes data,int32_t flags,int32_t *out) {
    TRY(valid(ctx,s)); if(data.size>INT32_MAX) return y1_rt_error(ctx,Y1_ERROR_RANGE,"socket send size outside i32");
#ifndef _WIN32
    flags|=MSG_NOSIGNAL;
#endif
    int n=(int)send(s->value,data.size?(const char *)data.data:"",(int)data.size,flags);
    if(n==SOCKET_ERROR) return y1_rt_error(ctx,Y1_ERROR_IO,"socket send failed"); *out=n; return Y1_OK;
}
Y1Status y1_socket_recv(Y1Context *ctx,Y1Socket *s,int32_t count,int32_t flags,Y1Bytes *out) {
    TRY(valid(ctx,s)); if(count<0) return y1_rt_error(ctx,Y1_ERROR_RANGE,"negative receive size");
    char *data=y1_alloc(ctx,(size_t)count+1); if(!data) return Y1_ERROR_MEMORY;
    int n=(int)recv(s->value,data,count,flags);
    if(n==SOCKET_ERROR) {y1_free(ctx,data); return y1_rt_error(ctx,Y1_ERROR_IO,"socket receive failed");}
    *out=(Y1Bytes){(const unsigned char *)data,(size_t)n}; return Y1_OK;
}
Y1Status y1_socket_shutdown(Y1Context *ctx,Y1Socket *s,int32_t direction,bool *out) {
    TRY(valid(ctx,s)); if(direction<0||direction>2) return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"invalid shutdown direction");
    *out=shutdown(s->value,direction)==0; return Y1_OK;
}
static Y1Status socket_name(Y1Context *ctx,Y1Socket *s,bool peer,Y1String *out,int32_t *port) {
    TRY(valid(ctx,s)); struct sockaddr_storage address; SocketLength n=sizeof(address);
    if(peer?getpeername(s->value,(struct sockaddr *)&address,&n):getsockname(s->value,(struct sockaddr *)&address,&n))
        return y1_rt_error(ctx,Y1_ERROR_IO,"cannot query socket address");
    char host[NI_MAXHOST],service[NI_MAXSERV];
    if(getnameinfo((struct sockaddr *)&address,n,host,sizeof(host),service,sizeof(service),NI_NUMERICHOST|NI_NUMERICSERV))
        return y1_rt_error(ctx,Y1_ERROR_IO,"cannot format socket address");
    TRY(y1_rt_copy(ctx,(Y1String){host,strlen(host)},out)); *port=(int32_t)strtol(service,NULL,10); return Y1_OK;
}
Y1Status y1_socket_getpeername(Y1Context *ctx,Y1Socket *s,Y1String *out,int32_t *port) {return socket_name(ctx,s,true,out,port);}
Y1Status y1_socket_getsockname(Y1Context *ctx,Y1Socket *s,Y1String *out,int32_t *port) {return socket_name(ctx,s,false,out,port);}
static Y1Status socket_option(Y1Context *ctx,Y1Socket *s,Y1String option,bool setting,int32_t *value,bool *out) {
    TRY(valid(ctx,s)); char *name; TRY(y1_rt_os_text(ctx,option,&name)); int level=SOL_SOCKET,key=0;
    if(!strcmp(name,"reuseaddr")) key=SO_REUSEADDR;
    else if(!strcmp(name,"keepalive")) key=SO_KEEPALIVE;
    else if(!strcmp(name,"broadcast")) key=SO_BROADCAST;
    else if(!strcmp(name,"recv_timeout_ms")) key=SO_RCVTIMEO;
    else if(!strcmp(name,"send_timeout_ms")) key=SO_SNDTIMEO;
    else if(!strcmp(name,"nodelay")) {key=TCP_NODELAY;level=IPPROTO_TCP;}
    y1_free(ctx,name); if(!key) return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"unsupported socket option");
    if(setting&&(key==SO_RCVTIMEO||key==SO_SNDTIMEO)&&*value<0) return y1_rt_error(ctx,Y1_ERROR_RANGE,"negative socket timeout");
#ifndef _WIN32
    if(key==SO_RCVTIMEO||key==SO_SNDTIMEO) {
        struct timeval timeout={0};
        if(setting) {timeout.tv_sec=*value/1000; timeout.tv_usec=(*value%1000)*1000; *out=setsockopt(s->value,level,key,&timeout,sizeof(timeout))==0;}
        else {
            socklen_t n=sizeof(timeout); if(getsockopt(s->value,level,key,&timeout,&n)) return y1_rt_error(ctx,Y1_ERROR_IO,"cannot get socket option");
            int64_t ms=(int64_t)timeout.tv_sec*1000+timeout.tv_usec/1000;
            if(ms>INT32_MAX) return y1_rt_error(ctx,Y1_ERROR_RANGE,"socket timeout outside i32"); *value=(int32_t)ms;
        }
        return Y1_OK;
    }
#endif
    int v=*value;
    if(setting) *out=setsockopt(s->value,level,key,(const char *)&v,sizeof(v))==0;
    else {SocketLength n=sizeof(v); if(getsockopt(s->value,level,key,(char *)&v,&n)) return y1_rt_error(ctx,Y1_ERROR_IO,"cannot get socket option"); *value=v;}
    return Y1_OK;
}
Y1Status y1_socket_setsockopt(Y1Context *ctx,Y1Socket *s,Y1String option,int32_t value,bool *out) {return socket_option(ctx,s,option,true,&value,out);}
Y1Status y1_socket_getsockopt(Y1Context *ctx,Y1Socket *s,Y1String option,int32_t *out) {int32_t value=0; bool ignored; TRY(socket_option(ctx,s,option,false,&value,&ignored)); *out=value; return Y1_OK;}
Y1Status y1_socket_select(Y1Context *ctx,Y1Sockets readers,Y1Sockets writers,int32_t ms,Y1Sockets *read_ready,Y1Sockets *write_ready) {
    TRY(start(ctx)); if(readers.size>FD_SETSIZE||writers.size>FD_SETSIZE) return y1_rt_error(ctx,Y1_ERROR_RANGE,"socket set too large");
    if(ms< -1) return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"invalid select timeout");
    fd_set reads,writes; FD_ZERO(&reads); FD_ZERO(&writes); int highest=-1; Y1Sockets sets[]={readers,writers};
    for(int side=0;side<2;++side) for(size_t i=0;i<sets[side].size;++i) {
        Y1Socket *s=sets[side].data[i]; TRY(valid(ctx,s));
#ifndef _WIN32
        if(s->value<0||s->value>=FD_SETSIZE) return y1_rt_error(ctx,Y1_ERROR_RANGE,"socket descriptor exceeds select limit");
#endif
        FD_SET(s->value,side?&writes:&reads); if((int)s->value>highest) highest=(int)s->value;
    }
    struct timeval timeout={(long)(ms/1000),(long)((ms%1000)*1000)};
    if(!readers.size&&!writers.size) {
#ifdef _WIN32
        if(ms<0) Sleep(INFINITE); else Sleep((DWORD)ms);
#else
        if(select(0,NULL,NULL,NULL,ms<0?NULL:&timeout)<0) return y1_rt_error(ctx,Y1_ERROR_IO,"socket select failed");
#endif
    } else if(select(highest+1,&reads,&writes,NULL,ms<0?NULL:&timeout)==SOCKET_ERROR) return y1_rt_error(ctx,Y1_ERROR_IO,"socket select failed");
    Y1Socket **a=y1_alloc(ctx,readers.size*sizeof(*a)),**b=y1_alloc(ctx,writers.size*sizeof(*b));
    if(!a||!b) {y1_free(ctx,a);y1_free(ctx,b);return Y1_ERROR_MEMORY;}
    size_t nr=0,nw=0;
    for(size_t i=0;i<readers.size;++i) if(FD_ISSET(readers.data[i]->value,&reads)) a[nr++]=readers.data[i];
    for(size_t i=0;i<writers.size;++i) if(FD_ISSET(writers.data[i]->value,&writes)) b[nw++]=writers.data[i];
    *read_ready=(Y1Sockets){a,nr}; *write_ready=(Y1Sockets){b,nw}; return Y1_OK;
}
