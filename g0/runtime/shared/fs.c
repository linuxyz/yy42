#include "internal.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>
#include <errno.h>
#include <sys/stat.h>
#include <fcntl.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <direct.h>
#define SEPARATOR(ch) ((ch)=='/'||(ch)=='\\')
#else
#include <unistd.h>
#include <dirent.h>
#include <glob.h>
#define SEPARATOR(ch) ((ch)=='/')
#endif
#define TRY(call) do {Y1Status _status=(call); if(_status) return _status;} while(0)
typedef struct {Y1String *data; size_t size,capacity;} Strings;
static void dispose(Y1Context *ctx,Strings *list) {
    for(size_t i=0;i<list->size;++i) y1_free(ctx,(void *)list->data[i].data);
    y1_free(ctx,list->data); *list=(Strings){0};
}
static Y1Status push(Y1Context *ctx,Strings *list,Y1String text) {
    if(list->size==list->capacity) {
        size_t cap=list->capacity?list->capacity*2:16;
        if(cap<list->capacity||cap>SIZE_MAX/sizeof(Y1String)) return y1_rt_error(ctx,Y1_ERROR_MEMORY,"allocation overflow");
        Y1String *next=y1_alloc(ctx,cap*sizeof(*next)); if(!next) return Y1_ERROR_MEMORY;
        if(list->size) memcpy(next,list->data,list->size*sizeof(*next));
        y1_free(ctx,list->data); list->data=next; list->capacity=cap;
    }
    TRY(y1_rt_validate(ctx,text));
    TRY(y1_rt_copy(ctx,text,list->data+list->size)); ++list->size; return Y1_OK;
}
static int compare(const void *a,const void *b) {return strcmp(((const Y1String *)a)->data,((const Y1String *)b)->data);}
struct Y1Directory {Y1Resource resource; Strings names; size_t cursor;};
static bool close_directory(Y1Resource *resource) {
    Y1Directory *dir=(Y1Directory *)resource; dispose(resource->owner,&dir->names); return true;
}
Y1Status y1_dir_open(Y1Context *ctx,Y1String path,Y1Directory **out) {
    Strings names={0}; Y1Status status=Y1_OK; *out=NULL;
#ifdef _WIN32
    wchar_t *wide; TRY(y1_rt_wide(ctx,path,&wide));
    DWORD attr=GetFileAttributesW(wide); y1_free(ctx,wide);
    if(attr==INVALID_FILE_ATTRIBUTES||!(attr&FILE_ATTRIBUTE_DIRECTORY)) return Y1_OK;
    Y1String pattern; TRY(y1_fs_join(ctx,path,(Y1String){"*",1},&pattern));
    status=y1_rt_wide(ctx,pattern,&wide); y1_free(ctx,(void *)pattern.data); if(status) return status;
    WIN32_FIND_DATAW data; HANDLE raw=FindFirstFileW(wide,&data); y1_free(ctx,wide);
    if(raw!=INVALID_HANDLE_VALUE) {
        do {
            if(!wcscmp(data.cFileName,L".")||!wcscmp(data.cFileName,L"..")) continue;
            Y1String text; status=y1_rt_narrow(ctx,data.cFileName,&text); if(status) break;
            status=push(ctx,&names,text); y1_free(ctx,(void *)text.data); if(status) break;
        } while(FindNextFileW(raw,&data));
        if(!status&&GetLastError()!=ERROR_NO_MORE_FILES) status=y1_rt_error(ctx,Y1_ERROR_IO,"directory read failed");
        FindClose(raw);
    } else if(GetLastError()!=ERROR_FILE_NOT_FOUND) return Y1_OK;
#else
    char *name; TRY(y1_rt_os_text(ctx,path,&name)); DIR *raw=opendir(name); y1_free(ctx,name);
    if(!raw) return Y1_OK;
    struct dirent *entry;
    for(;;) {
        errno=0; entry=readdir(raw);
        if(!entry) {if(errno) status=y1_rt_error(ctx,Y1_ERROR_IO,"directory read failed"); break;}
        if(!strcmp(entry->d_name,".")||!strcmp(entry->d_name,"..")) continue;
        status=push(ctx,&names,(Y1String){entry->d_name,strlen(entry->d_name)}); if(status) break;
    }
    closedir(raw);
#endif
    if(status) {dispose(ctx,&names); return status;}
    Y1Directory *dir=y1_alloc(ctx,sizeof(*dir)); if(!dir) {dispose(ctx,&names); return Y1_ERROR_MEMORY;}
    if(names.size>1) qsort(names.data,names.size,sizeof(*names.data),compare);
    dir->names=names; y1_rt_resource_init(ctx,&dir->resource,Y1_RESOURCE_DIRECTORY,close_directory); *out=dir; return Y1_OK;
}
Y1Status y1_dir_close(Y1Context *ctx,Y1Directory *dir,bool *out) {
    TRY(y1_rt_resource_check(ctx,(Y1Resource *)dir,Y1_RESOURCE_DIRECTORY,true)); return y1_resource_close(ctx,(Y1Resource *)dir,out);
}
Y1Status y1_dir_read(Y1Context *ctx,Y1Directory *dir,Y1String *out,bool *more) {
    TRY(y1_rt_resource_check(ctx,(Y1Resource *)dir,Y1_RESOURCE_DIRECTORY,false));
    bool has=dir->cursor<dir->names.size;
    TRY(y1_rt_copy(ctx,has?dir->names.data[dir->cursor]:(Y1String){"",0},out));
    if(has) ++dir->cursor; *more=has; return Y1_OK;
}
Y1Status y1_dir_rewind(Y1Context *ctx,Y1Directory *dir) {
    TRY(y1_rt_resource_check(ctx,(Y1Resource *)dir,Y1_RESOURCE_DIRECTORY,false)); dir->cursor=0; return Y1_OK;
}
Y1Status y1_dir_seek(Y1Context *ctx,Y1Directory *dir,int32_t position) {
    TRY(y1_rt_resource_check(ctx,(Y1Resource *)dir,Y1_RESOURCE_DIRECTORY,false));
    if(position<0||(size_t)position>dir->names.size) return y1_rt_error(ctx,Y1_ERROR_RANGE,"directory position out of bounds");
    dir->cursor=(size_t)position; return Y1_OK;
}
Y1Status y1_dir_tell(Y1Context *ctx,Y1Directory *dir,int32_t *out) {
    TRY(y1_rt_resource_check(ctx,(Y1Resource *)dir,Y1_RESOURCE_DIRECTORY,false));
    if(dir->cursor>INT32_MAX) return y1_rt_error(ctx,Y1_ERROR_RANGE,"directory position overflow");
    *out=(int32_t)dir->cursor; return Y1_OK;
}
Y1Status y1_fs_is_absolute(Y1Context *ctx,Y1String path,bool *out) {
    char *name; TRY(y1_rt_os_text(ctx,path,&name));
#ifdef _WIN32
    *out=(path.size>2&&name[1]==':'&&SEPARATOR(name[2]))||(path.size>1&&SEPARATOR(name[0])&&SEPARATOR(name[1]));
#else
    *out=path.size&&name[0]=='/';
#endif
    y1_free(ctx,name); return Y1_OK;
}
Y1Status y1_fs_join(Y1Context *ctx,Y1String lhs,Y1String rhs,Y1String *out) {
    char *a,*b; TRY(y1_rt_os_text(ctx,lhs,&a)); Y1Status status=y1_rt_os_text(ctx,rhs,&b);
    if(status) {y1_free(ctx,a); return status;}
#ifdef _WIN32
    bool absolute=rhs.size>2&&b[1]==':';
#else
    bool absolute=rhs.size&&b[0]=='/';
#endif
    if(absolute) {*out=(Y1String){b,rhs.size}; y1_free(ctx,a); return Y1_OK;}
    size_t sep=lhs.size&&!SEPARATOR(a[lhs.size-1])?1:0;
    if(rhs.size>SIZE_MAX-lhs.size-sep-1) {y1_free(ctx,a); y1_free(ctx,b); return y1_rt_error(ctx,Y1_ERROR_MEMORY,"allocation overflow");}
    size_t n=lhs.size+sep+rhs.size; char *s=y1_alloc(ctx,n+1);
    if(s) {memcpy(s,a,lhs.size); if(sep) s[lhs.size]='/'; memcpy(s+lhs.size+sep,b,rhs.size); *out=(Y1String){s,n};}
    y1_free(ctx,a); y1_free(ctx,b); return s?Y1_OK:Y1_ERROR_MEMORY;
}
static Y1Status component(Y1Context *ctx,Y1String path,int kind,Y1String *out) {
    char *s; TRY(y1_rt_os_text(ctx,path,&s)); size_t start=0,last=0; bool slash=false;
    for(size_t i=0;i<path.size;++i) if(SEPARATOR(s[i])) {last=i;start=i+1;slash=true;}
    size_t offset=start,n=path.size-start;
    if(kind==0) {
        offset=0; n=slash?last:0;
#ifndef _WIN32
        if(slash&&last==0) n=1;
#endif
    } else if(kind==2) {
        size_t dot=path.size; for(size_t i=start;i<path.size;++i) if(s[i]=='.') dot=i;
        if(dot==start) dot=path.size;
#ifndef _WIN32
        if(path.size-start==2&&!memcmp(s+start,"..",2)) dot=path.size;
#endif
        offset=dot; n=path.size-dot;
    }
    Y1Status status=y1_rt_copy(ctx,(Y1String){s+offset,n},out); y1_free(ctx,s); return status;
}
Y1Status y1_fs_parent(Y1Context *ctx,Y1String path,Y1String *out) {return component(ctx,path,0,out);}
Y1Status y1_fs_filename(Y1Context *ctx,Y1String path,Y1String *out) {return component(ctx,path,1,out);}
Y1Status y1_fs_extension(Y1Context *ctx,Y1String path,Y1String *out) {return component(ctx,path,2,out);}
Y1Status y1_fs_cwd(Y1Context *ctx,Y1String *out) {
#ifdef _WIN32
    wchar_t path[32768]; DWORD n=GetCurrentDirectoryW(32768,path);
    if(!n||n>=32768) return y1_rt_error(ctx,Y1_ERROR_IO,"cannot get current directory");
    return y1_rt_narrow(ctx,path,out);
#else
    char *path=getcwd(NULL,0); if(!path) return y1_rt_error(ctx,Y1_ERROR_IO,"cannot get current directory");
    Y1String text={path,strlen(path)}; Y1Status status=y1_rt_validate(ctx,text); if(!status) status=y1_rt_copy(ctx,text,out); free(path); return status;
#endif
}
Y1Status y1_fs_absolute(Y1Context *ctx,Y1String path,Y1String *out) {
#ifdef _WIN32
    wchar_t *name; TRY(y1_rt_wide(ctx,path,&name)); wchar_t result[32768]; DWORD n=GetFullPathNameW(name,32768,result,NULL); y1_free(ctx,name);
    if(!n||n>=32768) return y1_rt_error(ctx,Y1_ERROR_IO,"cannot resolve path"); return y1_rt_narrow(ctx,result,out);
#else
    bool absolute; TRY(y1_fs_is_absolute(ctx,path,&absolute)); Y1String input;
    if(absolute) TRY(y1_rt_copy(ctx,path,&input));
    else {Y1String cwd; TRY(y1_fs_cwd(ctx,&cwd)); Y1Status status=y1_fs_join(ctx,cwd,path,&input); y1_free(ctx,(void *)cwd.data); if(status) return status;}
    if(input.size>SIZE_MAX/sizeof(size_t)-1) {y1_free(ctx,(void *)input.data); return y1_rt_error(ctx,Y1_ERROR_MEMORY,"allocation overflow");}
    char *s=y1_alloc(ctx,input.size+2); size_t *positions=y1_alloc(ctx,(input.size+1)*sizeof(*positions));
    if(!s||!positions) {y1_free(ctx,s); y1_free(ctx,positions); y1_free(ctx,(void *)input.data); return Y1_ERROR_MEMORY;}
    size_t at=0,n=1,count=0; s[0]='/';
    while(at<input.size) {
        while(at<input.size&&input.data[at]=='/') ++at; size_t start=at;
        while(at<input.size&&input.data[at]!='/') ++at; size_t len=at-start;
        if(!len||(len==1&&input.data[start]=='.')) continue;
        if(len==2&&!memcmp(input.data+start,"..",2)) {if(count) n=positions[--count]; continue;}
        positions[count++]=n; if(n>1) s[n++]='/'; memcpy(s+n,input.data+start,len); n+=len;
    }
    s[n]=0; *out=(Y1String){s,n}; y1_free(ctx,positions); y1_free(ctx,(void *)input.data); return Y1_OK;
#endif
}
Y1Status y1_fs_canonical(Y1Context *ctx,Y1String path,Y1String *out) {
#ifdef _WIN32
    Y1String result; TRY(y1_fs_absolute(ctx,path,&result)); bool exists; Y1Status status=y1_fs_exists(ctx,result,&exists);
    if(!status&&!exists) status=y1_rt_error(ctx,Y1_ERROR_IO,"cannot canonicalize path");
    if(status) y1_free(ctx,(void *)result.data); else *out=result; return status;
#else
    char *name; TRY(y1_rt_os_text(ctx,path,&name)); char *resolved=realpath(name,NULL); y1_free(ctx,name);
    if(!resolved) return y1_rt_error(ctx,Y1_ERROR_IO,"cannot canonicalize path");
    Y1String text={resolved,strlen(resolved)}; Y1Status status=y1_rt_validate(ctx,text); if(!status) status=y1_rt_copy(ctx,text,out); free(resolved); return status;
#endif
}
static Y1Status stat_path(Y1Context *ctx,Y1String path,bool link,Y1Stat *out) {
#ifdef _WIN32
    (void)link; wchar_t *name; TRY(y1_rt_wide(ctx,path,&name)); struct _stat64 s; bool ok=_wstat64(name,&s)==0; y1_free(ctx,name);
    *out=(Y1Stat){ok,ok?s.st_size:0,ok&&(s.st_mode&_S_IFREG)!=0,ok&&(s.st_mode&_S_IFDIR)!=0};
#else
    char *name; TRY(y1_rt_os_text(ctx,path,&name)); struct stat s; bool ok=(link?lstat(name,&s):stat(name,&s))==0; y1_free(ctx,name);
    *out=(Y1Stat){ok,ok?(int64_t)s.st_size:0,ok&&S_ISREG(s.st_mode),ok&&S_ISDIR(s.st_mode)};
#endif
    return Y1_OK;
}
Y1Status y1_fs_stat(Y1Context *ctx,Y1String path,Y1Stat *out) {return stat_path(ctx,path,false,out);}
Y1Status y1_fs_lstat(Y1Context *ctx,Y1String path,Y1Stat *out) {return stat_path(ctx,path,true,out);}
#define STAT_BOOL(name,field) Y1Status y1_fs_##name(Y1Context *ctx,Y1String path,bool *out) {Y1Stat s; TRY(y1_fs_stat(ctx,path,&s)); *out=s.field; return Y1_OK;}
STAT_BOOL(exists,exists)
STAT_BOOL(isfile,file)
STAT_BOOL(isdir,directory)

