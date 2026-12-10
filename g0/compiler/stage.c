/* Keep ANSI Windows linker subprocesses away from non-ASCII filesystem paths. */
#include "compiler.h"
#include "platform.h"

#ifdef _WIN32
static bool ascii(const char*s){for(;*s;++s)if((unsigned char)*s>=128)return false;return true;}
static char *join(Y*y,const char*a,const char*b){size_t n=strlen(a)+strlen(b)+2;char*p=y_alloc(y,n);snprintf(p,n,"%s/%s",a,b);return p;}
static void parents(Y*y,const char*root,const char*relative){
    char*copy=y_string(y,relative,strlen(relative));for(char*p=copy;*p;++p)if(*p=='/'||*p=='\\'){char c=*p;*p=0;y_make_directory(y,join(y,root,copy));*p=c;}
}
static void copy(Y*y,YCOutput*out,const char*source,const char*relative){
    parents(y,out->tool_directory,relative);char*target=join(y,out->tool_directory,relative);y_c_copy(y,source,target,true);y_push(y,&out->tool_files,target);
}
static void tree(Y*y,YCOutput*out,const char*source,const char*relative){
    parents(y,out->tool_directory,join(y,relative,"file"));char*pattern=join(y,source,"*");WIN32_FIND_DATAW data;
    HANDLE search=FindFirstFileW(y_wide(y,(YText){pattern,strlen(pattern)}),&data);if(search==INVALID_HANDLE_VALUE)y_fail(y,(YLoc){source,1,1},"cannot stage C11 SDK directory");
    do{if(!wcscmp(data.cFileName,L".")||!wcscmp(data.cFileName,L".."))continue;char*name=y_narrow(y,data.cFileName).data;char*from=join(y,source,name),*to=join(y,relative,name);
        if(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)tree(y,out,from,to);else copy(y,out,from,to);
    }while(FindNextFileW(search,&data));DWORD error=GetLastError();FindClose(search);if(error!=ERROR_NO_MORE_FILES)y_fail(y,(YLoc){source,1,1},"cannot finish staging C11 SDK directory");
}
static const char *relative(const char*root,const char*file){size_t n=strlen(root);return !strncmp(root,file,n)&&(file[n]=='/'||file[n]=='\\')?file+n+1:NULL;}
static char *temporary(Y*y){
    wchar_t base[32768],short_name[32768];DWORD n=GetTempPathW(32768,base);if(!n||n>=32768)y_fail(y,(YLoc){0},"cannot resolve C compiler temporary directory");
    char*prefix=y_narrow(y,base).data;
    if(!ascii(prefix)){n=GetShortPathNameW(base,short_name,32768);if(!n||n>=32768)y_fail(y,(YLoc){0},"C toolchain needs an ASCII temporary directory; set TEMP");prefix=y_narrow(y,short_name).data;}
    if(!ascii(prefix))y_fail(y,(YLoc){0},"C toolchain needs an ASCII temporary directory; set TEMP");
    size_t length=strlen(prefix);while(length>3&&(prefix[length-1]=='/'||prefix[length-1]=='\\'))prefix[--length]=0;
    size_t size=strlen(prefix)+100;char*directory=y_alloc(y,size);
    for(unsigned i=0;i<64;++i){snprintf(directory,size,"%s/y1c-%lu-%llu-%u",prefix,(unsigned long)GetCurrentProcessId(),(unsigned long long)GetTickCount64(),i);
        if(CreateDirectoryW(y_wide(y,(YText){directory,strlen(directory)}),NULL))return directory;if(GetLastError()!=ERROR_ALREADY_EXISTS)break;}
    y_fail(y,(YLoc){0},"cannot create C compiler staging directory");
}
#endif
YVec y_c_stage(Y*y,YVec arguments,YCOutput*out,bool link){
#ifdef _WIN32
    if(!out->tool_directory){
        bool needed=false;for(size_t i=1;i<arguments.size;++i)if(!ascii(arguments.data[i]))needed=true;if(!needed)return arguments;
        out->tool_directory=temporary(y);
        tree(y,out,join(y,y->executable_directory,"include"),"_sdk/include");tree(y,out,join(y,y->executable_directory,"builtins"),"_sdk/builtins");
    }
    for(;out->staged_files<out->files.size;++out->staged_files){
        const char *source=out->files.data[out->staged_files];
        const char *name=relative(out->directory,source);
        if(!name)y_fail(y,(YLoc){0},"C staging input outside generated directory");
        copy(y,out,source,name);
    }
    YVec result={0};
    for(size_t i=0;i<arguments.size;++i){const char*arg=arguments.data[i],*name=NULL;
        if(link&&i&&!strcmp(arguments.data[i-1],"-o"))arg="program.exe";
        else if(i&& !strncmp(arg,"-I",2)&&relative(y->executable_directory,arg+2))arg="-I_sdk/include";
        else if(i&& !strncmp(arg,"/I",2)&&relative(y->executable_directory,arg+2))arg="/I_sdk/include";
        else if(link&&i&&!strncmp(arg,"/Fe",3))arg="/Feprogram.exe";
        else if(i&&!strncmp(arg,"/Fo",3)&&(name=relative(out->directory,arg+3))) {
            char *flag=y_alloc(y,strlen(name)+4);sprintf(flag,"/Fo%s",name);arg=flag;
        }
        else if(i&&(name=relative(out->directory,arg)))arg=name;
        else if(i&&(name=relative(y->executable_directory,arg))){const char*target=join(y,"_sdk",name);copy(y,out,arg,target);arg=target;}
        y_push(y,&result,(void*)arg);
    }
    return result;
#else
    (void)y;(void)out;(void)link;return arguments;
#endif
}
