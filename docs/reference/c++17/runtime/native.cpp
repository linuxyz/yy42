#include "native.hpp"
#include <fstream>

namespace y1 {
static void*open_library(const std::string&name){
#ifdef _WIN32
    auto s=utf16(decode_utf8(name));return reinterpret_cast<void*>(LoadLibraryW(reinterpret_cast<const wchar_t*>(s.c_str())));
#else
    return dlopen(name.c_str(),RTLD_NOW|RTLD_LOCAL);
#endif
}
static void*lookup_symbol(void*lib,const char*name){
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(lib),name));
#else
    return dlsym(lib,name);
#endif
}
Native::Native(){
    const char*override_path=std::getenv("YY42_LIBFFI");if(override_path)ffi_library=open_library(override_path);
#ifdef _WIN32
    if(!ffi_library)ffi_library=open_library("libffi-8.dll");
#else
    if(!ffi_library)ffi_library=open_library("libffi.so.8");if(!ffi_library)ffi_library=open_library("libffi.so");
#endif
    if(ffi_library){prepare=reinterpret_cast<Prep>(lookup_symbol(ffi_library,"ffi_prep_cif"));invoke=reinterpret_cast<Invoke>(lookup_symbol(ffi_library,"ffi_call"));for(auto n:{"void","sint8","uint8","sint16","uint16","sint32","uint32","sint64","uint64","float","double","pointer"})scalar[n]=static_cast<ffi_type*>(lookup_symbol(ffi_library,(std::string("ffi_type_")+n).c_str()));}
}
Native::~Native(){for(auto&l:libraries){
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(l.second));
#else
    dlclose(l.second);
#endif
    }if(ffi_library){
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(ffi_library));
#else
    dlclose(ffi_library);
#endif
    }}
