#include "builtins/registry.hpp"
#include <clocale>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <io.h>
#include <fcntl.h>
#endif

namespace y1 {
int run_cli(int argc,char**argv){std::setlocale(LC_ALL,"");
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);_setmode(_fileno(stdout),_O_BINARY);_setmode(_fileno(stderr),_O_BINARY);SetConsoleOutputCP(CP_UTF8);SetConsoleCP(CP_UTF8);
#endif
    bool check=false,repl=false;fs::path stdlib=fs::absolute(fs::u8path(argv[0])).parent_path()/"lib",entry;std::vector<std::string>args;bool warnings=true;
    for(int i=1;i<argc;++i){std::string a=argv[i];if(!entry.empty()){args.push_back(a);continue;}if(a=="repl"){repl=true;continue;}if(a=="--check"){check=true;continue;}if(a=="--no-warnings"){warnings=false;continue;}if(a=="--stdlib"){if(++i==argc){std::cerr<<"--stdlib requires a path\n";return 1;}stdlib=fs::u8path(argv[i]);continue;}if(a=="--list-builtins"){try{Program program(stdlib);program.builtin_registry->write_json(std::cout);return 0;}catch(const std::exception& e){std::cerr<<"yy42: error: "<<e.what()<<"\n";return 1;}}if(a=="--emit-builtin-modules"){if(++i==argc){std::cerr<<"--emit-builtin-modules requires a directory\n";return 1;}try{Program program(stdlib);program.builtin_registry->write_modules(fs::u8path(argv[i]));return 0;}catch(const std::exception& e){std::cerr<<"yy42: error: "<<e.what()<<"\n";return 1;}}if(a=="--help"){std::cout<<"yy42 [--check] [--stdlib path] entry.y0|entry.y1 [arguments...]\nyy42 [repl] [--stdlib path]\nyy42 --list-builtins\nyy42 --emit-builtin-modules directory\n";return 0;}if(a=="--version"){std::cout<<"yy42 g0 0.2.0 (C++17 interpreter)\n";return 0;}if(a=="--"){if(++i==argc){std::cerr<<"missing entry file\n";return 1;}entry=fs::u8path(argv[i]);continue;}if(!a.empty()&&a[0]=='-'){std::cerr<<"unknown option: "<<a<<"\n";return 1;}entry=fs::u8path(a);}
    if(repl&&!entry.empty()){std::cerr<<"repl does not accept an entry file\n";return 1;}
    if(check&&entry.empty()){std::cerr<<"--check requires an entry file\n";return 1;}
    if(entry.empty()) {
        try{return run_repl(stdlib,warnings);}
        catch(const std::exception& error){std::cerr<<"yy42: error: "<<error.what()<<"\n";return 1;}
    }
    try{Program program(stdlib);program.warnings=warnings;auto module=program.load(entry);program.entry=module->path.u8string();program.script_args=std::move(args);program.check(module);if(check)return 0;VM vm(program);vm.link();try{vm.run(module);}catch(...){try{vm.collect(true);}catch(...){}throw;}vm.collect(true);std::cout.flush();if(!std::cout)throw std::runtime_error("output flush failed");return 0;}
    catch(const Error&e){std::cerr<<(e.loc.file.empty()?fs::absolute(entry).u8string():e.loc.file)<<":"<<e.loc.line<<":"<<e.loc.column<<": error: "<<e.what()<<"\n";return 1;}
    catch(const std::bad_alloc&){std::cerr<<fs::absolute(entry).u8string()<<":1:1: error: allocation failed\n";return 1;}
    catch(const std::exception&e){std::cerr<<fs::absolute(entry).u8string()<<":1:1: error: "<<e.what()<<"\n";return 1;}
}
}
int main(int argc,char**argv){
#ifdef _WIN32
    (void)argc;(void)argv;
    int count=0;wchar_t**wide=CommandLineToArgvW(GetCommandLineW(),&count);if(!wide)return 1;
    std::vector<std::string>strings;std::vector<char*>pointers;
    try{for(int i=0;i<count;++i){std::wstring value=wide[i];strings.push_back(y1::utf8(y1::scalars(std::u16string(value.begin(),value.end()))));}}catch(...){LocalFree(wide);return 1;}
    LocalFree(wide);for(auto&s:strings)pointers.push_back(s.data());return y1::run_cli(count,pointers.data());
#else
    return y1::run_cli(argc,argv);
#endif
}
