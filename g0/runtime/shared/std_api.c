#include "y1_std.h"
const Y1CoreAPI *y1_core_api(uint32_t version) {
    static const Y1CoreAPI api={Y1_CORE_ABI_VERSION,sizeof(Y1CoreAPI),
#define Y1_CORE_API(result,name,params) y1_##name,
#include "y1_core_api.inc"
#undef Y1_CORE_API
    };
    return version==api.abi_version?&api:NULL;
}
const Y1StdAPI *y1_std_api(uint32_t version) {
    static const Y1StdAPI api={Y1_STD_ABI_VERSION,sizeof(Y1StdAPI),
#define Y1_STD_API(result,name,params) y1_##name,
#include "y1_std_api.inc"
#undef Y1_STD_API
    };
    return version==api.abi_version?&api:NULL;
}
