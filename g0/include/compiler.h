#ifndef Y1_COMPILER_H
#define Y1_COMPILER_H
#include "y1_aot.h"
typedef struct {
    int optimization;
    unsigned checks;
    bool fast_float, emit_only, keep_c, shared, embedded_entry;
    const char *cc,*output,*entry,*stdlib;
    const char *plugin_module;
} YCOptions;
typedef struct {
    const char *name,*symbol,*signature;
    int kind; /* 0: function bridge; 1: binding; 2: type */
    void *definition;
} YCExport;
typedef struct {
    const char *file,*logical,*symbol,*c_file,*h_file;
    YEnv *scope;
    YNode *root;
    YModule *module;
    YVec exports;
} YCModule;
typedef struct {
    const char *source,*file,*name;
} YCResource;
typedef struct YCOutput {
    const char *directory,*main_file;
    bool direct;
    const char *configuration;
    const char *tool_directory;
    YVec sources,files,modules,objects;
    YVec resources;
    YVec tool_files,tool_arguments;
    size_t staged_files;
    void (*source_ready)(Y *,struct YCOutput *,const char *,void *);
    void *source_context;
} YCOutput;
char *y_c_escape(Y *,const char *);
char *y_c_relative(Y *,const char *,const char *);
void y_c_exports(Y *,YCOutput *);
const char *y_c_type_signature(Y *,YCOutput *,YType *);
const char *y_c_record_name(Y *,YType *);
const char *y_c_function_signature(Y *,YCOutput *,YFunction *);
void y_c_libraries(Y *,YCOutput *);
void y_c_copy(Y *,const char *,const char *,bool);
void y_c_clean(Y *,YVec,const char *);
YVec y_c_stage(Y *,YVec,YCOutput *,bool);
void y_emit_c(Y *,YNode *,const char *,const YCOptions *,YCOutput *);
#endif
