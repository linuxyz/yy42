#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#ifdef _WIN32
#define API __declspec(dllexport)
#else
#define API __attribute__((visibility("default")))
#endif
typedef struct { int32_t x; int32_t y; } Point;
static int32_t releases = 0;
static int32_t event_log = 0;
API int32_t add_i32(int32_t a,int32_t b){return a+b;}
API int64_t add_i64(int64_t a,int64_t b){return a+b;}
API double mul_f64(double a,double b){return a*b;}
API Point origin(void){Point p={2,3};return p;}
API int32_t dist2(Point p){return p.x*p.x+p.y*p.y;}
API void* acquire(void){return malloc(16);}
API int32_t release(void*p){++releases;event_log=event_log*10+2;free(p);return 7;}
API int32_t release_count(void){return releases;}
API int32_t utf8_length(const char*p){return (int32_t)strlen(p);}
API int32_t bstr_length(const uint16_t*p){uint32_t n=0;memcpy(&n,((const char*)p)-4,4);return (int32_t)(n/2);}
API void* null_pointer(void){return NULL;}
API double not_finite(void){volatile double zero=0.0;return 1.0/zero;}

API void note(int32_t n){event_log=event_log*10+n;}
API int32_t events(void){return event_log;}
API uint8_t bad_bool(void){return 2;}
API const char* bad_utf8(void){static const char bytes[]={ (char)0xff,0 };return bytes;}
API uint64_t native_sizeof_long(void){return (uint64_t)sizeof(long);}
API uint64_t native_sizeof_size_t(void){return (uint64_t)sizeof(size_t);}
API long echo_long(long value){return value;}
