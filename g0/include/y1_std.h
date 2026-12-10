#ifndef Y1_STD_H
#define Y1_STD_H
#include "y1_runtime.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct Y1Directory Y1Directory;
typedef struct Y1Socket Y1Socket;
typedef struct Y1Child Y1Child;
typedef struct { const unsigned char *data; size_t size; } Y1Bytes;
typedef struct { const Y1String *data; size_t size; } Y1Strings;
typedef struct { Y1Socket *const *data; size_t size; } Y1Sockets;
typedef struct { bool exists; int64_t size; bool file, directory; } Y1Stat;
typedef struct { int32_t code; Y1Bytes output, error; } Y1ProcessResult;
typedef struct {
    void *user;
    Y1Status (*readline)(void *,Y1Context *,Y1String *,bool *);
    Y1Status (*write)(void *,Y1Context *,bool error_stream,Y1String);
} Y1Streams;
/* Results are owned by ctx unless explicitly described as borrowed. Containers
 * and each allocated element can be released with y1_free. Never free handles.
 * Inputs are borrowed for the duration of the call. */
Y1_API void y1_context_set_streams(Y1Context *,const Y1Streams *); /* NULL restores console. */
Y1_API Y1Status y1_context_set_args(Y1Context *,Y1Strings);
Y1_API Y1Status y1_io_in(Y1Context *,Y1String *,bool *);
Y1_API Y1Status y1_io_out(Y1Context *,Y1String);
Y1_API Y1Status y1_io_err(Y1Context *,Y1String);
Y1_API Y1Status y1_io_out_i32(Y1Context *,int32_t);
Y1_API Y1Status y1_io_err_i32(Y1Context *,int32_t);
Y1_API Y1Status y1_assert(Y1Context *,bool,Y1String message);
Y1_API Y1Status y1_chr(Y1Context *,Y1Int,uint32_t *);
Y1_API Y1Status y1_ord_char(Y1Context *,uint32_t,uint32_t *);
Y1_API Y1Status y1_ord_str(Y1Context *,Y1String,uint32_t *);
Y1_API Y1Status y1_sprintf_i64(Y1Context *,Y1String,int64_t,Y1String *);
Y1_API Y1Status y1_sprintf_f64(Y1Context *,Y1String,double,Y1String *);
Y1_API Y1Status y1_sprintf_str(Y1Context *,Y1String,Y1String,Y1String *);
Y1_API Y1Status y1_sprintf_char(Y1Context *,Y1String,uint32_t,Y1String *);

Y1_API Y1Status y1_fs_absolute(Y1Context *,Y1String,Y1String *);
Y1_API Y1Status y1_fs_canonical(Y1Context *,Y1String,Y1String *);
Y1_API Y1Status y1_fs_join(Y1Context *,Y1String,Y1String,Y1String *);
Y1_API Y1Status y1_fs_parent(Y1Context *,Y1String,Y1String *);
Y1_API Y1Status y1_fs_filename(Y1Context *,Y1String,Y1String *);
Y1_API Y1Status y1_fs_extension(Y1Context *,Y1String,Y1String *);
Y1_API Y1Status y1_fs_is_absolute(Y1Context *,Y1String,bool *);
Y1_API Y1Status y1_dir_open(Y1Context *,Y1String,Y1Directory **);
Y1_API Y1Status y1_dir_close(Y1Context *,Y1Directory *,bool *);
Y1_API Y1Status y1_dir_read(Y1Context *,Y1Directory *,Y1String *,bool *);
Y1_API Y1Status y1_dir_rewind(Y1Context *,Y1Directory *);
Y1_API Y1Status y1_dir_seek(Y1Context *,Y1Directory *,int32_t);
Y1_API Y1Status y1_dir_tell(Y1Context *,Y1Directory *,int32_t *);
Y1_API Y1Status y1_fs_stat(Y1Context *,Y1String,Y1Stat *);
Y1_API Y1Status y1_fs_lstat(Y1Context *,Y1String,Y1Stat *);
Y1_API Y1Status y1_fs_exists(Y1Context *,Y1String,bool *);
Y1_API Y1Status y1_fs_isfile(Y1Context *,Y1String,bool *);
Y1_API Y1Status y1_fs_isdir(Y1Context *,Y1String,bool *);
Y1_API Y1Status y1_fs_mkdir(Y1Context *,Y1String,bool *);
Y1_API Y1Status y1_fs_rmdir(Y1Context *,Y1String,bool *);
Y1_API Y1Status y1_fs_unlink(Y1Context *,Y1String,bool *);
Y1_API Y1Status y1_fs_rename(Y1Context *,Y1String,Y1String,bool *);
Y1_API Y1Status y1_fs_chdir(Y1Context *,Y1String,bool *);
Y1_API Y1Status y1_fs_cwd(Y1Context *,Y1String *);
Y1_API Y1Status y1_fs_chmod(Y1Context *,Y1String,int32_t,bool *);
Y1_API Y1Status y1_fs_truncate(Y1Context *,Y1String,int64_t,bool *);
Y1_API Y1Status y1_fs_link(Y1Context *,Y1String,Y1String,bool *);
Y1_API Y1Status y1_fs_symlink(Y1Context *,Y1String,Y1String,bool *);
Y1_API Y1Status y1_fs_readlink(Y1Context *,Y1String,Y1String *);
Y1_API Y1Status y1_fs_glob(Y1Context *,Y1String,Y1Strings *);

