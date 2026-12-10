#include "y1_runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <errno.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif
static int checks;
#define REQUIRE(test) do { ++checks; if (!(test)) { fprintf(stderr,"runtime check failed at %d: %s\n",__LINE__,#test); return 1; } } while(0)
typedef struct { size_t allocations, releases; bool fail; } Tracker;
static void *allocate(void *user,size_t n) {
    Tracker *t=user; if(t->fail) return NULL;
    void *p=malloc(n); if(p) ++t->allocations; return p;
}
static void release(void *user,void *p) { Tracker *t=user; ++t->releases; free(p); }
typedef Y1Status (*Extension)(const Y1RuntimeAPI *,Y1Context *,Y1String,Y1String *);
int main(int argc,char **argv) {
    if(argc!=3) return 2;
    Tracker tracker={0};
    Y1Allocator allocator={&tracker,allocate,release};
    Y1Context *ctx=y1_context_create(&allocator);
    REQUIRE(ctx!=NULL);
    REQUIRE(y1_runtime_abi_version()==Y1_RUNTIME_ABI_VERSION);
    REQUIRE(y1_runtime_api(Y1_RUNTIME_ABI_VERSION+1)==NULL);
    const Y1RuntimeAPI *api=y1_runtime_api(Y1_RUNTIME_ABI_VERSION);
    REQUIRE(api && api->struct_size>=sizeof(*api));
    int32_t n; Y1String text={"A\xf0\x9f\x98\x80\0Z",7},out;
    REQUIRE(y1_str_length(ctx,text,&n)==Y1_OK && n==4);
    REQUIRE(y1_str_reverse(ctx,text,&out)==Y1_OK && out.size==7 && !memcmp(out.data,"Z\0\xf0\x9f\x98\x80" "A",7));
    y1_free(ctx,(void *)out.data);
    REQUIRE(y1_str_substr(ctx,text,-3,2,true,&out)==Y1_OK && out.size==5);
    y1_free(ctx,(void *)out.data);
    REQUIRE(y1_str_substr(ctx,text,5,0,false,&out)==Y1_ERROR_RANGE);
    REQUIRE(strstr(y1_error(ctx),"offset")!=NULL);
    REQUIRE(y1_str_index(ctx,text,(Y1String){"",0},0,&n)==Y1_OK && n==0);
    REQUIRE(y1_str_rindex(ctx,text,(Y1String){"",0},INT64_MAX,&n)==Y1_OK && n==4);
    REQUIRE(y1_str_substr(ctx,text,1,-1,true,&out)==Y1_OK && out.size==5);
    y1_free(ctx,(void *)out.data);
    Y1String ascii={"aa\0aa",5}, pair={"aa",2};
    REQUIRE(y1_str_index(ctx,ascii,pair,1,&n)==Y1_OK && n==3);
    REQUIRE(y1_str_rindex(ctx,ascii,pair,2,&n)==Y1_OK && n==0);
    REQUIRE(y1_str_rindex(ctx,ascii,pair,INT64_MAX,&n)==Y1_OK && n==3);
    REQUIRE(y1_str_index(ctx,ascii,pair,INT64_MAX,&n)==Y1_OK && n==-1);
    REQUIRE(y1_str_substr(ctx,ascii,-4,-1,true,&out)==Y1_OK &&
            out.size==3 && !memcmp(out.data,"a\0a",3));
    y1_free(ctx,(void *)out.data);
    REQUIRE(y1_str_uc(ctx,(Y1String){"stra\xc3\x9f" "e",7},&out)==Y1_OK && out.size==7 && !memcmp(out.data,"STRASSE",7));
    y1_free(ctx,(void *)out.data);
    uint32_t ch;
    REQUIRE(y1_str_chop(ctx,text,&out,&ch)==Y1_OK && ch=='Z' && out.size==6);
    y1_free(ctx,(void *)out.data);
    REQUIRE(y1_str_chomp(ctx,(Y1String){"x\r\n",3},&out,&n)==Y1_OK && n==2 && out.size==1);
    y1_free(ctx,(void *)out.data);
    Y1String pieces[]={{"a\0",2},{"b",1}};
    REQUIRE(y1_str_join(ctx,(Y1String){"-",1},pieces,2,&out)==Y1_OK && out.size==4 && !memcmp(out.data,"a\0-b",4));
    y1_free(ctx,(void *)out.data);
    REQUIRE(y1_str_length(ctx,(Y1String){"\xc0\xaf",2},&n)==Y1_ERROR_UTF8);
    ch=0xd800;
    REQUIRE(y1_utf8_encode(ctx,&ch,1,&out)==Y1_ERROR_UTF8);
    double value,a,b;
    REQUIRE(y1_math_sqrt(ctx,9,&value)==Y1_OK && value==3);
    REQUIRE(y1_math_sqrt(ctx,-1,&value)==Y1_ERROR_RANGE);
    REQUIRE(y1_math_log(ctx,0,&value)==Y1_ERROR_RANGE);
    REQUIRE(y1_math_exp(ctx,10000,&value)==Y1_ERROR_RANGE);
    REQUIRE(y1_math_sin(ctx,INFINITY,&value)==Y1_ERROR_RANGE);
    Y1Int integer;
    REQUIRE(y1_int_op(ctx,"<<",y1_int(1),y1_int(255),&integer)==Y1_OK);
    REQUIRE(y1_int_fits(integer,256,false) && !y1_int_fits(integer,256,true));
    REQUIRE(!y1_int_fits(integer,513,false) && !y1_int_fits(integer,0,false));
    REQUIRE(y1_int_op(ctx,"/",integer,y1_int(0),&integer)==Y1_ERROR_RANGE);
    REQUIRE(y1_int_op(ctx,"<<",y1_int(1),y1_int(512),&integer)==Y1_ERROR_RANGE);
    REQUIRE(y1_int_op(ctx,"?",y1_int(1),y1_int(1),&integer)==Y1_ERROR_ARGUMENT);
    int64_t signed_value; uint64_t unsigned_value;
    REQUIRE(y1_str_to_i64(ctx,(Y1String){"-9223372036854775808",20},&signed_value)==Y1_OK && signed_value==INT64_MIN);
    REQUIRE(y1_hex(ctx,(Y1String){"ffff_ffff_ffff_ffff",19},&unsigned_value)==Y1_OK && unsigned_value==UINT64_MAX);
    REQUIRE(y1_hex(ctx,(Y1String){"1_0000_0000_0000_0000",21},&unsigned_value)==Y1_ERROR_RANGE);
    REQUIRE(y1_str_to_i64(ctx,(Y1String){"1__2",4},&signed_value)==Y1_ERROR_ARGUMENT);
    y1_srand(ctx,42); REQUIRE(y1_rand(ctx,1,&a)==Y1_OK);
    y1_srand(ctx,42); REQUIRE(y1_rand(ctx,1,&b)==Y1_OK && a==b && a>=0 && a<1);
    REQUIRE(y1_rand(ctx,0,&a)==Y1_ERROR_RANGE);
    REQUIRE(y1_alloc(ctx,SIZE_MAX)==NULL);
    tracker.fail=true; REQUIRE(y1_alloc(ctx,1)==NULL); tracker.fail=false;
    void *p=y1_alloc(ctx,32); REQUIRE(p!=NULL); y1_free(ctx,p);
    Y1File *file; Y1String path={argv[1],strlen(argv[1])}; bool ok; size_t count;
    Y1Status open_status=y1_file_open(ctx,path,(Y1String){"w+",2},&file);
    if(open_status || !file) fprintf(stderr,"open status=%d error=%s errno=%d path=%s\n",(int)open_status,y1_error(ctx),errno,argv[1]);
    REQUIRE(open_status==Y1_OK && file);
    REQUIRE(y1_file_write(ctx,file,"a\0b\r\n",5,&count)==Y1_OK && count==5);
    REQUIRE(y1_file_seek(ctx,file,0,0,&ok)==Y1_OK && ok);
    REQUIRE(y1_file_line(ctx,file,false,&out,&ok)==Y1_OK && ok && out.size==3 && !memcmp(out.data,"a\0b",3));
    y1_free(ctx,(void *)out.data);
    REQUIRE(y1_file_line(ctx,file,false,&out,&ok)==Y1_OK && !ok && !out.size);
    y1_free(ctx,(void *)out.data);
    REQUIRE(y1_file_seek(ctx,file,0,3,&ok)==Y1_ERROR_ARGUMENT);
    REQUIRE(y1_file_close(ctx,file,&ok)==Y1_OK && ok);
    REQUIRE(y1_file_close(ctx,file,&ok)==Y1_OK && !ok);
    REQUIRE(y1_file_read(ctx,file,&ch,1,&count)==Y1_ERROR_ARGUMENT);
    REQUIRE(y1_file_open(ctx,path,(Y1String){"r?",2},&file)==Y1_ERROR_ARGUMENT);
    REQUIRE(y1_file_open(ctx,(Y1String){"a\0b",3},(Y1String){"r",1},&file)==Y1_ERROR_ARGUMENT);
    size_t entries; const Y1BuiltinInfo *catalog=y1_builtin_catalog(&entries);
    REQUIRE(entries>100);
    size_t native=0;
    for(size_t i=0;i<entries;++i) {
        REQUIRE(catalog[i].id && catalog[i].declaration);
        for(size_t j=0;j<i;++j) REQUIRE(strcmp(catalog[i].id,catalog[j].id));
        if(catalog[i].runtime_symbol) ++native;
    }
    REQUIRE(native==entries);
    Extension extension=NULL;
#ifdef _WIN32
    HMODULE module=LoadLibraryA(argv[2]); REQUIRE(module!=NULL);
    FARPROC symbol=GetProcAddress(module,"y1_extension_test");
    _Static_assert(sizeof(symbol)==sizeof(extension),"function pointer representation");
    memcpy(&extension,&symbol,sizeof(extension));
#else
    void *module=dlopen(argv[2],RTLD_NOW|RTLD_LOCAL); REQUIRE(module!=NULL);
    void *symbol=dlsym(module,"y1_extension_test");
    _Static_assert(sizeof(symbol)==sizeof(extension),"function pointer representation");
    memcpy(&extension,&symbol,sizeof(extension));
#endif
    REQUIRE(extension!=NULL);
    REQUIRE(extension(api,ctx,text,&out)==Y1_OK && out.size==7 && out.data[0]=='Z');
    api->release(ctx,(void *)out.data);
    Y1RuntimeAPI wrong=*api; wrong.abi_version++;
    REQUIRE(extension(&wrong,ctx,text,&out)==Y1_ERROR_ABI);
    wrong=*api; wrong.struct_size=0;
    REQUIRE(extension(&wrong,ctx,text,&out)==Y1_ERROR_ABI);
#ifdef _WIN32
    FreeLibrary(module);
#else
    dlclose(module);
#endif
    /* Teardown owns the open file and all unfreed context allocations. */
    REQUIRE(y1_file_open(ctx,path,(Y1String){"r",1},&file)==Y1_OK && file);
    y1_context_destroy(ctx);
    REQUIRE(tracker.allocations==tracker.releases);
    REQUIRE(remove(argv[1])==0);
    printf("%d standalone runtime checks passed; %zu/%zu typed builtin mappings\n",checks,native,entries);
    return 0;
}
