#include "y1.hpp"
#include <exception>
#include <iomanip>
#include <limits>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace y1 {
Module* Program::repl_module() {
    auto module = std::make_unique<Module>();
    module->path = fs::current_path() / "__repl__.y1";
    module->key = "<repl>";
    module->name = "repl";
    module->phase = 2;
    auto scope = std::make_unique<Scope>();
    scope->parent = prelude;
    scope->module = module.get();
    module->scope = scope.get();
    auto result = module.get();
    scopes.push_back(std::move(scope));
    modules.push_back(std::move(module));
    entry = "<repl>";
    return result;
}

S Program::check_repl(Module* module, const std::string& source, int line,
                      bool query, const std::function<void()>& link) {
    // Compilation is a transaction; successful older cells retain their identity.
    const size_t fn_count=functions.size(), sym_count=symbols.size();
    const size_t scope_count=scopes.size(), module_count=modules.size();
    auto saved_types=type_cache;
    auto saved_modules=module_cache;
    auto saved_current=current;
    auto saved_active=active;
    auto saved_initialized=initialized;
    int saved_loops=loop_depth;
    std::vector<Symbol> saved_symbols;
    std::vector<std::map<std::string,Symbol*>> saved_names;
    std::vector<int> saved_phases;
    for(auto& value:symbols)saved_symbols.push_back(*value);
    for(auto& scope:scopes)saved_names.push_back(scope->names);
    for(auto& value:modules)saved_phases.push_back(value->phase);
    auto restore_context=[&] {
        current=saved_current;active=saved_active;
        initialized=saved_initialized;loop_depth=saved_loops;
    };
    auto rollback=[&] {
        for(size_t i=0;i<sym_count;++i)*symbols[i]=saved_symbols[i];
        for(size_t i=0;i<scope_count;++i)scopes[i]->names=saved_names[i];
        for(size_t i=0;i<module_count;++i)modules[i]->phase=saved_phases[i];
        type_cache=saved_types;module_cache=saved_modules;
        functions.resize(fn_count);symbols.resize(sym_count);
        scopes.resize(scope_count);modules.resize(module_count);
        restore_context();
    };
    try {
        auto tokens=lex(source,"<repl>");
        for(auto& token:tokens)token.loc.line+=line-1;
        S tree=Parser(std::move(tokens),functions).parse();
        if(query&&(tree->body.size()!=1||tree->body[0]->form!=Stmt::Expression))
            fail(tree->token.loc,":type requires one expression");
        current=module->scope;active=nullptr;initialized.clear();loop_depth=0;
        check_stmt(tree);
        if(query)rollback();
        else {link();restore_context();}
        return tree;
    } catch(...) {rollback();throw;}
}

static std::string quoted(const std::u32string& text,char quote) {
    std::string result(1,quote);
    for(char32_t c:text) {
        if(c=='\n')result+="\\n";
        else if(c=='\r')result+="\\r";
        else if(c=='\t')result+="\\t";
        else if(c==0)result+="\\0";
        else if(c=='\\'||c==char32_t(quote)){result+='\\';result+=char(c);}
        else result+=utf8(std::u32string(1,c));
    }
    return result+quote;
}

std::string VM::display(const Value& value) {
    switch(value.type->kind) {
    case Kind::Int:return value.integer.str();
    case Kind::Float:{std::ostringstream out;out<<std::setprecision(value.type->bits==32?9:17)<<value.real;return out.str();}
    case Kind::Bool:return value.boolean?"true":"false";
    case Kind::Char:return quoted(value.character==0x110000?U"":std::u32string(1,char32_t(value.character)),'\'');
    case Kind::Str:return quoted(scalars(value.text),'"');
    case Kind::Nil:return "nil";
    case Kind::Class:case Kind::External:return value.object?value.type->name+"#"+std::to_string(value.object):"nil";
    case Kind::Function:return value.function?"fn "+value.function->name:"nil";
    case Kind::Struct:{std::string text=value.type->name+"{";for(size_t i=0;i<value.aggregate->items.size();++i){if(i)text+=", ";text+=value.type->fields[i].name+": "+display(value.aggregate->items[i]->value);}return text+"}";}
    case Kind::Array:{
        size_t cursor=0;
        std::function<std::string(size_t)> dimension=[&](size_t depth) {
            std::string text="[";
            for(int64_t i=0;i<value.aggregate->shape[depth];++i) {
                if(i)text+=", ";
                text+=depth+1<value.aggregate->shape.size()?dimension(depth+1):display(value.aggregate->items.at(cursor++)->value);
            }
            return text+"]";
        };
        return dimension(0);
    }
    default:return "<"+value.type->name+">";
    }
}