Y1Status y1_fs_readlink(Y1Context *ctx,Y1String path,Y1String *out) {
#ifdef _WIN32
    wchar_t *name; TRY(y1_rt_wide(ctx,path,&name));
    HANDLE h=CreateFileW(name,0,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,NULL); y1_free(ctx,name);
    if(h==INVALID_HANDLE_VALUE) return y1_rt_error(ctx,Y1_ERROR_IO,"cannot read link");
    wchar_t result[32768]; DWORD n=GetFinalPathNameByHandleW(h,result,32768,FILE_NAME_NORMALIZED); CloseHandle(h);
    if(!n||n>=32768) return y1_rt_error(ctx,Y1_ERROR_IO,"cannot read link");
    return y1_rt_narrow(ctx,wcsncmp(result,L"\\\\?\\",4)?result:result+4,out);
#else
    char *name; TRY(y1_rt_os_text(ctx,path,&name)); size_t capacity=256;
    for(;;) {
        char *buffer=y1_alloc(ctx,capacity+1); if(!buffer) {y1_free(ctx,name); return Y1_ERROR_MEMORY;}
        ssize_t n=readlink(name,buffer,capacity);
        if(n>=0&&(size_t)n<capacity) {
            Y1Status status=y1_rt_validate(ctx,(Y1String){buffer,(size_t)n}); y1_free(ctx,name);
            if(status) y1_free(ctx,buffer); else *out=(Y1String){buffer,(size_t)n}; return status;
        }
        y1_free(ctx,buffer);
        if(n<0||capacity>(SIZE_MAX-1)/2) {y1_free(ctx,name); return y1_rt_error(ctx,Y1_ERROR_IO,"cannot read link");} capacity*=2;
    }
#endif
}
Y1Status y1_fs_glob(Y1Context *ctx,Y1String pattern,Y1Strings *out) {
    Strings list={0}; Y1Status status=Y1_OK;
#ifdef _WIN32
    wchar_t *name; TRY(y1_rt_wide(ctx,pattern,&name)); WIN32_FIND_DATAW data;
    HANDLE raw=FindFirstFileW(name,&data); y1_free(ctx,name);
    if(raw!=INVALID_HANDLE_VALUE) {
        size_t prefix=0; for(size_t i=0;i<pattern.size;++i) if(SEPARATOR(pattern.data[i])) prefix=i+1;
        do {
            if(!wcscmp(data.cFileName,L".")||!wcscmp(data.cFileName,L"..")) continue;
            Y1String base,full; status=y1_rt_narrow(ctx,data.cFileName,&base); if(status) break;
            status=y1_fs_join(ctx,(Y1String){pattern.data,prefix},base,&full); y1_free(ctx,(void *)base.data); if(status) break;
            status=push(ctx,&list,full); y1_free(ctx,(void *)full.data); if(status) break;
        } while(FindNextFileW(raw,&data));
        FindClose(raw);
    }
#else
    char *name; TRY(y1_rt_os_text(ctx,pattern,&name)); glob_t result={0}; int code=glob(name,0,NULL,&result); y1_free(ctx,name);
    if(code&&code!=GLOB_NOMATCH) status=y1_rt_error(ctx,Y1_ERROR_IO,"glob failed");
    if(!status) for(size_t i=0;i<result.gl_pathc;++i) {status=push(ctx,&list,(Y1String){result.gl_pathv[i],strlen(result.gl_pathv[i])}); if(status) break;}
    globfree(&result);
#endif
    if(status) {dispose(ctx,&list); return status;}
    if(list.size>1) qsort(list.data,list.size,sizeof(*list.data),compare); *out=(Y1Strings){list.data,list.size}; return Y1_OK;
}

