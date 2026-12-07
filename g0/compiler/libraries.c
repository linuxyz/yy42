#include "compiler.h"
#include "platform.h"
#include <errno.h>
#ifdef _WIN32
#include <wchar.h>
#endif

static char *path(Y*y,const char*a,const char*b){size_t n=strlen(a)+strlen(b)+2;char*p=y_alloc(y,n);snprintf(p,n,"%s/%s",a,b);return p;}
void y_c_copy(Y*y,const char*source,const char*target,bool required){
    FILE*in=y_open_file(y,(YText){(char*)source,strlen(source)},"rb");
    if(!in){if(required)y_fail(y,(YLoc){source,1,1},"required native support file unavailable: %s",strerror(errno));return;}
    FILE*old=y_open_file(y,(YText){(char*)target,strlen(target)},"rb");unsigned char a[32768],b[32768];
    if(old){bool same=true;for(;;){size_t x=fread(a,1,sizeof(a),in),z=fread(b,1,sizeof(b),old);if(x!=z||memcmp(a,b,x)){same=false;break;}if(!x)break;}
        same&=!ferror(in)&&!ferror(old);fclose(old);if(same){fclose(in);return;}rewind(in);}
    FILE*out=y_open_file(y,(YText){(char*)target,strlen(target)},"wb");if(!out){fclose(in);y_fail(y,(YLoc){target,1,1},"cannot copy native support file");}
    size_t n;bool bad=false;while((n=fread(a,1,sizeof(a),in)))if(fwrite(a,1,n,out)!=n){bad=true;break;}
    bad|=ferror(in)!=0;fclose(in);bad|=fclose(out)!=0;if(bad)y_fail(y,(YLoc){target,1,1},"cannot finish native support file");
}
void y_c_clean(Y*y,YVec files,const char*directory){
    size_t prefix=strlen(directory);
    for(size_t i=0;i<files.size;++i){const char*file=files.data[i];if(strncmp(file,directory,prefix)||(file[prefix]!='/'&&file[prefix]!='\\'))y_fail(y,(YLoc){0},"cleanup path outside generated directory");
#ifdef _WIN32
        _wremove(y_wide(y,(YText){(char*)file,strlen(file)}));
#else
        remove(file);
#endif
    }
    bool removed;for(size_t i=0;i<files.size;++i){const char*file=files.data[i];char*parent=y_string(y,file,strlen(file));char*slash;
        while((slash=strrchr(parent,'/'))&&(size_t)(slash-parent)>prefix){*slash=0;y1_fs_rmdir(y_runtime(y),(Y1String){parent,strlen(parent)},&removed);}}
    y1_fs_rmdir(y_runtime(y),(Y1String){directory,strlen(directory)},&removed);
}
static bool used_library(Y*y,const char*key){
    for(size_t i=0;i<y->functions.size;++i){YFunction*f=y->functions.data[i];if(f->external&&!f->builtin&&!strcmp(key,f->library&&*f->library?f->library:"c"))return true;}return false;
}
void y_c_libraries(Y*y,YCOutput*out){
    char*config=path(y,y->stdlib,"libraries.conf");FILE*input=y_open_file(y,(YText){config,strlen(config)},"rb");out->configuration="";if(!input)return;
    char line[32768];size_t used=0;char*text=y_alloc(y,1);text[0]=0;
    while(fgets(line,sizeof(line),input)){
        if(!strchr(line,'\n')&&!feof(input)){fclose(input);y_fail(y,(YLoc){config,1,1},"native library mapping line too long");}
        if(line[0]=='#')continue;char*equal=strchr(line,'=');if(!equal)continue;*equal++=0;
        size_t n=strlen(line);while(n&&(line[n-1]==' '||line[n-1]=='\t'||line[n-1]=='\r'||line[n-1]=='\n'))line[--n]=0;
        if(!used_library(y,line))continue;while(*equal==' '||*equal=='\t')++equal;n=strlen(equal);while(n&&(equal[n-1]=='\r'||equal[n-1]=='\n'||equal[n-1]==' '))equal[--n]=0;
        const char*filename=equal;
        if(equal[0]=='.'){
            YCResource*r=y_alloc(y,sizeof(*r));char name[80];snprintf(name,sizeof(name),"r_%zu.%s",out->resources.size,
#ifdef _WIN32
                "dll"
#else
                "so"
#endif
            );r->name=y_string(y,name,strlen(name));r->source=y_absolute_file(y,path(y,y->stdlib,equal));
            char*directory=path(y,out->directory,"_runtime");y_make_directory(y,directory);r->file=path(y,directory,name);y_c_copy(y,r->source,r->file,true);
            y_push(y,&out->resources,r);y_push(y,&out->files,(void*)r->file);filename=path(y,".",name);
        }
        size_t extra=strlen(line)+strlen(filename)+2;char*next=y_alloc(y,used+extra+1);memcpy(next,text,used);snprintf(next+used,extra+1,"%s=%s\n",line,filename);used+=extra;text=next;
    }
    bool bad=ferror(input)!=0;fclose(input);if(bad)y_fail(y,(YLoc){config,1,1},"cannot read native library configuration");out->configuration=text;
}
