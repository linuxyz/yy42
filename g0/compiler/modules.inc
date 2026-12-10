/* Module ownership, interfaces, and program assembly for the C11 emitter. */
static void emit_operations(Graph*,size_t);
static const char *base_name(const char*path){const char*a=strrchr(path,'/'),*b=strrchr(path,'\\');if(b&&(!a||b>a))a=b;return a?a+1:path;}
static char *output_name(Y*y,const char*directory,const char*name,const char*suffix){size_t n=strlen(directory)+strlen(name)+strlen(suffix)+2;char*p=y_alloc(y,n);snprintf(p,n,"%s/%s%s",directory,name,suffix);return p;}
static const char *include_name(Graph*g,const char*from,const char*target){char*directory=y_string(g->y,from,(size_t)(base_name(from)-from));size_t n=strlen(directory);while(n>1&&(directory[n-1]=='/'||directory[n-1]=='\\'))directory[--n]=0;return y_c_relative(g->y,directory,target);}
static char *file_component(Y*y,const char*text){
    char*escaped=y_c_escape(y,text);char lower[8]={0};size_t n=strlen(escaped);
    if(n<sizeof(lower))for(size_t i=0;i<n;++i)lower[i]=escaped[i]>='A'&&escaped[i]<='Z'?(char)(escaped[i]-'A'+'a'):escaped[i];
    bool device=!strcmp(lower,"con")||!strcmp(lower,"prn")||!strcmp(lower,"aux")||!strcmp(lower,"nul")||((!strncmp(lower,"com",3)||!strncmp(lower,"lpt",3))&&n==4&&lower[3]>='1'&&lower[3]<='9');
    if(device||!n){char*s=y_alloc(y,n+4);strcpy(s,"_00");strcat(s,escaped);return s;}return escaped;
}
static char *module_output_stem(Y*y,const char*directory,const char*logical){
    char*path=y_string(y,logical,strlen(logical));size_t n=strlen(path);if(n>=3&&!strcmp(path+n-3,".y1"))path[n-3]=0;
    char*result=y_string(y,directory,strlen(directory));char*at=path;
    for(;;){char*end=strchr(at,'/');if(end)*end=0;result=output_name(y,result,file_component(y,at),"");if(!end)break;y_make_directory(y,result);at=end+1;}
    return result;
}
static char *module_logical(Y*y,const char*root,const char*file,const char*stdlib){
    char*relative=y_c_relative(y,stdlib,file);const char*prefix="lib/";
    if(!strncmp(relative,"../",3)||!strcmp(file,y->entry)){relative=y_c_relative(y,root,file);prefix="app/";}
    char*p=y_alloc(y,strlen(prefix)+strlen(relative)+1);strcpy(p,prefix);strcat(p,relative);return p;
}
static void collect_modules(Graph*g,YNode*root,const char*directory){
    Y*y=g->y;YCOutput*out=g->output;y_make_directory(y,directory);out->directory=y_absolute_file(y,directory);out->main_file=output_name(y,out->directory,"_main",".c");
    char*parent=y_string(y,y->entry,(size_t)(base_name(y->entry)-y->entry));size_t n=strlen(parent);while(n>1&&(parent[n-1]=='/'||parent[n-1]=='\\'))parent[--n]=0;
    char*stdlib=y_absolute_file(y,y->stdlib);size_t count=y->modules.size;
    YModule*entry=y_alloc(y,sizeof(*entry));entry->file=y->entry;entry->scope=y->globals;entry->tree=root;entry->phase=2;
    for(size_t i=0;i<=count;++i){YModule*source=i?y->modules.data[i-1]:entry;if(!source->tree)continue;
        YCModule*m=y_alloc(y,sizeof(*m));m->file=source->file;m->scope=source->scope;m->root=source->tree;m->module=source;
        m->logical=!i&&g->options->plugin_module?g->options->plugin_module:module_logical(y,parent,m->file,stdlib);char*escaped=y_c_escape(y,m->logical);
        m->symbol=output_name(y,"y1_m",escaped,"");/* replace the joining slash with an identifier separator */
        ((char*)m->symbol)[4]='_';
        char*stem=module_output_stem(y,out->directory,m->logical);size_t size=strlen(stem)+3;char*c=y_alloc(y,size),*h=y_alloc(y,size);snprintf(c,size,"%s.c",stem);snprintf(h,size,"%s.h",stem);m->c_file=c;m->h_file=h;
        for(size_t j=0;j<out->modules.size;++j){YCModule*other=out->modules.data[j];if(!strcmp(other->logical,m->logical)||!strcmp(other->c_file,m->c_file))y_fail(y,(YLoc){m->file,1,1},"duplicate logical module path");}
        y_push(y,&out->modules,m);
    }
    y_push(y,&y->modules,entry);
}
static size_t file_unit(Graph*g,const char*file){if(file)for(size_t i=0;i<g->output->modules.size;++i)if(!strcmp(((YCModule*)g->output->modules.data[i])->file,file))return i;return SIZE_MAX;}
static size_t scope_unit(Graph*g,YEnv*scope){return file_unit(g,scope?scope->file:NULL);}
static void assign_units(Graph*g){
    for(size_t i=0;i<g->size;++i){Object*o=&g->objects[i];const char*file=NULL;YEnv*scope=NULL;
        switch(o->kind){
        case CN:file=((YNode*)o->pointer)->token.loc.file;break;
        case CF:file=((YFunction*)o->pointer)->loc.file;break;
        case CP:file=((YParam*)o->pointer)->loc.file;break;
        case CM:file=((YModule*)o->pointer)->file;break;
        case CE:scope=o->pointer;break;
        case CB:scope=((YBinding*)o->pointer)->scope;break;
        case CT:scope=((YType*)o->pointer)->scope;break;
        default:break;}
        o->unit=file?file_unit(g,file):scope_unit(g,scope);
    }
    for(size_t i=0;i<g->size;++i)if(g->objects[i].kind==CN){YNode*n=g->objects[i].pointer;size_t id=lookup(g,n->literal_value);if(id!=SIZE_MAX)g->objects[id].unit=g->objects[i].unit;id=lookup(g,n->scalar_plan);if(id!=SIZE_MAX)g->objects[id].unit=g->objects[i].unit;}
}
static void open_output(Graph*g,const char*file,bool source){
    g->out=y_open_file(g->y,(YText){(char*)file,strlen(file)},"wb");if(!g->out)y_fail(g->y,(YLoc){file,1,1},"cannot create generated C11 file");
    y_push(g->y,&g->output->files,(void*)file);if(source)y_push(g->y,&g->output->sources,(void*)file);
}
static void close_output(Graph*g){bool bad=ferror(g->out)!=0;bad|=fclose(g->out)!=0;g->out=NULL;if(bad)y_fail(g->y,(YLoc){0},"cannot finish generated C11 file");}
static void finish_source(Graph *g,const char *source){
    close_output(g);
    if(g->output->source_ready)g->output->source_ready(g->y,g->output,source,g->output->source_context);
}
static void emit_program_header(Graph*g){
    const char*file=output_name(g->y,g->output->directory,"_program",".h");open_output(g,file,false);
    print(g,"/* Private generated-program ABI; use a matching Y1 SDK. */\n#ifndef Y1_GENERATED_PROGRAM_H\n#define Y1_GENERATED_PROGRAM_H\n#include \"y1_aot.h\"\n#include \"platform.h\"\n#ifdef _WIN32\n#include <shellapi.h>\n#endif\n");
    print(g,g->options->plugin_module?"extern void **y1_program_objects;\n":"extern void *y1_program_objects[];\n");
    print(g,"#define o y1_program_objects\n");
    print(g,"#if Y1_AOT_ABI != %d\n#error generated program requires a matching Y1 SDK\n#endif\n",Y1_AOT_ABI);
    raw_leaf_prototypes(g);
    print(g,"#define scalar_type(...) false\n#define scalar_tree(...) false\n#define scalar_cell(...) ((YCell*)NULL)\n#define scalar_element(...) ((YCell*)NULL)\n#define scalar_eval(...) INT64_C(0)\n#define scalar_read(...) INT64_C(0)\n#define scalar_store(...) ((void)0)\n#define scalar_operation(...) INT64_C(0)\n#define scalar_opcode(...) 0\n");
    for(size_t i=0;i<g->output->modules.size;++i){YCModule*m=g->output->modules.data[i];print(g,"void %s__allocate(Y*);\nvoid %s__initialize(Y*);\n",m->symbol,m->symbol);}
    print(g,"#endif\n");close_output(g);
}
static void emit_prototypes(Graph*g,size_t unit){
    print(g,"static YValue c_call(Y*y,YNode*n){YLoc loc=n->token.loc;\n");lines(g,c_call_GENERIC,YN_CALL);print(g,"}\n");
    for(size_t i=0;i<g->size;++i)if(g->objects[i].kind==CN&&g->objects[i].unit==unit){Object*o=&g->objects[i];
        if(o->roles&1)print(g,"static YValue cv_%zu(Y*,YNode*);\n",i);
        if(o->roles&4)print(g,"static YFlow cs_%zu(Y*,YNode*);\n",i);
        if(o->roles&2)print(g,"static YCell *cp_%zu(Y*,YNode*);\n",i);
    }
}
static void emit_metadata(Graph*g,size_t unit,const char*prefix){
    size_t count=0;
    for(size_t i=0;i<g->size;++i)if(g->objects[i].unit==unit){if(count%64==0)print(g,"static void init_%zu(Y*y){\n",count/64);emit_object(g,i);if(++count%64==0)print(g,"}\n");}
    if(count%64)print(g,"}\n");size_t initializers=(count+63)/64;count=0;
    for(size_t i=0;i<g->size;++i)if(g->objects[i].unit==unit){if(count%256==0)print(g,"static void allocate_%zu(Y*y){\n",count/256);print(g,"o[%zu]=y_alloc(y,sizeof(%s));\n",i,ctypes[g->objects[i].kind]);if(++count%256==0)print(g,"}\n");}
    if(count%256)print(g,"}\n");
    print(g,"%svoid %s__allocate(Y*y){\n",unit==SIZE_MAX?"static ":"",prefix);for(size_t i=0;i<(count+255)/256;++i)print(g,"allocate_%zu(y);\n",i);print(g,"}\n");
    print(g,"%svoid %s__initialize(Y*y){\n",unit==SIZE_MAX?"static ":"",prefix);for(size_t i=0;i<initializers;++i)print(g,"init_%zu(y);\n",i);
    if(unit!=SIZE_MAX){YCModule*m=g->output->modules.data[unit];for(size_t i=0;i<m->exports.size;++i){YCExport*e=m->exports.data[i];if(e->kind){print(g,"%s=",e->symbol);reference(g,e->definition,e->kind==1?CB:CT);print(g,";\n");}}}
    print(g,"}\n");
}
static size_t import_unit(Graph *g,YEnv *scope){
    for(size_t i=0;i<g->output->modules.size;++i){
        YCModule *module=g->output->modules.data[i];
        if(module->scope==scope)return i;
    }
    return SIZE_MAX;
}
static void emit_import(Graph*g,YNode*n){
    size_t unit=import_unit(g,n->module);
    if(unit!=SIZE_MAX){
        YCModule *module=g->output->modules.data[unit];
        print(g,"%s__module_main(y);\n",module->symbol);
    }
}
static void export_declaration(Graph*g,YCExport*e,bool definition){
    if(e->kind)print(g,"%s%s *%s;\n",definition?"":"extern ",e->kind==1?"YBinding":"YType",e->symbol);
    else {print(g,"YValue %s(Y*y,YVec arguments)",e->symbol);if(!definition)print(g,";\n");else {print(g,"{YFunction*f=");reference(g,e->definition,CF);print(g,";return y_call(y,f,arguments,NULL,f->loc);}\n");}}
}
static void emit_module(Graph*g,size_t unit,YVec imports){
    YCModule*m=g->output->modules.data[unit];open_output(g,m->h_file,false);print(g,"#ifndef %s__HEADER\n#define %s__HEADER\n#include \"y1_aot.h\"\n",m->symbol,m->symbol);
    print(g,"/* Function bridges take alternating YValue* / YCell* argument entries.\n   Multi-results and returned positions use Y.results / Y.returned_position. */\n");
    for (size_t i = 0; i < m->exports.size; ++i) {
        YCExport *entry = m->exports.data[i];
        export_declaration(g, entry, false);
        if (!entry->kind && raw_leaf(entry->definition))
            raw_leaf_signature(g, entry->definition, lookup(g, entry->definition), true);
    }
    print(g,"void %s__module_main(Y*);\n#endif\n",m->symbol);close_output(g);
    open_output(g,m->c_file,true);print(g,"#include ");text(g,include_name(g,m->c_file,output_name(g->y,g->output->directory,"_program",".h")));print(g,"\n#include ");text(g,base_name(m->h_file));print(g,"\n");
    for(size_t i=0;i<imports.size;++i){
        const size_t *id=imports.data[i];
        YCModule *dependency=g->output->modules.data[*id];
        print(g,"#include ");text(g,include_name(g,m->c_file,dependency->h_file));print(g,"\n");
    }
    emit_prototypes(g,unit);
    for(size_t i=0;i<m->exports.size;++i)if(((YCExport*)m->exports.data[i])->kind)export_declaration(g,m->exports.data[i],true);
    emit_metadata(g,unit,m->symbol);emit_operations(g,unit);
    for(size_t i=0;i<m->exports.size;++i)if(!((YCExport*)m->exports.data[i])->kind)export_declaration(g,m->exports.data[i],true);
    print(g,"void %s__module_main(Y*y){YModule*m=",m->symbol);reference(g,m->module,CM);print(g,";if(m->executed)return;m->executed=true;YEnv*saved=y->current;y->current=m->scope;y_exec(y,");reference(g,m->root,CN);print(g,");y->current=saved;}\n");finish_source(g,m->c_file);
}