Y1Status y1_fs_mkdir(Y1Context *ctx,Y1String path,bool *out) {
#ifdef _WIN32
    wchar_t *name; TRY(y1_rt_wide(ctx,path,&name));
    *out=_wmkdir(name)==0; y1_free(ctx,name);
#else
    char *name; TRY(y1_rt_os_text(ctx,path,&name));
    *out=mkdir(name,0777)==0; y1_free(ctx,name);
#endif
    return Y1_OK;
}

Y1Status y1_fs_rmdir(Y1Context *ctx,Y1String path,bool *out) {
#ifdef _WIN32
    wchar_t *name; TRY(y1_rt_wide(ctx,path,&name));
    *out=_wrmdir(name)==0; y1_free(ctx,name);
#else
    char *name; TRY(y1_rt_os_text(ctx,path,&name));
    *out=rmdir(name)==0; y1_free(ctx,name);
#endif
    return Y1_OK;
}

Y1Status y1_fs_unlink(Y1Context *ctx,Y1String path,bool *out) {
#ifdef _WIN32
    wchar_t *name; TRY(y1_rt_wide(ctx,path,&name));
    *out=_wunlink(name)==0; y1_free(ctx,name);
#else
    char *name; TRY(y1_rt_os_text(ctx,path,&name));
    *out=unlink(name)==0; y1_free(ctx,name);
#endif
    return Y1_OK;
}

