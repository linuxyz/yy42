#include "y1_std.h"
#ifdef _WIN32
__declspec(dllexport)
#endif
Y1Status y1_extension_test(const Y1RuntimeAPI *api,Y1Context *ctx,Y1String text,Y1String *out) {
    if(!api || api->abi_version!=Y1_RUNTIME_ABI_VERSION || api->struct_size<sizeof(*api))
        return Y1_ERROR_ABI;
    const Y1StdAPI *standard=api->standard_api(Y1_STD_ABI_VERSION);
    if(!standard||standard->struct_size<sizeof(*standard)) return Y1_ERROR_ABI;
    const Y1CoreAPI *core=api->core_api(Y1_CORE_ABI_VERSION);
    if(!core||core->struct_size<sizeof(*core)) return Y1_ERROR_ABI;
    double root;
    Y1Status root_status=core->y1_math_sqrt(ctx,9,&root);
    if(root_status) return root_status;
    if(root!=3) return Y1_ERROR_RANGE;
    Y1String formatted;
    Y1Status format_status=standard->y1_sprintf_i64(ctx,(Y1String){"%04d",4},42,&formatted);
    if(format_status) return format_status;
    api->release(ctx,(void *)formatted.data);
    int32_t count;
    Y1Status status=api->str_length(ctx,text,&count);
    if(status) return status;
    return api->str_reverse(ctx,text,out);
}
