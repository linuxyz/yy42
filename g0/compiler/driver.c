#include "compiler.h"
#include "analysis.h"
#include "platform.h"
#include "y1_std.h"
#include <errno.h>

static const char *checks_names[]={"overflow","division","shift","bounds","shape","nil","lifetime","duplicate-target","finite"};
static unsigned parse_checks(Y*y,const char*text){
    if(!*text)y_fail(y,(YLoc){0},"empty check set");
    if(!strcmp(text,"all"))return Y_CHECK_ALL;if(!strcmp(text,"none"))return 0;
    unsigned flags=0;const char*at=text;
    while(*at){const char*end=strchr(at,',');size_t n=end?(size_t)(end-at):strlen(at);bool found=false;
        for(unsigned i=0;i<9;++i)if(strlen(checks_names[i])==n&&!memcmp(at,checks_names[i],n)){flags|=1u<<i;found=true;break;}
        if(!found)y_fail(y,(YLoc){0},"unknown check: %.*s",(int)n,at);if(!end)break;at=end+1;if(!*at)y_fail(y,(YLoc){0},"empty check name");
    }return flags;
}
static char *join(Y*y,const char*a,const char*b){size_t n=strlen(a)+strlen(b)+2;char*p=y_alloc(y,n);snprintf(p,n,"%s/%s",a,b);return p;}
static void arg(Y*y,YVec*v,const char*s){y_push(y,v,(void*)s);}
static const char *option_path(Y *y, const char *option, const char *path) {
    size_t n = strlen(option) + strlen(path) + 1;
    char *text = y_alloc(y, n);
    snprintf(text, n, "%s%s", option, path);
    return text;
}
static bool msvc_driver(const char *cc) {
#ifdef _WIN32
    const char *name = cc;
    for (const char *p = cc; *p; ++p)
        if (*p == '/' || *p == '\\') name = p + 1;
    return !_stricmp(name, "cl") || !_stricmp(name, "cl.exe");
#else
    (void)cc;
    return false;
#endif
}
static YVec command(Y*y,YVec args,YCOutput*generated,const char *artifact,bool link,bool msvc){
    YVec effective=y_c_stage(y,args,generated,link);generated->tool_arguments=effective;
    const char*directory=generated->tool_directory?generated->tool_directory:generated->directory;
    char response_name[64]="compile.rsp";
    if(!link)snprintf(response_name,sizeof(response_name),"unit-%zu.compile.rsp",generated->objects.size);
    char*response=join(y,directory,response_name);FILE*out=y_open_file(y,(YText){response,strlen(response)},"wb");if(!out)y_fail(y,(YLoc){response,1,1},"cannot create compiler response file");
    for(size_t i=1;i<effective.size;++i){const char*s=effective.data[i];fputc('"',out);for(;*s;++s){if((!msvc&&*s=='\\')||*s=='"')fputc('\\',out);fputc(*s,out);}fputs("\"\n",out);}bool bad=ferror(out)!=0;bad|=fclose(out)!=0;if(bad)y_fail(y,(YLoc){response,1,1},"cannot finish compiler response file");
    y_push(y,generated->tool_directory?&generated->tool_files:&generated->files,response);char*flag=y_alloc(y,strlen(response)+2);sprintf(flag,"@%s",response);YVec actual={0};y_push(y,&actual,effective.data[0]);y_push(y,&actual,flag);
    Y1String*argv=y_alloc(y,actual.size*sizeof(*argv));for(size_t i=0;i<actual.size;++i){const char*s=actual.data[i];argv[i]=(Y1String){s,strlen(s)};}
    const char*cwd=generated->tool_directory?generated->tool_directory:"";
    Y1ProcessResult result;
    Y1Context *runtime = y_runtime(y);
    Y1Status status = y1_process_run(runtime, (Y1Strings){argv,actual.size},
                                   (Y1String){"",0}, (Y1String){cwd,strlen(cwd)}, &result);
    if (status != Y1_OK)
        y_fail(y, (YLoc){0}, "[E1904] cannot run C compiler '%s': %s; generated C: %s",
               argv[0].data, y1_error(runtime), generated->directory);
    if (!msvc || result.code) fwrite(result.output.data,1,result.output.size,msvc?stderr:stdout);
    fwrite(result.error.data,1,result.error.size,stderr);
    if (result.error.size && result.error.data[result.error.size - 1] != '\n') fputc('\n', stderr);
    if (result.code)
        y_fail(y, (YLoc){0},
               "[E1905] C compiler '%s' failed (exit %d) while building '%s'; generated C: %s; response file: %s",
               argv[0].data, result.code, artifact, generated->directory, response);
    return actual;
}