static void emit_dependencies(Graph *g,size_t unit,YVec *imports,unsigned char *state,
                              void (*emit)(Graph *,size_t,YVec)){
    if(state[unit]==2)return;
    YCModule *module=g->output->modules.data[unit];
    if(state[unit]==1)y_fail(g->y,(YLoc){module->file,1,1},"cyclic source module dependency");
    state[unit]=1;
    for(size_t i=0;i<imports[unit].size;++i){
        const size_t *dependency=imports[unit].data[i];
        emit_dependencies(g,*dependency,imports,state,emit);
    }
    emit(g,unit,imports[unit]);
    state[unit]=2;
}

static void emit_modules(Graph *g,void (*emit)(Graph *,size_t,YVec)){
    size_t count=g->output->modules.size;
    YVec *imports=y_alloc(g->y,count*sizeof(*imports));
    size_t *ids=y_alloc(g->y,count*sizeof(*ids));
    unsigned char *state=y_alloc(g->y,count);
    for(size_t i=0;i<count;++i)ids[i]=i;
    for(size_t i=0;i<g->size;++i){
        Object *object=&g->objects[i];
        if(object->kind!=CN||object->unit>=count)continue;
        YNode *node=object->pointer;
        if(node->kind!=YN_IMPORT||!node->module)continue;
        size_t dependency=import_unit(g,node->module);
        if(dependency==SIZE_MAX)continue;
        YVec *direct=&imports[object->unit];
        size_t existing=0;
        while(existing<direct->size&&direct->data[existing]!=&ids[dependency])++existing;
        if(existing==direct->size)y_push(g->y,direct,&ids[dependency]);
    }
    for(size_t i=0;i<count;++i)emit_dependencies(g,i,imports,state,emit);
}