Y1Status y1_fs_chdir(Y1Context *ctx,Y1String path,bool *out) {
#ifdef _WIN32
    wchar_t *name; TRY(y1_rt_wide(ctx,path,&name));
    *out=SetCurrentDirectoryW(name)!=0; y1_free(ctx,name);
#else
    char *name; TRY(y1_rt_os_text(ctx,path,&name));
    *out=chdir(name)==0; y1_free(ctx,name);
#endif
    return Y1_OK;
}

Y1Status y1_fs_chmod(Y1Context *ctx,Y1String path,int32_t mode,bool *out) {
#ifdef _WIN32
    wchar_t *name; TRY(y1_rt_wide(ctx,path,&name));
    *out=_wchmod(name,(int)mode)==0; y1_free(ctx,name);
#else
    char *name; TRY(y1_rt_os_text(ctx,path,&name));
    *out=chmod(name,(mode_t)mode)==0; y1_free(ctx,name);
#endif
    return Y1_OK;
}

Y1Status y1_fs_rename(Y1Context *ctx,Y1String path,Y1String target,bool *out) {
#ifdef _WIN32
    wchar_t *name; TRY(y1_rt_wide(ctx,path,&name));
    wchar_t *rhs; Y1Status status=y1_rt_wide(ctx,target,&rhs); if(status) {y1_free(ctx,name); return status;}
    *out=_wrename(name,rhs)==0; y1_free(ctx,name); y1_free(ctx,rhs);
#else
    char *name; TRY(y1_rt_os_text(ctx,path,&name));
    char *rhs; Y1Status status=y1_rt_os_text(ctx,target,&rhs); if(status) {y1_free(ctx,name); return status;}
    *out=rename(name,rhs)==0; y1_free(ctx,name); y1_free(ctx,rhs);
#endif
    return Y1_OK;
}