void*Native::symbol(void*lib,const std::string&name,const Loc&p){void*out=lookup_symbol(lib,name.c_str());if(!out)fail(p,"cannot resolve external symbol: "+name);return out;}
void*Native::library(const std::string&name,const Loc&p){auto it=libraries.find(name);if(it!=libraries.end())return it->second;std::string filename=name;auto mapping=library_paths.find(name.empty()?"c":name);if(mapping!=library_paths.end())filename=mapping->second;
#ifdef _WIN32
    if(name.empty()&&mapping==library_paths.end())filename="ucrtbase.dll";
#else
    if(name.empty()&&mapping==library_paths.end())filename="libc.so.6";
#endif
    void*lib=open_library(filename);if(!lib&&!name.empty()&&mapping==library_paths.end()){
#ifdef _WIN32
        lib=open_library(name+".dll");
#else
        lib=open_library("lib"+name+".so");
#endif
    }if(!lib)fail(p,"cannot load external library: "+filename);libraries[name]=lib;return lib;
}
ffi_type*Native::type(TP t,Call&c,const Loc&p){if(t->kind==Kind::Void)return scalar.at("void");if(t->kind==Kind::Bool)return scalar.at("uint8");if(t->kind==Kind::Int)return scalar.at((t->sign?"sint":"uint")+std::to_string(t->bits));if(t->kind==Kind::Float)return scalar.at(t->bits==32?"float":"double");if(t->kind==Kind::External)return scalar.at("pointer");
    if(t->kind==Kind::Struct||t->kind==Kind::Array){std::vector<ffi_type*>elements;if(t->kind==Kind::Struct){for(auto&f:t->fields)elements.push_back(type(f.type,c,p));}else{size_t n=1;for(auto d:t->shape)n*=size_t(d);for(size_t i=0;i<n;++i)elements.push_back(type(t->element,c,p));}auto data=std::make_unique<ffi_type*[]>(elements.size()+1);for(size_t i=0;i<elements.size();++i)data[i]=elements[i];data[elements.size()]=nullptr;auto out=std::make_unique<ffi_type>();out->size=0;out->alignment=0;out->type=FFI_TYPE_STRUCT;out->elements=data.get();auto result=out.get();c.elements.push_back(std::move(data));c.types.push_back(std::move(out));return result;}fail(p,"unsupported C ABI type");
}
void Native::link(Function*f,Program&program){if(calls.count(f))return;
    if(!configured){configured=true;std::ifstream config(program.stdlib/"libraries.conf");std::string line;while(std::getline(config,line)){if(line.empty()||line[0]=='#')continue;auto split=line.find('=');if(split==std::string::npos)fail(f->loc,"invalid library mapping");auto trim=[](std::string text){auto first=text.find_first_not_of(" \t\r"),last=text.find_last_not_of(" \t\r");return first==std::string::npos?std::string():text.substr(first,last-first+1);};std::string key=trim(line.substr(0,split)),value=trim(line.substr(split+1));if(key.empty()||value.empty())fail(f->loc,"invalid library mapping");if(value.rfind("./",0)==0||value.rfind("../",0)==0)value=(program.stdlib/fs::u8path(value)).u8string();library_paths[key]=value;}}
if(!prepare||!invoke)fail(f->loc,"libffi runtime unavailable; place libffi-8.dll beside yy42 or set YY42_LIBFFI");auto c=std::make_unique<Call>();for(auto&p:f->params)c->args.push_back(type(p.type,*c,f->loc));c->result=type(f->results.empty()?program.named("void"):f->results[0],*c,f->loc);
#ifdef _WIN32
    ffi_abi abi=FFI_WIN64;
#else
    ffi_abi abi=FFI_DEFAULT_ABI;
#endif
    auto status=prepare(&c->cif,abi,unsigned(c->args.size()),c->result,c->args.data());if(status!=FFI_OK)fail(f->loc,"libffi rejected function ABI");for(size_t i=0;i<f->params.size();++i)if(f->params[i].type->kind==Kind::Struct){auto l=program.layout(f->params[i].type,f->loc);if(c->args[i]->size!=l.first||c->args[i]->alignment!=l.second)fail(f->loc,"structure layout differs from native ABI");}
    f->native_symbol=symbol(library(f->library,f->loc),f->external_symbol.empty()?f->name:f->external_symbol,f->loc);calls[f]=std::move(c);
}
void Native::pack(const Value&v,TP t,uint8_t*out,Program&program,const Loc&p){
    if(t->kind==Kind::Int){uint64_t n=v.integer.low();if(v.integer.negative)n=uint64_t(0)-n;std::memcpy(out,&n,size_t(t->bits/8));return;}
    if(t->kind==Kind::Bool){*out=v.boolean?1:0;return;}if(t->kind==Kind::Float){if(t->bits==32){float n=float(v.real);std::memcpy(out,&n,4);}else std::memcpy(out,&v.real,8);return;}
    if(t->kind==Kind::Struct){size_t offset=0;for(size_t i=0;i<t->fields.size();++i){auto ft=t->fields[i].type;auto l=program.layout(ft,p);offset=(offset+l.second-1)/l.second*l.second;pack(v.aggregate->items[i]->value,ft,out+offset,program,p);offset+=l.first;}return;}
    if(t->kind==Kind::Array){auto l=program.layout(t->element,p);for(size_t i=0;i<v.aggregate->items.size();++i)pack(v.aggregate->items[i]->value,t->element,out+i*l.first,program,p);return;}
    fail(p,"cannot marshal native value");
}
Value Native::unpack(const uint8_t*in,TP t,VM&vm,const Loc&p){Value v;v.type=t;if(t->kind==Kind::Int){uint64_t n=0;std::memcpy(&n,in,size_t(t->bits/8));Integer value=Integer::parse(std::to_string(n));if(t->sign&&value.bit(t->bits-1))value=value-Integer::pow2(t->bits);return vm.integer(value,t,p);}if(t->kind==Kind::Bool){if(*in>1)fail(p,"invalid native bool representation");v.boolean=*in!=0;return v;}if(t->kind==Kind::Float){if(t->bits==32){float n;std::memcpy(&n,in,4);v.real=n;}else std::memcpy(&v.real,in,8);if(!std::isfinite(v.real))fail(p,"non-finite native float");if(v.real==0)v.real=0;return v;}if(t->kind==Kind::External){void*ptr=nullptr;std::memcpy(&ptr,in,sizeof(ptr));if(!ptr)return v;v=vm.object(t);vm.get(v.object,p).pointer=ptr;return v;}
    v=vm.defaults(t);if(t->kind==Kind::Struct){size_t offset=0;for(size_t i=0;i<t->fields.size();++i){auto ft=t->fields[i].type;auto l=vm.program.layout(ft,p);offset=(offset+l.second-1)/l.second*l.second;v.aggregate->items[i]->value=unpack(in+offset,ft,vm,p);offset+=l.first;}}else if(t->kind==Kind::Array){auto l=vm.program.layout(t->element,p);for(size_t i=0;i<v.aggregate->items.size();++i)v.aggregate->items[i]->value=unpack(in+i*l.first,t->element,vm,p);}return v;
}
std::vector<Value>Native::call(Function*f,const std::vector<Value>&args,VM&vm,const Loc&p){auto it=calls.find(f);if(it==calls.end())fail(p,"unlinked external call");auto&c=*it->second;std::vector<std::vector<uint8_t>>storage;std::vector<void*>pointers;
    for(size_t i=0;i<args.size();++i){storage.emplace_back(std::max<size_t>(16,c.args[i]->size),0);if(f->params[i].type->kind==Kind::External){void*ptr=args[i].object?vm.get(args[i].object,p).pointer:nullptr;std::memcpy(storage.back().data(),&ptr,sizeof(ptr));}else pack(args[i],f->params[i].type,storage.back().data(),vm.program,p);pointers.push_back(storage.back().data());}
    std::vector<uint8_t>result(std::max<size_t>(16,c.result->size),0);invoke(&c.cif,reinterpret_cast<void(*)()>(f->native_symbol),result.data(),pointers.data());if(f->results.empty())return {};return {unpack(result.data(),f->results[0],vm,p)};
}
}
