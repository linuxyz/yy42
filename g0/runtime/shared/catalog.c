#include "y1_runtime.h"
#define Y_BUILTIN(id,module,signature,handler,effects) {#id,module,signature,NULL,NULL,effects},
#define Y_RUNTIME(id,module,signature,kind,symbol,effects) {#id,module,signature,#symbol,#kind,effects},
static const Y1BuiltinInfo builtins[] = {
#include "../../builtins/table.def"
};
#undef Y_RUNTIME
#undef Y_BUILTIN
const Y1BuiltinInfo *y1_builtin_catalog(size_t *count) {
    *count=sizeof(builtins)/sizeof(*builtins); return builtins;
}