Y1Status y1_fs_link(Y1Context *ctx,Y1String path,Y1String target,bool *out) {
#ifdef _WIN32
    wchar_t *name; TRY(y1_rt_wide(ctx,path,&name));
    wchar_t *rhs; Y1Status status=y1_rt_wide(ctx,target,&rhs); if(status) {y1_free(ctx,name); return status;}
    *out=CreateHardLinkW(rhs,name,NULL)!=0; y1_free(ctx,name); y1_free(ctx,rhs);
#else
    char *name; TRY(y1_rt_os_text(ctx,path,&name));
    char *rhs; Y1Status status=y1_rt_os_text(ctx,target,&rhs); if(status) {y1_free(ctx,name); return status;}
    *out=link(name,rhs)==0; y1_free(ctx,name); y1_free(ctx,rhs);
#endif
    return Y1_OK;
}

Y1Status y1_fs_symlink(Y1Context *ctx,Y1String path,Y1String target,bool *out) {
#ifdef _WIN32
    wchar_t *name; TRY(y1_rt_wide(ctx,path,&name));
    wchar_t *rhs; Y1Status status=y1_rt_wide(ctx,target,&rhs); if(status) {y1_free(ctx,name); return status;}
    *out=CreateSymbolicLinkW(rhs,name,((GetFileAttributesW(name)!=INVALID_FILE_ATTRIBUTES&&(GetFileAttributesW(name)&FILE_ATTRIBUTE_DIRECTORY))?SYMBOLIC_LINK_FLAG_DIRECTORY:0)|2)!=0; y1_free(ctx,name); y1_free(ctx,rhs);
#else
    char *name; TRY(y1_rt_os_text(ctx,path,&name));
    char *rhs; Y1Status status=y1_rt_os_text(ctx,target,&rhs); if(status) {y1_free(ctx,name); return status;}
    *out=symlink(name,rhs)==0; y1_free(ctx,name); y1_free(ctx,rhs);
#endif
    return Y1_OK;
}

Y1Status y1_fs_truncate(Y1Context *ctx,Y1String path,int64_t size,bool *out) {
    if(size<0) return y1_rt_error(ctx,Y1_ERROR_RANGE,"negative file size");
#ifdef _WIN32
    wchar_t *name; TRY(y1_rt_wide(ctx,path,&name)); int fd=_wopen(name,_O_RDWR|_O_BINARY); y1_free(ctx,name);
    *out=fd>=0&&_chsize_s(fd,(uint64_t)size)==0; if(fd>=0) _close(fd);
#else
    char *name; TRY(y1_rt_os_text(ctx,path,&name)); *out=truncate(name,(off_t)size)==0; y1_free(ctx,name);
#endif
    return Y1_OK;
}