typedef struct {
    YVec flags;
    bool keep_objects;
    bool msvc;
} NativeBuild;

static void compile_source(Y *y,YCOutput *generated,const char *source,void *context){
    NativeBuild *build=context;
    size_t length=strlen(source);
    char *object=y_alloc(y,length+5);
    snprintf(object,length+5,"%s%s",source,build->msvc?".obj":".o");
    YVec args=build->flags;
    if (build->msvc) {
        arg(y,&args,"/c");arg(y,&args,source);arg(y,&args,option_path(y,"/Fo",object));
    } else {
        arg(y,&args,"-c");arg(y,&args,source);arg(y,&args,"-o");arg(y,&args,object);
    }
    command(y,args,generated,source,false,build->msvc);
    if(generated->tool_directory){
        const char *relative=generated->tool_arguments.data[generated->tool_arguments.size-1];
        if (build->msvc) relative += 3; /* Strip /Fo from the staged filename. */
        char *staged=join(y,generated->tool_directory,relative);
        y_push(y,&generated->tool_files,staged);
        if(build->keep_objects)y_c_copy(y,staged,object,true);
    }else y_push(y,&generated->files,object);
    y_push(y,&generated->objects,object);
}
static void json_string(FILE*out,const char*s){fputc('"',out);if(s)for(;*s;++s){unsigned char c=(unsigned char)*s;if(c=='"'||c=='\\'){fputc('\\',out);fputc(c,out);}else if(c<32)fprintf(out,"\\u%04x",c);else fputc(c,out);}fputc('"',out);}
static void manifest(Y*y,const YCOptions*options,const YCOutput*generated,YVec command_line,YVec invocation){
    char*name=y_alloc(y,strlen(options->output)+12);sprintf(name,"%s.build.json",options->output);
    FILE*out=y_open_file(y,(YText){name,strlen(name)},"wb");if(!out)y_fail(y,(YLoc){name,1,1},"cannot create build manifest");
    fprintf(out,"{\n  \"aot_abi\":%d,\n  \"optimization\":%s,\n  \"checks\":%u,\n  \"floating_point\":\"%s\",\n  \"runtime_linkage\":\"%s\",\n  \"entry\":",Y1_AOT_ABI,options->emit_only?"null":options->optimization==3?"\"Ox\"":options->optimization==2?"\"O2\"":options->optimization==1?"\"O1\"":"\"O0\"",options->checks,options->fast_float?"fast":"strict",options->shared?"shared":"static");
    json_string(out,y->entry);fputs(",\n  \"command\":[",out);
    for(size_t i=0;i<command_line.size;++i){if(i)fputc(',',out);json_string(out,command_line.data[i]);}
    fputs("],\n  \"invocation\":[",out);for(size_t i=0;i<invocation.size;++i){if(i)fputc(',',out);json_string(out,invocation.data[i]);}
    fputs("],\n  \"effective_command\":[",out);for(size_t i=0;i<generated->tool_arguments.size;++i){if(i)fputc(',',out);json_string(out,generated->tool_arguments.data[i]);}
    fprintf(out,"],\n  \"lowering\":\"%s\",\n  \"working_directory\":",generated->direct?"direct":"managed");
    json_string(out,generated->tool_directory);
    fputs(",\n  \"c_directory\":",out);json_string(out,generated->directory);
    fputs(",\n  \"sources\":[",out);for(size_t i=0;i<generated->sources.size;++i){if(i)fputc(',',out);json_string(out,generated->sources.data[i]);}
    fputs("],\n  \"objects\":[",out);for(size_t i=0;i<generated->objects.size;++i){if(i)fputc(',',out);json_string(out,generated->objects.data[i]);}
    fputs("],\n  \"modules\":[",out);
    for(size_t i=0;i<generated->modules.size;++i){YCModule*m=generated->modules.data[i];if(i)fputc(',',out);fputs("{\"path\":",out);json_string(out,m->logical);fputs(",\"source\":",out);json_string(out,m->file);
        fputs(",\"c\":",out);json_string(out,m->c_file);fputs(",\"h\":",out);json_string(out,m->h_file);fputs(",\"symbol\":",out);json_string(out,m->symbol);fputs(",\"exports\":[",out);
        for(size_t j=0;j<m->exports.size;++j){YCExport*e=m->exports.data[j];if(j)fputc(',',out);fputs("{\"name\":",out);json_string(out,e->name);fputs(",\"symbol\":",out);json_string(out,e->symbol);fprintf(out,",\"kind\":\"%s\",\"signature\":",e->kind==0?"function":e->kind==1?"variable":"type");if(e->signature)json_string(out,e->signature);else fputs("null",out);fputc('}',out);}fputs("]}",out);}
    fputs("],\n  \"runtime_resources\":[",out);for(size_t i=0;i<generated->resources.size;++i){YCResource*r=generated->resources.data[i];if(i)fputc(',',out);fputs("{\"source\":",out);json_string(out,r->source);fputs(",\"file\":",out);json_string(out,r->file);fputs(",\"name\":",out);json_string(out,r->name);fputc('}',out);}
    fputs("]\n}\n",out);if(fclose(out))y_fail(y,(YLoc){name,1,1},"cannot finish build manifest");
}
static void copy_support(Y*y,const char*name,const char*output,bool required){
    char*source=join(y,y->executable_directory,name);char*target=y_absolute_file(y,output);char*slash=strrchr(target,'/');char*back=strrchr(target,'\\');if(back&&(!slash||back>slash))slash=back;if(!slash)y_fail(y,(YLoc){0},"cannot resolve native output directory");*slash=0;
    y_c_copy(y,source,join(y,target,name),required);
}
int y_compiler_cli(int argc,char**argv){
    Y*y=calloc(1,sizeof(*y));if(!y)return 1;
    if (setjmp(y->failure)) {
        YLoc loc = y->error_loc;
        if (loc.file) fprintf(stderr, "%s:%d:%d: error: %s\n", loc.file, loc.line, loc.column, y->error);
        else fprintf(stderr, "y1-g0c: error: %s\n", y->error);
        y_destroy(y);
        free(y);
        return 1;
    }
    y_init(y);YCOptions options={0};options.optimization=2;options.checks=Y_CHECK_ALL;
    char*executable=y_executable_file(y,argv[0]);char*last=strrchr(executable,'/');char*back=strrchr(executable,'\\');if(back&&(!last||back>last))last=back;
    if(!last)y_fail(y,(YLoc){0},"cannot resolve compiler directory");y->executable_directory=y_string(y,executable,(size_t)(last-executable));y->stdlib=join(y,y->executable_directory,"lib");
    const char*native_option=NULL;
    for(int i=1;i<argc;++i){const char*a=argv[i];
        if(!strcmp(a,"--help")){puts("y1-g0c --emit-c [--stdlib path] [-o directory] entry.y0|entry.y1\n  y1-g0c [-O0|-O1|-O2|-Ox] [--keep-c] [--cc path] [--stdlib path] [-o executable] entry.y0|entry.y1\n  --emit-c: output is a directory containing _main.c and module .c/.h files\n  --keep-c: keep output.c11/ after native compilation\n  --checks=all|none|overflow,division,shift,bounds,shape,nil,lifetime,duplicate-target,finite\n  --fp=strict|fast  --runtime-linkage=static|shared");y_destroy(y);free(y);return 0;}
        if(!strcmp(a,"--version")){printf("y1-g0c 0.4.1 (C11 native compiler; AOT ABI %d)\n",Y1_AOT_ABI);y_destroy(y);free(y);return 0;}
        if(!strcmp(a,"-O0")||!strcmp(a,"-O1")||!strcmp(a,"-O2")||!strcmp(a,"-Ox")){native_option=a;options.optimization=a[2]=='x'?3:a[2]-'0';options.checks=options.optimization==3?0:Y_CHECK_ALL;options.fast_float=options.optimization==3;}
        else if(!strcmp(a,"--emit-c"))options.emit_only=true;
        else if(!strcmp(a,"--keep-c")){native_option=a;options.keep_c=true;}
        else if(!strncmp(a,"--checks=",9)){native_option=a;options.checks=parse_checks(y,a+9);}
        else if(!strcmp(a,"--fp=strict")){native_option=a;options.fast_float=false;}
        else if(!strcmp(a,"--fp=fast")){native_option=a;options.fast_float=true;}
        else if(!strcmp(a,"--runtime-linkage=static")){native_option=a;options.shared=false;}
        else if(!strcmp(a,"--runtime-linkage=shared")){native_option=a;options.shared=true;}
        else if(!strcmp(a,"--cc")||!strcmp(a,"--stdlib")||!strcmp(a,"-o")){
            if(++i==argc)y_fail(y,(YLoc){0},"[E1901] missing value for %s",a);
            if(!strcmp(a,"--cc")){native_option=a;options.cc=argv[i];}else if(!strcmp(a,"--stdlib"))y->stdlib=argv[i];else options.output=argv[i];
        }else if(a[0]=='-')y_fail(y,(YLoc){0},"[E1901] unknown option: %s",a);
        else if(options.entry)y_fail(y,(YLoc){0},"[E1901] multiple entry files");else options.entry=a;
    }
    if(options.emit_only&&native_option)y_fail(y,(YLoc){0},"[E1901] %s is a native build option and cannot be used with --emit-c",native_option);
    if(!options.entry)y_fail(y,(YLoc){0},"[E1901] an entry file is required; use --help");
    if(options.fast_float&&(options.checks&Y_CHECK_FINITE))y_fail(y,(YLoc){0},"finite checks require --fp=strict");
    YNode *root = y_check_file(y, options.entry);
    if(!options.output){
        const char*name=strrchr(options.entry,'/');const char*b=strrchr(options.entry,'\\');if(b&&(!name||b>name))name=b;name=name?name+1:options.entry;
        const char*dot=strrchr(name,'.');char*p=y_string(y,name,dot?(size_t)(dot-name):strlen(name));
        const char*ext=options.emit_only?".c11":
#ifdef _WIN32
            ".exe";
#else
            "";
#endif
        char*output=y_alloc(y,strlen(p)+strlen(ext)+1);sprintf(output,"%s%s",p,ext);options.output=output;
    }
    Y1String absolute_output;y_runtime_check(y,y1_fs_absolute(y_runtime(y),(Y1String){options.output,strlen(options.output)},&absolute_output),(YLoc){0});options.output=y_string(y,absolute_output.data,absolute_output.size);
    if(!options.emit_only){
        if(y_same_file(y,y->entry,options.output))y_fail(y,(YLoc){y->entry,1,1},"[E1903] native output would overwrite a source module");
        for(size_t i=0;i<y->modules.size;++i){YModule*m=y->modules.data[i];if(m->tree&&y_same_file(y,m->file,options.output))y_fail(y,(YLoc){m->file,1,1},"[E1903] native output would overwrite a source module");}
    }
    const char*directory=options.output;
    if(!options.emit_only){char*p=y_alloc(y,strlen(options.output)+5);sprintf(p,"%s.c11",options.output);directory=p;}
    YCOutput generated={0};
    NativeBuild build={0};
    if(!options.emit_only){
        if(!options.cc)options.cc=getenv("CC");
        if(!options.cc){char*config=join(y,y->executable_directory,"compiler.path");FILE*input=y_open_file(y,(YText){config,strlen(config)},"rb");if(input){char line[32768];if(fgets(line,sizeof(line),input)){line[strcspn(line,"\r\n")]=0;options.cc=y_string(y,line,strlen(line));}fclose(input);}}
        if(!options.cc)options.cc="cc";
        build.msvc=msvc_driver(options.cc);
        YVec *flags=&build.flags;
        arg(y,flags,options.cc);
        if (build.msvc) {
            arg(y,flags,"/nologo");arg(y,flags,"/std:c11");arg(y,flags,"/utf-8");arg(y,flags,"/MD");arg(y,flags,"/w");
            arg(y,flags,options.optimization>=2?"/O2":options.optimization==1?"/O1":"/Od");
            arg(y,flags,options.fast_float?"/fp:fast":"/fp:strict");
        } else {
            arg(y,flags,"-std=c11");arg(y,flags,"-pedantic-errors");arg(y,flags,"-w");
            arg(y,flags,options.optimization==3?"-O3":options.optimization==2?"-O2":options.optimization==1?"-O1":"-O0");
            arg(y,flags,options.fast_float?"-ffast-math":"-ffp-contract=off");
        }
        arg(y,flags,option_path(y,build.msvc?"/I":"-I",join(y,y->executable_directory,"include")));
        build.keep_objects=options.keep_c;
        generated.source_ready=compile_source;
        generated.source_context=&build;
    }
    y_emit_c(y,root,directory,&options,&generated);
    if(!options.emit_only){
        YVec args=build.flags;
        for(size_t i=0;i<generated.objects.size;++i)arg(y,&args,generated.objects.data[i]);
        if(!generated.direct)arg(y,&args,join(y,y->executable_directory,build.msvc?"y1_native.lib":"liby1_native.a"));
#ifdef _WIN32
        if (build.msvc) {
            arg(y,&args,join(y,y->executable_directory,options.shared?"y1_runtime.lib":"y1_runtime_static.lib"));
            arg(y,&args,"ws2_32.lib");arg(y,&args,"shell32.lib");
        } else {
            arg(y,&args,join(y,y->executable_directory,options.shared?"liby1_runtime.dll.a":"liby1_runtime.a"));arg(y,&args,"-lws2_32");arg(y,&args,"-lshell32");arg(y,&args,"-Wl,--stack,67108864");
        }
#else
        if(options.shared){char*lib=y_alloc(y,strlen(y->executable_directory)+3);sprintf(lib,"-L%s",y->executable_directory);arg(y,&args,lib);arg(y,&args,"-ly1_runtime");arg(y,&args,"-Wl,-rpath,$ORIGIN");}else arg(y,&args,join(y,y->executable_directory,"liby1_runtime.a"));
        arg(y,&args,"-lm");arg(y,&args,"-ldl");arg(y,&args,"-pthread");
#endif
        if (build.msvc) {
            arg(y,&args,option_path(y,"/Fe",options.output));arg(y,&args,"/link");arg(y,&args,"/STACK:67108864");
        } else {
            arg(y,&args,"-o");arg(y,&args,options.output);
        }
        YVec invocation=command(y,args,&generated,options.output,true,build.msvc);
        if(generated.tool_directory){
            char*binary=join(y,generated.tool_directory,"program.exe");
            y_push(y,&generated.tool_files,binary);y_c_copy(y,binary,options.output,true);
        }
        if(generated.resources.size){char*home=y_alloc(y,strlen(options.output)+5);sprintf(home,"%s.lib",options.output);y_make_directory(y,home);
            for(size_t i=0;i<generated.resources.size;++i){YCResource*r=generated.resources.data[i];y_c_copy(y,r->file,join(y,home,r->name),true);}}
        if(options.shared)copy_support(y,
#ifdef _WIN32
            "y1_runtime.dll",
#else
            "liby1_runtime.so",
#endif
            options.output,true);
#ifdef _WIN32
        for(size_t i=0;i<y->functions.size;++i){YFunction*f=y->functions.data[i];if(f->external&&!f->builtin){copy_support(y,"libffi-8.dll",options.output,false);break;}}
#endif
        manifest(y,&options,&generated,args,invocation);
        if(!options.keep_c){y_c_clean(y,generated.files,generated.directory);if(generated.tool_directory)y_c_clean(y,generated.tool_files,generated.tool_directory);}
    }else manifest(y,&options,&generated,(YVec){0},(YVec){0});
    y_destroy(y);free(y);return 0;
}
