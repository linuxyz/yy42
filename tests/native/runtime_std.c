#include "y1_std.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif
#define S(text) ((Y1String){text,sizeof(text)-1})
static int checks;
#define REQUIRE(test) do {++checks; if(!(test)) {fprintf(stderr,"std check %d failed: %s (%s)\n",__LINE__,#test,y1_error(ctx)); goto fail;}} while(0)
typedef struct {char text[32]; size_t size; bool error;} Capture;
static Y1Status write_capture(void *user,Y1Context *ctx,bool error,Y1String text) {
    Capture *c=user; if(text.size>sizeof(c->text)-c->size) return y1_error_set(ctx,Y1_ERROR_IO,"capture overflow");
    if(text.size) {memcpy(c->text+c->size,text.data,text.size);} c->size+=text.size;c->error=error; return Y1_OK;
}
static Y1Status read_capture(void *user,Y1Context *ctx,Y1String *text,bool *more) {
    (void)user; char *out=y1_alloc(ctx,3); if(!out) return Y1_ERROR_MEMORY;
    memcpy(out,"ok",3); *text=(Y1String){out,2};*more=true;return Y1_OK;
}
static void free_process(Y1Context *ctx,Y1ProcessResult result) {y1_free(ctx,(void *)result.output.data);y1_free(ctx,(void *)result.error.data);}
int main(int argc,char **argv) {
    if(argc>1&&!strncmp(argv[1],"--child",7)) {
#ifdef _WIN32
        _setmode(0,_O_BINARY);_setmode(1,_O_BINARY);_setmode(2,_O_BINARY);
#endif
        if(!strcmp(argv[1],"--child-bad")) {fputc(255,stdout);return 0;}
        if(!strcmp(argv[1],"--child-ignore")) return 0;
        int ch;while((ch=fgetc(stdin))!=EOF) fputc(ch,stdout);
        fputs("err",stderr);return 7;
    }
    if(argc!=2) return 2;
    Y1Context *ctx=y1_context_create(NULL);if(!ctx) return 1;
    bool ok,more;uint32_t ch;Y1String text;int32_t n;uint64_t pid;
    REQUIRE(y1_chr(ctx,y1_int(0x1f600),&ch)==Y1_OK&&ch==0x1f600);
    REQUIRE(y1_chr(ctx,y1_int(0xd800),&ch)==Y1_ERROR_RANGE);
    REQUIRE(y1_ord_char(ctx,0x110000,&ch)==Y1_ERROR_RANGE);
    REQUIRE(y1_ord_str(ctx,S("\0x"),&ch)==Y1_OK&&ch==0);
    REQUIRE(y1_ord_str(ctx,S(""),&ch)==Y1_ERROR_RANGE);
    REQUIRE(y1_sprintf_i64(ctx,S("%04d"),7,&text)==Y1_OK&&text.size==4&&!memcmp(text.data,"0007",4));y1_free(ctx,(void *)text.data);
    REQUIRE(y1_sprintf_i64(ctx,S("[%01000d] %%"),7,&text)==Y1_OK&&text.size==1004&&
            !memcmp(text.data,"[000",4)&&!memcmp(text.data+1000,"7] %",5));y1_free(ctx,(void *)text.data);
    REQUIRE(y1_sprintf_str(ctx,S("[%s]"),S("x"),&text)==Y1_OK&&text.size==3);y1_free(ctx,(void *)text.data);
    REQUIRE(y1_sprintf_f64(ctx,S("%.2f"),1.25,&text)==Y1_OK&&!memcmp(text.data,"1.25",4));y1_free(ctx,(void *)text.data);
    REQUIRE(y1_sprintf_char(ctx,S("%c"),0x1f600,&text)==Y1_OK&&text.size==4);y1_free(ctx,(void *)text.data);
    REQUIRE(y1_sprintf_i64(ctx,S("plain %%"),1,&text)==Y1_OK&&text.size==7);y1_free(ctx,(void *)text.data);
    REQUIRE(y1_sprintf_i64(ctx,S("%d%d"),1,&text)!=Y1_OK);
    REQUIRE(y1_sprintf_i64(ctx,S("%n"),1,&text)!=Y1_OK);
    REQUIRE(y1_sprintf_f64(ctx,S("%.100001f"),1,&text)!=Y1_OK);
    Capture capture={0};Y1Streams streams={&capture,read_capture,write_capture};y1_context_set_streams(ctx,&streams);
    REQUIRE(y1_io_out(ctx,S("a\0b"))==Y1_OK&&capture.size==3&&!capture.error);
    REQUIRE(y1_io_err_i32(ctx,-12)==Y1_OK&&capture.size==6&&capture.error);
    REQUIRE(y1_io_in(ctx,&text,&more)==Y1_OK&&more&&text.size==2);y1_free(ctx,(void *)text.data);
    y1_context_set_streams(ctx,NULL);
    REQUIRE(y1_assert(ctx,false,S("message"))!=Y1_OK&&!strcmp(y1_error(ctx),"message"));
    REQUIRE(y1_assert(ctx,true,S(""))==Y1_OK);
    Y1String arguments[]={S("one"),S("two")};Y1Strings args;
    REQUIRE(y1_context_set_args(ctx,(Y1Strings){arguments,2})==Y1_OK);
    REQUIRE(y1_process_args(ctx,&args)==Y1_OK&&args.size==2&&!memcmp(args.data[1].data,"two",3));
    REQUIRE(y1_context_set_args(ctx,(Y1Strings){NULL,0})==Y1_OK);
    REQUIRE(y1_process_is_terminal(ctx,3,&ok)==Y1_ERROR_ARGUMENT);
    REQUIRE(y1_process_pid(ctx,&pid)==Y1_OK&&pid>0);
    REQUIRE(y1_process_env(ctx,S("Y1_TEST_NONEXISTENT_VARIABLE_5FA2"),&text,&ok)==Y1_OK&&!ok);y1_free(ctx,(void *)text.data);
    Y1String root={argv[1],strlen(argv[1])},dir,path,renamed,link_path;
    REQUIRE(y1_fs_mkdir(ctx,root,&ok)==Y1_OK&&ok);
    REQUIRE(y1_fs_join(ctx,root,S("\xe6\xb5\x8b\xe8\xaf\x95"),&dir)==Y1_OK);
    REQUIRE(y1_fs_mkdir(ctx,dir,&ok)==Y1_OK&&ok);
    REQUIRE(y1_fs_join(ctx,dir,S("one.txt"),&path)==Y1_OK);
    REQUIRE(y1_fs_join(ctx,dir,S("two.txt"),&renamed)==Y1_OK);
    REQUIRE(y1_fs_join(ctx,dir,S("hard.txt"),&link_path)==Y1_OK);
    Y1File *file;size_t written;
    REQUIRE(y1_file_open(ctx,path,S("w"),&file)==Y1_OK&&file);
    REQUIRE(y1_file_write(ctx,file,NULL,0,&written)==Y1_OK&&written==0);
    REQUIRE(y1_file_write(ctx,file,"12345",5,&written)==Y1_OK&&written==5);
    REQUIRE(y1_file_close(ctx,file,&ok)==Y1_OK&&ok);
    Y1Stat info;REQUIRE(y1_fs_stat(ctx,path,&info)==Y1_OK&&info.exists&&info.file&&info.size==5);
    REQUIRE(y1_fs_truncate(ctx,path,2,&ok)==Y1_OK&&ok);
    REQUIRE(y1_fs_lstat(ctx,path,&info)==Y1_OK&&info.size==2);
    REQUIRE(y1_fs_extension(ctx,path,&text)==Y1_OK&&text.size==4&&!memcmp(text.data,".txt",4));y1_free(ctx,(void *)text.data);
    REQUIRE(y1_fs_parent(ctx,path,&text)==Y1_OK&&text.size==dir.size);y1_free(ctx,(void *)text.data);
    REQUIRE(y1_fs_filename(ctx,path,&text)==Y1_OK&&text.size==7);y1_free(ctx,(void *)text.data);
    REQUIRE(y1_fs_canonical(ctx,path,&text)==Y1_OK);y1_free(ctx,(void *)text.data);
    REQUIRE(y1_fs_absolute(ctx,path,&text)==Y1_OK);REQUIRE(y1_fs_is_absolute(ctx,text,&ok)==Y1_OK&&ok);y1_free(ctx,(void *)text.data);
    REQUIRE(y1_fs_rename(ctx,path,renamed,&ok)==Y1_OK&&ok);
    REQUIRE(y1_fs_link(ctx,renamed,link_path,&ok)==Y1_OK&&ok);
    Y1Directory *directory;REQUIRE(y1_dir_open(ctx,dir,&directory)==Y1_OK&&directory);
    REQUIRE(y1_dir_read(ctx,directory,&text,&more)==Y1_OK&&more&&!strcmp(text.data,"hard.txt"));y1_free(ctx,(void *)text.data);
    REQUIRE(y1_dir_tell(ctx,directory,&n)==Y1_OK&&n==1);
    REQUIRE(y1_dir_seek(ctx,directory,20)==Y1_ERROR_RANGE);
    REQUIRE(y1_dir_seek(ctx,directory,2)==Y1_OK);
    REQUIRE(y1_dir_read(ctx,directory,&text,&more)==Y1_OK&&!more);y1_free(ctx,(void *)text.data);
    REQUIRE(y1_dir_rewind(ctx,directory)==Y1_OK);
    REQUIRE(y1_resource_close(ctx,(Y1Resource *)directory,&ok)==Y1_OK&&ok);
    REQUIRE(y1_dir_close(ctx,directory,&ok)==Y1_OK&&!ok);
    REQUIRE(y1_dir_rewind(ctx,directory)==Y1_ERROR_ARGUMENT);
    Y1String pattern;REQUIRE(y1_fs_join(ctx,dir,S("*.txt"),&pattern)==Y1_OK);
    REQUIRE(y1_fs_glob(ctx,pattern,&args)==Y1_OK&&args.size==2);
    for(size_t i=0;i<args.size;++i) {y1_free(ctx,(void *)args.data[i].data);}
    y1_free(ctx,(void *)args.data);
    REQUIRE(y1_fs_unlink(ctx,link_path,&ok)==Y1_OK&&ok);
    REQUIRE(y1_fs_unlink(ctx,renamed,&ok)==Y1_OK&&ok);
    REQUIRE(y1_fs_rmdir(ctx,dir,&ok)==Y1_OK&&ok);
    REQUIRE(y1_fs_rmdir(ctx,root,&ok)==Y1_OK&&ok);
    Y1String executable={argv[0],strlen(argv[0])};Y1String command[]={executable,S("--child")};Y1ProcessResult result;
    REQUIRE(y1_process_run_bytes(ctx,(Y1Strings){command,2},(Y1Bytes){(const unsigned char *)"a\0b",3},S(""),&result)==Y1_OK);
    REQUIRE(result.code==7&&result.output.size==3&&!memcmp(result.output.data,"a\0b",3)&&result.error.size==3);free_process(ctx,result);
    REQUIRE(y1_process_run(ctx,(Y1Strings){command,2},S("text"),S(""),&result)==Y1_OK&&result.output.size==4);free_process(ctx,result);
    command[1]=S("--child-bad");REQUIRE(y1_process_run(ctx,(Y1Strings){command,2},S(""),S(""),&result)==Y1_ERROR_UTF8);
    command[1]=S("--child-ignore");unsigned char *big=y1_alloc(ctx,1048576);REQUIRE(big!=NULL);
    REQUIRE(y1_process_run_bytes(ctx,(Y1Strings){command,2},(Y1Bytes){big,1048576},S(""),&result)==Y1_OK&&result.code==0);free_process(ctx,result);y1_free(ctx,big);
    REQUIRE(y1_process_run(ctx,(Y1Strings){NULL,0},S(""),S(""),&result)==Y1_ERROR_ARGUMENT);
    Y1Socket *a,*b;REQUIRE(y1_socket_pair(ctx,&a,&b)==Y1_OK&&a&&b);
    Y1Context *other=y1_context_create(NULL);REQUIRE(other!=NULL);
    REQUIRE(y1_socket_shutdown(other,a,2,&ok)==Y1_ERROR_ARGUMENT);y1_context_destroy(other);
    REQUIRE(y1_socket_setsockopt(ctx,a,S("nodelay"),1,&ok)==Y1_OK&&ok);
    REQUIRE(y1_socket_getsockopt(ctx,a,S("nodelay"),&n)==Y1_OK&&n!=0);
    REQUIRE(y1_socket_getsockname(ctx,a,&text,&n)==Y1_OK&&n>0);y1_free(ctx,(void *)text.data);
    REQUIRE(y1_socket_getpeername(ctx,b,&text,&n)==Y1_OK&&n>0);y1_free(ctx,(void *)text.data);
    REQUIRE(y1_socket_send(ctx,a,(Y1Bytes){NULL,0},0,&n)==Y1_OK&&n==0);
    REQUIRE(y1_socket_send(ctx,a,(Y1Bytes){(const unsigned char *)"x\0y",3},0,&n)==Y1_OK&&n==3);
    Y1Socket *readers[]={b,b};Y1Sockets ready,writers;
    REQUIRE(y1_socket_select(ctx,(Y1Sockets){readers,2},(Y1Sockets){NULL,0},1000,&ready,&writers)==Y1_OK&&ready.size==2&&ready.data[0]==b&&ready.data[1]==b);
    y1_free(ctx,(void *)ready.data);y1_free(ctx,(void *)writers.data);
    Y1Bytes data;REQUIRE(y1_socket_recv(ctx,b,3,0,&data)==Y1_OK&&data.size==3&&!memcmp(data.data,"x\0y",3));y1_free(ctx,(void *)data.data);
    REQUIRE(y1_socket_recv(ctx,b,-1,0,&data)==Y1_ERROR_RANGE);
    REQUIRE(y1_socket_setsockopt(ctx,a,S("recv_timeout_ms"),-1,&ok)==Y1_ERROR_RANGE);
    REQUIRE(y1_socket_shutdown(ctx,a,3,&ok)==Y1_ERROR_ARGUMENT);
    REQUIRE(y1_resource_close(ctx,(Y1Resource *)a,&ok)==Y1_OK&&ok);
    REQUIRE(y1_socket_close(ctx,a,&ok)==Y1_OK&&!ok);
    REQUIRE(y1_socket_send(ctx,a,(Y1Bytes){NULL,0},0,&n)==Y1_ERROR_ARGUMENT);
    REQUIRE(y1_socket_close(ctx,b,&ok)==Y1_OK&&ok);
    REQUIRE(y1_socket_open(ctx,S("ipv4"),S("tcp"),&a)==Y1_OK&&a);
    REQUIRE(y1_socket_setsockopt(ctx,a,S("reuseaddr"),1,&ok)==Y1_OK&&ok);
    REQUIRE(y1_socket_bind(ctx,a,S("127.0.0.1"),0,&ok)==Y1_OK&&ok);
    REQUIRE(y1_socket_listen(ctx,a,1,&ok)==Y1_OK&&ok);
    REQUIRE(y1_socket_getsockname(ctx,a,&text,&n)==Y1_OK&&n>0);y1_free(ctx,(void *)text.data);
    REQUIRE(y1_socket_open(ctx,S("ipv4"),S("tcp"),&b)==Y1_OK&&b);
    REQUIRE(y1_socket_connect(ctx,b,S("127.0.0.1"),n,&ok)==Y1_OK&&ok);
    Y1Socket *accepted;REQUIRE(y1_socket_accept(ctx,a,&accepted)==Y1_OK&&accepted);
    /* Leave open sockets for context teardown, after earlier explicit closes. */
    y1_context_destroy(ctx);printf("%d standalone standard-library checks passed\n",checks);return 0;
fail:
    y1_context_destroy(ctx);return 1;
}
