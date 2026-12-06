#include "internal.h"
#include <stdio.h>
#include <string.h>
#include <limits.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#else
#include <unistd.h>
#endif
struct Y1File { Y1Resource resource; FILE *stream; };
static bool close_file(Y1Resource *resource) {
    Y1File *file=(Y1File *)resource; bool ok=fclose(file->stream)==0; file->stream=NULL; return ok;
}
static Y1Status valid(Y1Context *ctx,Y1File *file) {
    return y1_rt_resource_check(ctx,(Y1Resource *)file,Y1_RESOURCE_FILE,false);
}
Y1Status y1_file_open(Y1Context *ctx, Y1String path, Y1String mode, Y1File **out) {
    int32_t ignored;
    Y1Status status = y1_str_length(ctx,path,&ignored);
    if (status) return status;
    if (path.size && memchr(path.data,0,path.size)) return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"OS text contains NUL");
    char binary[5]; size_t n = 0; bool plus = false, b = false;
    if (!mode.size || mode.size > 3 || !strchr("rwa",mode.data[0]) || !mode.data[0])
        return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"invalid file mode");
    binary[n++] = mode.data[0];
    for (size_t i = 1; i < mode.size; ++i) {
        if (mode.data[i] == '+' && !plus) { plus = true; binary[n++] = '+'; }
        else if (mode.data[i] == 'b' && !b) b = true;
        else return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"invalid file mode");
    }
    binary[n++] = 'b'; binary[n] = 0;
    FILE *stream;
#ifdef _WIN32
    if (path.size > INT_MAX) return y1_rt_error(ctx,Y1_ERROR_RANGE,"OS path too long");
    int length = path.size ? MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path.data,(int)path.size,NULL,0) : 0;
    if (!length && path.size) return y1_rt_error(ctx,Y1_ERROR_UTF8,"invalid UTF-8");
    wchar_t *wide = y1_alloc(ctx,((size_t)length+1)*sizeof(*wide));
    if (!wide) return Y1_ERROR_MEMORY;
    if (length) MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path.data,(int)path.size,wide,length);
    wchar_t wmode[5]; for (size_t i=0;i<=n;++i) wmode[i]=(wchar_t)binary[i];
    stream = _wfopen(wide,wmode); y1_free(ctx,wide);
#else
    if (path.size == SIZE_MAX) return y1_rt_error(ctx,Y1_ERROR_MEMORY,"allocation overflow");
    char *name = y1_alloc(ctx,path.size+1); if (!name) return Y1_ERROR_MEMORY;
    if (path.size) memcpy(name,path.data,path.size);
    stream = fopen(name,binary); y1_free(ctx,name);
#endif
    *out = NULL;
    if (!stream) return Y1_OK;
    Y1File *file = y1_alloc(ctx,sizeof(*file));
    if (!file) { fclose(stream); return Y1_ERROR_MEMORY; }
    file->stream=stream; y1_rt_resource_init(ctx,&file->resource,Y1_RESOURCE_FILE,close_file);
    *out=file; return Y1_OK;
}
Y1Status y1_file_close(Y1Context *ctx, Y1File *file, bool *closed) {
    Y1Status status=y1_rt_resource_check(ctx,(Y1Resource *)file,Y1_RESOURCE_FILE,true);
    return status?status:y1_resource_close(ctx,(Y1Resource *)file,closed);
}
Y1Status y1_file_read(Y1Context *ctx, Y1File *file, void *buffer, size_t count, size_t *read) {
    Y1Status status=valid(ctx,file); if(status) return status;
    *read=count?fread(buffer,1,count,file->stream):0;
    return ferror(file->stream) ? y1_rt_error(ctx,Y1_ERROR_IO,"file read failed") : Y1_OK;
}
Y1Status y1_file_write(Y1Context *ctx, Y1File *file, const void *buffer, size_t count, size_t *written) {
    Y1Status status=valid(ctx,file); if(status) return status;
    *written=count?fwrite(buffer,1,count,file->stream):0;
    return *written != count ? y1_rt_error(ctx,Y1_ERROR_IO,"file write failed") : Y1_OK;
}
Y1Status y1_file_seek(Y1Context *ctx,Y1File *file,int64_t offset,int32_t origin,bool *out) {
    Y1Status status=valid(ctx,file); if(status) return status;
    if(origin<0||origin>2) return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"invalid seek origin");
    int origins[]={SEEK_SET,SEEK_CUR,SEEK_END};
