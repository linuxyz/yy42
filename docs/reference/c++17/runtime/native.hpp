#pragma once
#include "y1.hpp"
#include <cstring>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include "ffi.h"

namespace y1 {
struct Native {
    void*ffi_library=nullptr;
    using Prep=ffi_status(*)(ffi_cif*,ffi_abi,unsigned,ffi_type*,ffi_type**);
    using Invoke=void(*)(ffi_cif*,void(*)(),void*,void**);
    Prep prepare=nullptr;Invoke invoke=nullptr;
    std::map<std::string,void*>libraries;std::map<std::string,ffi_type*>scalar;
    std::map<std::string,std::string>library_paths;bool configured=false;
    struct Call {ffi_cif cif{};std::vector<ffi_type*>args;ffi_type*result=nullptr;std::vector<std::unique_ptr<ffi_type>>types;std::vector<std::unique_ptr<ffi_type*[]>>elements;};
    std::map<Function*,std::unique_ptr<Call>>calls;
    Native();~Native();
    void*symbol(void*,const std::string&,const Loc&);void*library(const std::string&,const Loc&);
    ffi_type*type(TP,Call&,const Loc&);void link(Function*,Program&);
    void pack(const Value&,TP,uint8_t*,Program&,const Loc&);Value unpack(const uint8_t*,TP,VM&,const Loc&);
    std::vector<Value>call(Function*,const std::vector<Value>&,VM&,const Loc&);
};
}
