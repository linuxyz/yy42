#ifndef Y1_RUNTIME_INTERNAL_H
#define Y1_RUNTIME_INTERNAL_H
#include "y1_std.h"
enum {Y1_RESOURCE_FILE=1,Y1_RESOURCE_DIRECTORY,Y1_RESOURCE_SOCKET,Y1_RESOURCE_CHILD};
enum {Y1_CHILD_WAIT_LIMIT=64};
struct Y1Resource {
    Y1Context *owner;
    Y1Resource *next;
    int kind;
    bool closed;
    bool (*close)(Y1Resource *);
};
typedef struct Y1Allocation Y1Allocation;
struct Y1Context {
    Y1Allocator allocator;
    Y1Allocation *allocations;
    Y1Resource *resources;
    Y1Strings args;
    Y1Streams streams;
    bool sockets_started;
    uint64_t random_state;
    char error[1024];
};
Y1Status y1_rt_error(Y1Context *, Y1Status, const char *);
void y1_rt_resource_init(Y1Context *,Y1Resource *,int,bool (*)(Y1Resource *));
Y1Status y1_rt_resource_check(Y1Context *,Y1Resource *,int,bool);
Y1Status y1_rt_copy(Y1Context *,Y1String,Y1String *);
Y1Status y1_rt_os_text(Y1Context *,Y1String,char **);
Y1Status y1_rt_validate(Y1Context *,Y1String);
char *y1_rt_string(Y1Context *,const char *,size_t);
#ifdef _WIN32
#include <wchar.h>
Y1Status y1_rt_wide(Y1Context *,Y1String,wchar_t **);
Y1Status y1_rt_narrow(Y1Context *,const wchar_t *,Y1String *);
#endif
#endif
