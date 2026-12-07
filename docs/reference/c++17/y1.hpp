#pragma once
#include "runtime/integer.hpp"
#include <array>
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <variant>

namespace y1 {
namespace fs=std::filesystem;
struct Loc {std::string file;int line=1,column=1;};
struct Error:std::runtime_error{Loc loc;Error(Loc p,std::string s):std::runtime_error(std::move(s)),loc(std::move(p)){} };
[[noreturn]] inline void fail(const Loc&p,const std::string&s){throw Error(p,s);}
struct Token {std::string text;Loc loc;enum Kind{Word,Number,String,Character,Symbol,Newline,End}kind=Symbol;};
std::u32string decode_utf8(const std::string&);
std::string utf8(const std::u32string&);
std::u16string utf16(const std::u32string&);
std::u32string scalars(const std::u16string&);
std::string read_source(const fs::path&);
std::vector<Token> lex(const std::string&,const std::string&);

struct BuiltinSpec;class BuiltinRegistry;class BuiltinContext;
struct Expr;struct Stmt;struct Function;struct Type;struct Symbol;struct Scope;struct Module;
using E=std::shared_ptr<Expr>;using S=std::shared_ptr<Stmt>;using TP=std::shared_ptr<Type>;
struct TypeSyntax {
    Loc loc;std::string name;
    bool function=false;std::vector<bool>parameter_const;std::vector<std::shared_ptr<TypeSyntax>>params,results;
    // -2 = dynamic [*], -1 = unspecified []; expressions = fixed dimensions.
    struct Suffix{int mode=0;std::vector<E>dimensions;};
    std::vector<Suffix>suffix;
};
using TS=std::shared_ptr<TypeSyntax>;
enum class Kind{Void,Int,Float,Bool,Char,Str,Struct,Class,External,Array,Function,Nil,Module};
struct Field {std::string name;TP type;TS syntax;E initial;Loc loc;};
struct Type {
    Kind kind=Kind::Void;std::string name,key;int bits=0;bool sign=false;
    TP element;std::vector<int64_t>shape;
    std::vector<TP>params,results;std::vector<bool>parameter_const;
    std::vector<Field>fields;std::vector<Function*>methods;Function*destructor=nullptr;
    Scope*scope=nullptr;Module*module=nullptr;
    bool composite()const{return kind==Kind::Struct||kind==Kind::Array||kind==Kind::Str;}
    bool numeric()const{return kind==Kind::Int||kind==Kind::Float;}
    bool dynamic()const{return kind==Kind::Array&&shape==std::vector<int64_t>{-2};}
    bool region()const{return kind==Kind::Array&&!shape.empty()&&shape[0]==-1;}
};
inline bool same(const TP&a,const TP&b){return a&&b&&a->key==b->key;}
struct Expr {
    enum Form{Literal,Name,Unary,Binary,Conditional,Call,Member,Index,ArrayLiteral,RecordLiteral,New,Sizeof,Tuple}form=Literal;
    Token token;std::string op;std::vector<E>args;std::vector<std::string>labels;TS syntax;
    TP type;std::vector<TP>results;Symbol*symbol=nullptr;Function*target=nullptr;
    int field=-1,receiver_field=-1;bool writable=false,location=false,copy_arg=false;
    // Explicit argument conversions/projections chosen by elaboration.
    std::vector<int>projections;std::vector<TP>conversions;
};
struct Param {std::string name;TS syntax;TP type;bool constant=false;E initial;Symbol*symbol=nullptr;Loc loc;};
struct Function {
    std::string name,library,external_symbol;const BuiltinSpec*builtin=nullptr;Loc loc;Module*module=nullptr;TP owner,type;
    std::vector<Param>params;std::vector<TS>result_syntax;std::vector<TP>results;
    S body;Scope*scope=nullptr;bool external=false,system=false,checked=false,destructor=false,mutates_shape=false;
    size_t sequence=0;void*native_symbol=nullptr;
};
struct Stmt {
    enum Form{Block,Variable,Fn,TypeDef,Alias,Import,Expression,Assignment,If,While,For,Each,Switch,Return,Break,Continue,Empty}form=Empty;
    Token token;std::string name,op,path;bool constant=false,is_class=false;
    TS syntax;TP type;Symbol*symbol=nullptr;Function*function=nullptr;Module*imported=nullptr;
    std::vector<E>left,right;E a,b,c;S first,second,third;std::vector<S>body;
    struct Arm{std::vector<E>labels;bool fallback=false;S body;};std::vector<Arm>arms;
};
class Parser {
    std::vector<Token>t;size_t p=0;
    Token&peek(int n=0){return t.at(std::min(p+size_t(n),t.size()-1));}
    bool at(const std::string&s){return peek().kind!=Token::String&&peek().kind!=Token::Character&&peek().text==s;}
    Token take(){return t.at(p++);}bool eat(const std::string&s){if(at(s)){++p;return true;}return false;}
    Token need(const std::string&s);Token identifier(bool placeholder=false);
    void lines();void ending();TS type();std::vector<TS>results();
    E expression(int minimum=0);E primary();std::vector<E>expressions(const std::string&end,bool field_labels=false,std::vector<std::string>*labels=nullptr);
    S statement(bool header=false);S block();S simple(bool header=false);Function*function(TP owner=nullptr,bool external=false,std::string library={});
    std::vector<std::unique_ptr<Function>>&functions;
public:
    Parser(std::vector<Token>x,std::vector<std::unique_ptr<Function>>&f):t(std::move(x)),functions(f){}
    S parse();
};

struct Symbol {
    enum Form{Variable,Functions,TypeName,ModuleName,FieldName}form=Variable;
    std::string name;Loc loc;TP type;bool constant=false,declared=false,parameter=false;
    std::vector<Function*>functions;Module*module=nullptr;int field=-1;E initializer;
};
struct Scope {Scope*parent=nullptr;Module*module=nullptr;TP owner;std::map<std::string,Symbol*>names;};
struct Module {
    fs::path path;std::string key,name;S tree;Scope*scope=nullptr;int phase=0;bool executed=false,system=false;
};
struct Match {int quality=-1,projection=-1;TP target;};
class Program {
    std::unordered_map<std::string,TP>type_cache;
    std::vector<std::unique_ptr<Symbol>>symbols;
    std::vector<std::unique_ptr<Scope>>scopes;
    std::unordered_map<std::string,Module*>module_cache;
    Scope*current=nullptr;Function*active=nullptr;int loop_depth=0;
    std::unordered_set<Symbol*>initialized;
    TS parse_type_name(const std::string&);
    void check_stmt(const S&);void check_function(Function*);
    void predeclare(const S&,Scope*);bool falls(const S&)const;
    TP infer(const E&,TP expected=nullptr);TP resolve(const TS&);
    Symbol*lookup(const std::string&,const Loc&);Symbol*declare(Scope*,std::string,Symbol::Form,const Loc&);
    std::vector<Function*>candidates(const E&,int&receiver_field);
    Function*select(const std::vector<Function*>&,const std::vector<E>&,const Loc&,TP expected,std::vector<int>&,std::vector<TP>&);
    void builtins();void check_type(const S&);
public:
    fs::path stdlib;bool warnings=true;std::vector<std::unique_ptr<Function>>functions;
    std::vector<std::unique_ptr<Module>>modules;Scope*prelude=nullptr;
    std::vector<std::string>script_args;std::string entry;
    Program(fs::path library);~Program();
    std::unique_ptr<BuiltinRegistry> builtin_registry;
    TP named(const std::string&);TP array(TP,std::vector<int64_t>);TP fn_type(const std::vector<TP>&,const std::vector<TP>&,const std::vector<bool>& = {});
    TP common(TP,TP,const Loc&);Match match(TP,TP,bool projection=true)const;
    Integer const_int(const E&);bool constant_expr(const E&)const;
    Module*load(const fs::path&);Module*import(Module*,const std::string&,const Loc&);
    void check(Module*);void warning(const Loc&,const std::string&);
    Module*repl_module();
    S check_repl(Module*,const std::string&,int,bool,const std::function<void()>&);
    std::pair<uint64_t,uint64_t>layout(TP,const Loc&);
    friend class VM;friend class BuiltinRegistry;
};

struct Value;struct Slot;using Cell=std::shared_ptr<Slot>;
struct Aggregate {std::vector<Cell>items;std::vector<int64_t>shape;};
struct Value {
    TP type;Integer integer;double real=0;bool boolean=false;uint32_t character=0x110000;
    std::u16string text;std::shared_ptr<std::vector<uint8_t>>bstr;std::shared_ptr<Aggregate>aggregate;size_t object=0;Function*function=nullptr;
    std::shared_ptr<uint8_t>reference;
    std::shared_ptr<struct Place>receiver;
};
struct Slot {Value value;bool alive=true,constant=false,retained=false;};
struct Place {Cell cell;std::shared_ptr<Aggregate>area;size_t start=0,count=0;TP type;std::vector<int64_t>shape;bool constant=false;};
struct Object {
    TP type;std::vector<Cell>fields;void*pointer=nullptr;Function*release=nullptr;
    std::vector<uint8_t>buffer;bool owned_buffer=false,managed=false,alive=true,finalizing=false;
    uint64_t sequence=0,references=0;std::function<void()>native_release;
    std::shared_ptr<void>native_state;std::string native_kind;std::weak_ptr<uint8_t>reference;
};
struct Frame {Function*function=nullptr;std::unordered_map<Symbol*,Place>locals;std::optional<Place>receiver;std::vector<Place>params;std::vector<Cell>owned;};
struct Flow {enum Kind{Next,Returned,Broken,Continued}kind=Next;std::vector<Value>values;};
struct Native;
class VM {
    Program&program;std::vector<std::unique_ptr<Object>>heap;
    std::unordered_map<Symbol*,Place>globals;std::vector<std::unique_ptr<Frame>>frames;
    std::vector<Value>temporaries,last_results;std::vector<Place>borrowed;std::unique_ptr<Native>native;
    uint64_t sequence=0;bool collecting=false;size_t steps=0,next_collection=128,step_limit=SIZE_MAX;
    std::unordered_map<const Slot*,size_t>cell_owners;
    std::unordered_map<const Aggregate*,size_t>area_owners;
    std::mt19937_64 random_engine{0};
    Value eval(const E&);Place locate(const E&);Flow exec(const S&);
    Value copy(const Value&);Value read(const Place&);void write(const Place&,const Value&,const Loc&);
    Place variable(Symbol*,const Loc&);std::vector<Value>call(Function*,const std::vector<Value>&,const std::vector<std::optional<Place>>&,std::optional<Place>,const Loc&);
    Value convert(Value,TP,const Loc&);Value binary(std::string,Value,Value,TP,const Loc&);
    bool equal(const Value&,const Value&,std::set<std::pair<size_t,size_t>>&);
    std::vector<Value>builtin(Function*,const std::vector<Value>&,const std::vector<std::optional<Place>>&,const Loc&);
    void mark(const Value&,std::set<size_t>&);void mark_place(const Place&,std::set<size_t>&);
    void index_owners();
    std::string identity(const Place&)const;
public:
    VM(Program&);~VM();Value defaults(TP);Value integer(Integer,TP,const Loc&);Value string(std::u32string);
    void run_repl(const S&);std::string display(const Value&);
    Value object(TP);Object&get(size_t,const Loc&);void collect(bool final=false);void run(Module*);void link();
    friend struct Native;friend class BuiltinContext;
};
int run_cli(int,char**);
int run_repl(const fs::path&,bool);
}