#ifdef _WIN32
    *out=_fseeki64(file->stream,offset,origins[origin])==0;
#else
    *out=fseeko(file->stream,(off_t)offset,origins[origin])==0;
#endif
    return Y1_OK;
}
Y1Status y1_file_tell(Y1Context *ctx,Y1File *file,int64_t *out) {
    Y1Status status=valid(ctx,file); if(status) return status;
#ifdef _WIN32
    *out=_ftelli64(file->stream);
#else
    *out=ftello(file->stream);
#endif
    return Y1_OK;
}
Y1Status y1_file_flush(Y1Context *ctx,Y1File *file,bool *out) {
    Y1Status status=valid(ctx,file); if(status) return status;
    *out=fflush(file->stream)==0; return Y1_OK;
}
Y1Status y1_file_eof(Y1Context *ctx,Y1File *file,bool *out) {
    Y1Status status=valid(ctx,file); if(status) return status;
    *out=feof(file->stream)!=0; return Y1_OK;
}
Y1Status y1_file_fileno(Y1Context *ctx,Y1File *file,int32_t *out) {
    Y1Status status=valid(ctx,file); if(status) return status;
#ifdef _WIN32
    *out=_fileno(file->stream);
#else
    *out=fileno(file->stream);
#endif
    return Y1_OK;
}
Y1Status y1_file_binmode(Y1Context *ctx,Y1File *file,bool *out) {
    Y1Status status=valid(ctx,file); if(status) return status;
#ifdef _WIN32
    *out=_setmode(_fileno(file->stream),_O_BINARY)!=-1;
#else
    *out=true;
#endif
    return Y1_OK;
}
Y1Status y1_file_line(Y1Context *ctx,Y1File *file,bool one,Y1String *out,bool *more) {
    Y1Status status=valid(ctx,file); if(status) return status;
    size_t n=0,capacity=128; char *buffer=y1_alloc(ctx,capacity);
    if(!buffer) return Y1_ERROR_MEMORY;
    int ch=fgetc(file->stream),remaining=ch<128?1:ch<224?2:ch<240?3:4;
    *more=ch!=EOF;
    while(ch!=EOF) {
        if(!one&&(ch=='\n'||ch=='\r')) {
            if(ch=='\r') { int next=fgetc(file->stream); if(next!='\n'&&next!=EOF) ungetc(next,file->stream); }
            break;
        }
        if(n+1==capacity) {
            if(capacity>SIZE_MAX/2) { status=y1_rt_error(ctx,Y1_ERROR_MEMORY,"allocation overflow"); goto done; }
            char *larger=y1_alloc(ctx,capacity*2);
            if(!larger) { status=Y1_ERROR_MEMORY; goto done; }
            memcpy(larger,buffer,n); y1_free(ctx,buffer); buffer=larger; capacity*=2;
        }
        buffer[n++]=(char)ch;
        if(one&&!--remaining) break;
        ch=fgetc(file->stream);
    }
    if(ferror(file->stream)) { status=y1_rt_error(ctx,Y1_ERROR_IO,"file read failed"); goto done; }
    buffer[n]=0; int32_t ignored;
    status=y1_str_length(ctx,(Y1String){buffer,n},&ignored);
    if(!status) { *out=(Y1String){buffer,n}; return Y1_OK; }
done:
    y1_free(ctx,buffer); return status;
}

Y1Status y1_io_console_in(Y1Context *ctx,Y1String *out,bool *more) {
    Y1File file={0}; file.resource.owner=ctx; file.resource.kind=Y1_RESOURCE_FILE; file.stream=stdin;
    return y1_file_line(ctx,&file,false,out,more);
}