Y1_API Y1Status y1_socket_open(Y1Context *,Y1String family,Y1String kind,Y1Socket **);
Y1_API Y1Status y1_socket_pair(Y1Context *,Y1Socket **,Y1Socket **);
Y1_API Y1Status y1_socket_close(Y1Context *,Y1Socket *,bool *);
Y1_API Y1Status y1_socket_bind(Y1Context *,Y1Socket *,Y1String,int32_t,bool *);
Y1_API Y1Status y1_socket_connect(Y1Context *,Y1Socket *,Y1String,int32_t,bool *);
Y1_API Y1Status y1_socket_listen(Y1Context *,Y1Socket *,int32_t,bool *);
Y1_API Y1Status y1_socket_accept(Y1Context *,Y1Socket *,Y1Socket **);
Y1_API Y1Status y1_socket_send(Y1Context *,Y1Socket *,Y1Bytes,int32_t flags,int32_t *);
Y1_API Y1Status y1_socket_recv(Y1Context *,Y1Socket *,int32_t count,int32_t flags,Y1Bytes *);
Y1_API Y1Status y1_socket_getpeername(Y1Context *,Y1Socket *,Y1String *,int32_t *);
Y1_API Y1Status y1_socket_getsockname(Y1Context *,Y1Socket *,Y1String *,int32_t *);
Y1_API Y1Status y1_socket_setsockopt(Y1Context *,Y1Socket *,Y1String,int32_t,bool *);
Y1_API Y1Status y1_socket_getsockopt(Y1Context *,Y1Socket *,Y1String,int32_t *);
Y1_API Y1Status y1_socket_shutdown(Y1Context *,Y1Socket *,int32_t,bool *);
/* Ready lists borrow the original handles, preserving their identity and order. */
Y1_API Y1Status y1_socket_select(Y1Context *,Y1Sockets,Y1Sockets,int32_t,Y1Sockets *,Y1Sockets *);

Y1_API Y1Status y1_process_args(Y1Context *,Y1Strings *); /* borrowed until set_args/destroy */
Y1_API Y1Status y1_process_is_terminal(Y1Context *,int32_t,bool *);
Y1_API Y1Status y1_process_pid(Y1Context *,uint64_t *);
Y1_API Y1Status y1_process_env(Y1Context *,Y1String,Y1String *,bool *);
Y1_API Y1Status y1_process_executable(Y1Context *,Y1String *);
Y1_API Y1Status y1_process_run_bytes(Y1Context *,Y1Strings,Y1Bytes,Y1String directory,Y1ProcessResult *);
Y1_API Y1Status y1_process_run(Y1Context *,Y1Strings,Y1String input,Y1String directory,Y1ProcessResult *);
/* Child stdin is closed. Completion writes the index in the supplied list.
 * Waiting consumes the handle. Context destruction reaps outstanding children. */
Y1_API Y1Status y1_process_start(Y1Context *,Y1Strings,Y1String output,Y1String error,Y1Child **);
Y1_API Y1Status y1_process_wait_any(Y1Context *,Y1Child *const *,size_t,int32_t *index,int32_t *code);
#define Y1_STD_ABI_VERSION 1u
typedef struct Y1StdAPI {
    uint32_t abi_version,struct_size;
#define Y1_STD_API(result,name,params) result (*y1_##name) params;
#include "y1_std_api.inc"
#undef Y1_STD_API
} Y1StdAPI;
Y1_API const Y1StdAPI *y1_std_api(uint32_t version);
#ifdef __cplusplus
}
#endif
#endif