void VM::run_repl(const S& tree) {
    const size_t base=temporaries.size();
    try {
        for(auto& statement:tree->body) {
            if(statement->form==Stmt::Expression) {
                auto expression=statement->left[0];
                Value result=eval(expression);
                if(expression->results.size()>1) {
                    std::cout<<"(";
                    for(size_t i=0;i<last_results.size();++i){if(i)std::cout<<", ";std::cout<<display(last_results[i]);}
                    std::cout<<")\n";
                } else if(expression->type->kind!=Kind::Void)std::cout<<display(result)<<"\n";
            } else exec(statement);
            temporaries.resize(base);last_results.clear();
        }
        collect();
    } catch(...) {temporaries.resize(base);last_results.clear();throw;}
}

static bool incomplete(const std::string& source) {
    std::vector<Token> tokens;
    try {
        tokens=lex(source,"<repl>");
        std::vector<std::unique_ptr<Function>> functions;
        Parser(tokens,functions).parse();
        return false;
    } catch(const Error& error) {
        if(std::string(error.what())=="unterminated block comment")return true;
        return !tokens.empty()&&error.loc.line==tokens.back().loc.line&&
               error.loc.column==tokens.back().loc.column;
    }
}

int run_repl(const fs::path& stdlib,bool warnings) {
#ifdef _WIN32
    const bool terminal=_isatty(_fileno(stdin))!=0;
#else
    const bool terminal=isatty(fileno(stdin))!=0;
#endif
    std::unique_ptr<Program> program;
    std::unique_ptr<VM> vm;
    Module* module=nullptr;
    auto reset=[&] {
        std::exception_ptr cleanup_error;
        if(vm)try{vm->collect(true);}catch(...){cleanup_error=std::current_exception();}
        vm.reset();program=std::make_unique<Program>(stdlib);program->warnings=warnings;
        module=program->repl_module();vm=std::make_unique<VM>(*program);
        if(cleanup_error)std::rethrow_exception(cleanup_error);
    };
    reset();
    std::string source,line;
    int next_line=1,cell_line=1;
    bool failed=false;
    auto diagnostic=[&](const Error& error) {
        auto location=error.loc;
        if(location.file.empty())location={"<repl>",cell_line,1};
        std::cerr<<location.file<<":"<<location.line<<":"<<location.column<<": error: "<<error.what()<<"\n";
    };
    if(terminal)std::cout<<"YY42 g0 REPL; :help for commands\n";
    while(true) {
        if(terminal)std::cout<<(source.empty()?"> ":"... ")<<std::flush;
        if(!std::getline(std::cin,line))break;
        if(!line.empty()&&line.back()=='\r')line.pop_back();
        if(source.empty())cell_line=next_line;
        ++next_line;
        if(line==":cancel"){source.clear();continue;}
        if(source.empty()&&!line.empty()&&line[0]==':') {
            try {
                if(line==":quit"||line==":q")break;
                if(line==":help"){std::cout<<":help  :type EXPR  :reset  :cancel  :quit\n";continue;}
                if(line==":reset"){reset();continue;}
                if(line.rfind(":type ",0)==0) {
                    auto tree=program->check_repl(module,line.substr(6),cell_line,true,[]{});
                    auto expr=tree->body[0]->left[0];
                    if(expr->results.size()>1){std::cout<<"(";for(size_t i=0;i<expr->results.size();++i){if(i)std::cout<<", ";std::cout<<expr->results[i]->name;}std::cout<<")\n";}
                    else std::cout<<expr->type->name<<"\n";
                    continue;
                }
                fail({"<repl>",cell_line,1},"unknown REPL command: "+line);
            } catch(const Error& error){diagnostic(error);failed=true;}
            catch(const std::exception& error){diagnostic(Error({},error.what()));failed=true;}
            continue;
        }
        source+=line+"\n";
        if(incomplete(source))continue;
        try {
            auto tree=program->check_repl(module,source,cell_line,false,[&]{vm->link();});
            vm->run_repl(tree);
            std::cout.flush();
            if(!std::cout)fail({"<repl>",cell_line,1},"output failed");
        } catch(const Error& error){diagnostic(error);failed=true;}
        catch(const std::exception& error){diagnostic(Error({},error.what()));failed=true;}
        source.clear();
    }
    if(!source.empty()){diagnostic(Error({"<repl>",cell_line,1},"incomplete input at end of session"));failed=true;}
    try{vm->collect(true);}catch(const Error& error){diagnostic(error);failed=true;}
    catch(const std::exception& error){diagnostic(Error({},error.what()));failed=true;}
    return !terminal&&failed?1:0;
}
}
