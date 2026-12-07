#include "literal.hpp"
#include "native.hpp"
#include <cstring>
#include <limits>

namespace y1 {
static Cell cell(Value v){auto c=std::make_shared<Slot>();c->value=std::move(v);return c;}
static uint64_t product(const std::vector<int64_t>&shape){uint64_t n=1;for(auto d:shape){if(d<0)throw std::runtime_error("unbound array shape");if(d&&n>uint64_t(INT32_MAX)*16/uint64_t(d))throw std::runtime_error("array allocation exceeds implementation memory limit");n*=uint64_t(d);}return n;}
VM::VM(Program&p):program(p){heap.push_back(nullptr);native=std::make_unique<Native>();if(const char*limit=std::getenv("YY42_MAX_STEPS"))step_limit=std::stoull(limit);}
VM::~VM()=default;
Value VM::integer(Integer n,TP type,const Loc&p){if(!n.fits(type->bits,type->sign))fail(p,"integer overflow or conversion outside target range");Value v;v.type=type;v.integer=std::move(n);return v;}
Value VM::string(std::u32string s){Value v;v.type=program.named("str");v.text=utf16(s);v.bstr=std::make_shared<std::vector<uint8_t>>(4+v.text.size()*2+2,0);uint32_t bytes=uint32_t(v.text.size()*2);std::memcpy(v.bstr->data(),&bytes,4);std::memcpy(v.bstr->data()+4,v.text.data(),bytes);return v;}
Value VM::defaults(TP t){Value v;v.type=t;if(t->kind==Kind::Str)return string(U"");if(t->kind==Kind::Array){if(t->region())throw std::runtime_error("cannot instantiate array region");v.aggregate=std::make_shared<Aggregate>();v.aggregate->shape=t->dynamic()?std::vector<int64_t>{0}:t->shape;uint64_t n=product(v.aggregate->shape);v.aggregate->items.reserve(size_t(n));for(uint64_t i=0;i<n;++i)v.aggregate->items.push_back(cell(defaults(t->element)));}
    if(t->kind==Kind::Struct){v.aggregate=std::make_shared<Aggregate>();for(auto&f:t->fields)v.aggregate->items.push_back(cell(f.initial?copy(convert(eval(f.initial),f.type,f.loc)):defaults(f.type)));}return v;}
Value VM::object(TP t){auto o=std::make_unique<Object>();o->type=t;o->sequence=++sequence;Value v;v.type=t;v.object=heap.size();v.reference=std::make_shared<uint8_t>(0);o->reference=v.reference;heap.push_back(std::move(o));return v;}
Object&VM::get(size_t id,const Loc&p){if(!id||id>=heap.size()||!heap[id]||!heap[id]->alive)fail(p,"nil or reclaimed object access");return *heap[id];}
Value VM::copy(const Value&v){if(!v.type)return v;if(v.type->kind==Kind::Str)return string(scalars(v.text));Value out=v;if(v.aggregate){out.aggregate=std::make_shared<Aggregate>();out.aggregate->shape=v.aggregate->shape;out.aggregate->items.reserve(v.aggregate->items.size());for(auto&c:v.aggregate->items){if(!c->alive)throw std::runtime_error("invalidated array region");out.aggregate->items.push_back(cell(copy(c->value)));}}return out;}
Value VM::read(const Place&p){if(p.cell){if(!p.cell->alive)throw std::runtime_error("invalidated interior binding");Value v=p.cell->value;if(p.type&&p.type->region())v.type=p.type;return v;}if(!p.area)throw std::runtime_error("invalid location");if(p.start+p.count>p.area->items.size())throw std::runtime_error("array region out of bounds");Value v;v.type=p.type;v.aggregate=std::make_shared<Aggregate>();v.aggregate->shape=p.shape;for(size_t i=0;i<p.count;++i){auto c=p.area->items[p.start+i];if(!c->alive)throw std::runtime_error("invalidated array region");v.aggregate->items.push_back(c);}return v;}
void VM::write(const Place&p,const Value&v,const Loc&loc){if(p.constant||(p.cell&&p.cell->constant))fail(loc,"write through const binding");if(p.cell&&p.type&&p.type->region()){auto old=read(p);if(!v.aggregate||old.aggregate->shape!=v.aggregate->shape)fail(loc,"array view shape mismatch");for(size_t i=0;i<old.aggregate->items.size();++i)write({old.aggregate->items[i]},v.aggregate->items[i]->value,loc);return;}if(p.cell){if(!p.cell->alive)fail(loc,"invalidated interior binding");auto&old=p.cell->value;if(old.type->kind==Kind::Struct&&v.aggregate){if(old.aggregate->items.size()!=v.aggregate->items.size())fail(loc,"struct shape mismatch");for(size_t i=0;i<old.aggregate->items.size();++i)write({old.aggregate->items[i]},v.aggregate->items[i]->value,loc);return;}
        if(old.type->kind==Kind::Array&&old.aggregate){if(!old.type->dynamic()&&old.aggregate->shape!=v.aggregate->shape)fail(loc,"array shape mismatch");for(auto&c:old.aggregate->items)c->alive=false;old=copy(v);old.type=p.type?p.type:old.type;return;}old=copy(v);return;}
    if(!p.area||!v.aggregate||p.shape!=v.aggregate->shape||p.count!=v.aggregate->items.size())fail(loc,"array region shape mismatch");for(size_t i=0;i<p.count;++i)if(!p.area->items[p.start+i]->alive)fail(loc,"invalidated array region");for(size_t i=0;i<p.count;++i)write({p.area->items[p.start+i]},v.aggregate->items[i]->value,loc);
}
Place VM::variable(Symbol*s,const Loc&p){for(auto it=frames.rbegin();it!=frames.rend();++it){auto n=(*it)->locals.find(s);if(n!=(*it)->locals.end())return n->second;}auto g=globals.find(s);if(g==globals.end())fail(p,"variable not bound at runtime: "+s->name);return g->second;}
std::string VM::identity(const Place&p)const{std::ostringstream out;if(p.cell)out<<"c"<<p.cell.get();else out<<"a"<<p.area.get()<<":"<<p.start<<":"<<p.count;return out.str();}
Place VM::locate(const E&e){const auto&p=e->token.loc;
    if(e->form==Expr::Name){if(e->op=="this"){if(frames.empty()||!frames.back()->receiver)fail(p,"missing receiver");return *frames.back()->receiver;}if(e->symbol&&e->symbol->form==Symbol::FieldName){if(frames.empty()||!frames.back()->receiver)fail(p,"field outside method");auto recv=*frames.back()->receiver;auto v=read(recv);Cell c=v.type->kind==Kind::Class?get(v.object,p).fields.at(size_t(e->symbol->field)):v.aggregate->items.at(size_t(e->symbol->field));return {c,{},0,0,c->value.type,{},recv.constant};}return variable(e->symbol,p);}
    if(e->form==Expr::Member){if(e->symbol&&e->symbol->form==Symbol::Variable)return variable(e->symbol,p);auto base=e->args[0];Value v;bool constant=!base->writable;if(base->location){auto loc=locate(base);constant|=loc.constant;v=read(loc);}else v=eval(base);if(e->field<0)fail(p,"member is not assignable");Cell c=v.type->kind==Kind::Class?get(v.object,p).fields.at(size_t(e->field)):v.aggregate->items.at(size_t(e->field));return {c,{},0,0,c->value.type,{},constant};}
    if(e->form==Expr::Index){if(e->op=="dimension")fail(p,"dimension query is not a value");Value v;bool constant=!e->args[0]->writable;if(e->args[0]->location){auto at=locate(e->args[0]);v=read(at);constant|=at.constant;}else v=eval(e->args[0]);auto a=v.aggregate;if(!a)fail(p,"array storage missing");size_t offset=0,stride=a->items.size();for(size_t i=1;i<e->args.size();++i){int64_t n=a->shape.at(i-1);int64_t index=convert(eval(e->args[i]),program.named("i32"),p).integer.signed64();if(index<0)index+=n;if(index<0||index>=n)fail(p,"array index out of bounds");stride=n?stride/size_t(n):0;offset+=size_t(index)*stride;}if(e->args.size()-1==a->shape.size()){auto c=a->items.at(offset);if(!c->alive)fail(p,"invalidated array element");return {c,{},0,0,e->type,{},constant};}std::vector<int64_t>shape(a->shape.begin()+int64_t(e->args.size()-1),a->shape.end());return {{},a,offset,stride,e->type,shape,constant};}
    fail(p,"expression has no writable location");
}
Value VM::convert(Value v,TP t,const Loc&p){if(same(v.type,t)){v.type=t;return v;}if(v.type->kind==Kind::Nil){v=defaults(t);return v;}
    if(v.type->kind==Kind::Array&&t->region()&&v.aggregate){v.type=t;return v;}
    if(v.type->region()&&t->kind==Kind::Array&&same(v.type->element,t->element)&&v.type->shape.size()==t->shape.size()){
        if(!t->dynamic()&&!t->region()&&v.aggregate->shape!=t->shape)fail(p,"array copy shape mismatch");v=copy(v);v.type=t;return v;
    }
    if(v.type->kind==Kind::Function&&t->kind==Kind::Function&&program.match(v.type,t,false).quality>=0){v.type=t;return v;}
    if(v.type->kind==Kind::Int&&t->kind==Kind::Int)return integer(v.integer,t,p);
    if(v.type->kind==Kind::Bool&&t->kind==Kind::Int)return integer(Integer(v.boolean),t,p);
    if(v.type->kind==Kind::Char&&t->kind==Kind::Int){if(v.character==0x110000)fail(p,"empty character has no codepoint");return integer(Integer(v.character),t,p);}
    if(v.type->kind==Kind::Int&&t->kind==Kind::Char){if(v.integer.negative||v.integer>Integer(0x10ffff))fail(p,"invalid Unicode scalar");uint32_t n=uint32_t(v.integer.low());if(n>=0xd800&&n<=0xdfff)fail(p,"surrogate is not Unicode scalar");Value r;r.type=t;r.character=n;return r;}
    if(v.type->kind==Kind::Char&&t->kind==Kind::Str)return string(v.character==0x110000?U"":std::u32string(1,char32_t(v.character)));
    if(v.type->kind==Kind::Str&&t->dynamic()&&t->element->name=="u8"){Value r=defaults(t);for(uint8_t b:utf8(scalars(v.text)))r.aggregate->items.push_back(cell(integer(Integer(b),t->element,p)));r.aggregate->shape={int64_t(r.aggregate->items.size())};return r;}
    if(t->kind==Kind::Str&&v.type->dynamic()&&v.type->element->name=="u8"){std::string bytes;for(auto&c:v.aggregate->items)bytes+=char(c->value.integer.low());return string(decode_utf8(bytes));}
    if(t->kind==Kind::Str&&v.type->kind==Kind::External){auto&obj=get(v.object,p);if(!obj.pointer)fail(p,"nil C string");return string(decode_utf8(std::string(static_cast<const char*>(obj.pointer))));}
    if(t->kind==Kind::Float&&v.type->numeric()){double d=v.type->kind==Kind::Int?v.integer.real():v.real;if(t->bits==32)d=float(d);if(!std::isfinite(d))fail(p,"non-finite float conversion");if(v.type->kind==Kind::Int&&Integer::from_real(d)!=v.integer)fail(p,"inexact integer to float conversion");Value r;r.type=t;r.real=d==0?0:d;return r;}
    if(t->kind==Kind::Int&&v.type->kind==Kind::Float)return integer(Integer::from_real(v.real),t,p);
    auto m=program.match(v.type,t);if(m.projection>=0){Value field=v.type->kind==Kind::Class?get(v.object,p).fields.at(size_t(m.projection))->value:v.aggregate->items.at(size_t(m.projection))->value;return convert(field,t,p);}fail(p,"unsupported runtime conversion");
}
bool VM::equal(const Value&a,const Value&b,std::set<std::pair<size_t,size_t>>&seen){
    if(a.type->kind==Kind::Nil||b.type->kind==Kind::Nil){const Value&v=a.type->kind==Kind::Nil?b:a;return !v.object&&!v.function;}
    if(!same(a.type,b.type)){auto ab=program.match(a.type,b.type),ba=program.match(b.type,a.type);if(ab.projection>=0)return equal(convert(a,b.type,{}),b,seen);if(ba.projection>=0)return equal(a,convert(b,a.type,{}),seen);auto t=program.common(a.type,b.type,{});return equal(convert(a,t,{}),convert(b,t,{}),seen);}
    switch(a.type->kind){case Kind::Int:return a.integer==b.integer;case Kind::Float:return a.real==b.real;case Kind::Bool:return a.boolean==b.boolean;case Kind::Char:return a.character==b.character;case Kind::Str:return a.text==b.text;case Kind::Function:{if(a.function!=b.function)return false;if(!a.receiver||!b.receiver)return !a.receiver&&!b.receiver;auto x=read(*a.receiver),y=read(*b.receiver);if(x.type->kind==Kind::Class)return x.object==y.object;return identity(*a.receiver)==identity(*b.receiver);}case Kind::External:return (a.object?get(a.object,{}).pointer:nullptr)==(b.object?get(b.object,{}).pointer:nullptr);
    case Kind::Class:{if(a.object==b.object)return true;if(!a.object||!b.object)return false;if(!seen.insert({a.object,b.object}).second)return true;auto&x=get(a.object,{});auto&y=get(b.object,{});for(size_t i=0;i<x.fields.size();++i)if(!equal(x.fields[i]->value,y.fields[i]->value,seen))return false;return true;}
    case Kind::Struct:case Kind::Array:if(a.aggregate->shape!=b.aggregate->shape||a.aggregate->items.size()!=b.aggregate->items.size())return false;for(size_t i=0;i<a.aggregate->items.size();++i)if(!equal(a.aggregate->items[i]->value,b.aggregate->items[i]->value,seen))return false;return true;
    default:return true;}
}
Value VM::binary(std::string op,Value a,Value b,TP result,const Loc&p){Value r;r.type=result;if(op=="=="||op=="!="){std::set<std::pair<size_t,size_t>>seen;r.boolean=equal(a,b,seen);if(op=="!=")r.boolean=!r.boolean;return r;}
    if(op=="&&"||op=="||"){r.boolean=op=="&&"?a.boolean&&b.boolean:a.boolean||b.boolean;return r;}
    auto t=program.common(a.type,b.type,p);a=convert(a,t,p);b=convert(b,t,p);bool ordered=op=="<"||op=="<="||op==">"||op==">=";if(ordered){int cmp=0;if(t->kind==Kind::Int)cmp=compare(a.integer,b.integer);else if(t->kind==Kind::Float)cmp=a.real<b.real?-1:a.real>b.real?1:0;else if(t->kind==Kind::Char){int64_t x=a.character==0x110000?int64_t(-1):int64_t(a.character),y=b.character==0x110000?int64_t(-1):int64_t(b.character);cmp=x<y?-1:x>y?1:0;}else{auto x=scalars(a.text),y=scalars(b.text);cmp=x<y?-1:x>y?1:0;}r.boolean=op=="<"?cmp<0:op=="<="?cmp<=0:op==">"?cmp>0:cmp>=0;return r;}
    if(t->kind==Kind::Str)return string(scalars(a.text)+scalars(b.text));
    if(t->kind==Kind::Float){double x=a.real,y=b.real;if(op=="+")r.real=x+y;else if(op=="-")r.real=x-y;else if(op=="*")r.real=x*y;else if(op=="/"){if(y==0)fail(p,"division by zero");r.real=x/y;}if(t->bits==32)r.real=float(r.real);if(!std::isfinite(r.real))fail(p,"non-finite arithmetic result");if(r.real==0)r.real=0;return r;}
    Integer n;auto&x=a.integer;auto&y=b.integer;if(op=="+")n=x+y;else if(op=="-")n=x-y;else if(op=="*")n=x*y;else if(op=="/")n=x/y;else if(op=="%")n=x%y;else if(op=="&"||op=="|"||op=="^")n=Integer::bitop(x,y,t->bits,t->sign,op[0]);else if(op=="<<"||op==">>"){if(y.negative||y>=Integer(t->bits))fail(p,"shift count out of range");int count=int(y.low());if(op=="<<"){if(x.negative)fail(p,"left shift of negative integer");n=x.shifted(count);}else{Integer den=Integer::pow2(count);n=x/den;if(x.negative&&!(x%den).zero())n=n-Integer(1);}}else fail(p,"unknown binary operator");return integer(n,t,p);
}
Value VM::eval(const E&e){const auto&p=e->token.loc;Value v;auto keep=[&](Value x){temporaries.push_back(x);return x;};
    switch(e->form){
    case Expr::Literal:{v.type=e->type;if(e->token.kind==Token::String)return keep(string(decode_utf8(e->token.text)));if(e->token.kind==Token::Character){auto s=decode_utf8(e->token.text);v.character=s.empty()?0x110000:uint32_t(s[0]);}else if(v.type->kind==Kind::Bool)v.boolean=e->token.text=="true";else if(v.type->kind==Kind::Int)v.integer=numeric_literal(e->token.text,p).integer;else if(v.type->kind==Kind::Float)v.real=numeric_literal(e->token.text,p).real;return keep(v);}
    case Expr::Name:{if(e->op=="this")return keep(read(locate(e)));if(e->op[0]=='$'){auto f=frames.empty()?nullptr:frames.back().get();if(e->op=="$0")return keep(string(decode_utf8(f?f->function->name:program.entry)));if(e->op=="$#")return keep(integer(Integer(int64_t(f?f->params.size():program.script_args.size())),program.named("i32"),p));if(!f&&e->op.size()>22)return keep(string(U""));Integer n=Integer::parse(e->op.substr(1));if(f)return keep(read(f->params.at(size_t(n.low()-1))));return keep(string(n<=Integer(int64_t(program.script_args.size()))?decode_utf8(program.script_args[size_t(n.low()-1)]):U""));}if(e->target){v.type=e->type;v.function=e->target;if(e->target->owner){if(frames.empty()||!frames.back()->receiver)fail(p,"missing method receiver");v.receiver=std::make_shared<Place>(*frames.back()->receiver);}return keep(v);}if(e->symbol&&e->symbol->form==Symbol::ModuleName){v.type=e->type;return v;}return keep(read(locate(e)));}
    case Expr::ArrayLiteral:{v=defaults(e->type);v.aggregate->items.clear();if(e->type->shape.size()>1){for(auto&x:e->args){auto row=eval(x);for(auto&c:row.aggregate->items)v.aggregate->items.push_back(cell(copy(c->value)));}}else for(auto&x:e->args)v.aggregate->items.push_back(cell(copy(convert(eval(x),e->type->element,p))));v.aggregate->shape=e->type->dynamic()?std::vector<int64_t>{int64_t(v.aggregate->items.size())}:e->type->shape;return keep(v);}
    case Expr::Sizeof:return keep(integer(Integer::parse(std::to_string(program.layout(e->conversions.at(0),p).first)),program.named("u64"),p));
    case Expr::RecordLiteral:case Expr::New:{std::map<std::string,Value>initial;size_t start=e->form==Expr::New?0:1;for(size_t i=0;i<e->labels.size();++i){auto it=std::find_if(e->type->fields.begin(),e->type->fields.end(),[&](const Field&f){return f.name==e->labels[i];});initial[it->name]=copy(convert(eval(e->args[i+start]),it->type,p));}
        std::vector<Cell>fields;for(auto&f:e->type->fields){auto i=initial.find(f.name);fields.push_back(cell(i!=initial.end()?i->second:f.initial?copy(convert(eval(f.initial),f.type,f.loc)):defaults(f.type)));}if(e->form==Expr::New){v=object(e->type);get(v.object,p).fields=std::move(fields);}else{v.type=e->type;v.aggregate=std::make_shared<Aggregate>();v.aggregate->items=std::move(fields);}return keep(v);}
    case Expr::Member:{if(e->op=="len"){auto base=e->args[0];if(base->form==Expr::Index&&base->op=="dimension"){auto a=eval(base->args[0]);return keep(integer(Integer(a.aggregate->shape.at(base->labels.size())),e->type,p));}auto a=eval(base);return keep(integer(Integer::parse(std::to_string(a.type->kind==Kind::Str?a.text.size():a.aggregate->items.size())),e->type,p));}if(e->target){v.type=e->type;v.function=e->target;if(e->target->owner){Place receiver=e->args[0]->location?locate(e->args[0]):Place{cell(eval(e->args[0]))};if(e->receiver_field>=0){auto rv=read(receiver);Cell c=rv.type->kind==Kind::Class?get(rv.object,p).fields.at(size_t(e->receiver_field)):rv.aggregate->items.at(size_t(e->receiver_field));receiver={c,{},0,0,c->value.type,{},receiver.constant};}auto rv=read(receiver);if(rv.type->kind==Kind::Class){get(rv.object,p);receiver={cell(rv),{},0,0,rv.type,{},receiver.constant};}else if(receiver.cell)receiver.cell->retained=true;v.receiver=std::make_shared<Place>(receiver);}return keep(v);}return keep(read(locate(e)));}
    case Expr::Index:return keep(read(locate(e)));
    case Expr::Unary:{auto a=eval(e->args[0]);if(e->op=="*")return keep(copy(a));if(e->op=="!"){a.boolean=!a.boolean;return keep(a);}if(e->op=="-"){if(a.type->kind==Kind::Int)a=integer(-a.integer,a.type,p);else {a.real=-a.real;if(a.real==0)a.real=0;}}else if(e->op=="~")a=integer(a.type->sign?-a.integer-Integer(1):Integer::pow2(a.type->bits)-Integer(1)-a.integer,a.type,p);return keep(a);}
    case Expr::Binary:{auto a=eval(e->args[0]);if(e->op=="&&"&&!a.boolean)return keep(a);if(e->op=="||"&&a.boolean)return keep(a);return keep(binary(e->op,a,eval(e->args[1]),e->type,p));}
    case Expr::Conditional:return keep(convert(eval(e->args[eval(e->args[0]).boolean?1:2]),e->type,p));
    case Expr::Call:{
        if(e->op=="cast")return keep(convert(eval(e->args[e->syntax?0:1]),e->type,p));
        if(e->op=="resource"){auto raw=eval(e->args[1]);auto release=eval(e->args[2]);if(!raw.object)return keep(defaults(e->type));auto&o=get(raw.object,p);if(!o.pointer)return keep(defaults(e->type));if(o.managed)fail(p,"resource already has release action");o.managed=true;o.release=release.function;return keep(raw);}
        if(e->op=="cstr"){auto s=utf8(scalars(eval(e->args[1]).text));if(s.find('\0')!=std::string::npos)fail(p,"C string contains NUL");v=object(e->type);auto&o=get(v.object,p);o.buffer.assign(s.begin(),s.end());o.buffer.push_back(0);o.pointer=o.buffer.data();o.managed=true;o.owned_buffer=true;return keep(v);}
        if(e->op=="bstr"){auto s=eval(e->args[1]);v=object(e->type);auto&o=get(v.object,p);o.native_state=s.bstr;o.pointer=s.bstr->data()+4;return keep(v);}
        auto callee=e->args[0];if(callee->form==Expr::Member&&(callee->op=="append"||callee->op=="pop")&&callee->args[0]->type->kind==Kind::Array){auto target=locate(callee->args[0]);auto arr=read(target);if(target.constant)fail(p,"const array mutation");if(callee->op=="append"){auto x=copy(convert(eval(e->args[1]),arr.type->element,p));if(arr.aggregate->items.size()>=size_t(INT32_MAX))fail(p,"array length overflow");arr.aggregate->items.push_back(cell(x));arr.aggregate->shape[0]=int64_t(arr.aggregate->items.size());v.type=program.named("void");return v;}if(arr.aggregate->items.empty())fail(p,"pop from empty array");auto c=arr.aggregate->items.back();v=copy(c->value);c->alive=false;arr.aggregate->items.pop_back();arr.aggregate->shape[0]=int64_t(arr.aggregate->items.size());return keep(v);}
        size_t borrow_base=borrowed.size();struct BorrowGuard{std::vector<Place>&v;size_t n;~BorrowGuard(){v.resize(n);}}borrow_guard{borrowed,borrow_base};
        Function*f=e->target;std::optional<Place>receiver;if(f&&f->owner){if(callee->form==Expr::Member){receiver=callee->args[0]->location?locate(callee->args[0]):Place{cell(eval(callee->args[0]))};if(e->receiver_field>=0){auto r=read(*receiver);auto c=r.type->kind==Kind::Class?get(r.object,p).fields.at(size_t(e->receiver_field)):r.aggregate->items.at(size_t(e->receiver_field));receiver=Place{c,{},0,0,c->value.type,{},receiver->constant};}}else receiver=frames.back()->receiver;}
        if(!f){auto fv=eval(callee);f=fv.function;if(!f)fail(p,"call of nil function");if(fv.receiver)receiver=*fv.receiver;}
        if(receiver)borrowed.push_back(*receiver);
        std::vector<Value>args;std::vector<std::optional<Place>>places;for(size_t i=1;i<e->args.size();++i){auto x=e->args[i];Value a;std::optional<Place>place;bool force=x->form==Expr::Unary&&x->op=="*";if(x->location&&!force){place=locate(x);a=read(*place);}else a=eval(x);int proj=i-1<e->projections.size()?e->projections[i-1]:-1;if(proj>=0){Cell c=a.type->kind==Kind::Class?get(a.object,p).fields.at(size_t(proj)):a.aggregate->items.at(size_t(proj));a=c->value;place=Place{c,{},0,0,c->value.type,{},place?place->constant:false};}a=convert(a,f->params[i-1].type,p);args.push_back(a);temporaries.push_back(a);places.push_back(place);if(place)borrowed.push_back(*place);}
        last_results=call(f,args,places,receiver,p);for(auto&x:last_results)temporaries.push_back(x);if(last_results.size()==1)return last_results[0];v.type=program.named("void");return v;
    }
    case Expr::Tuple:break;
    }fail(p,"expression execution unavailable");
}
std::vector<Value>VM::call(Function*f,const std::vector<Value>&given,const std::vector<std::optional<Place>>&places,std::optional<Place>receiver,const Loc&p){
    if(frames.size()>=256)fail(p,"call stack exhausted");std::vector<Value>args=given;for(size_t i=args.size();i<f->params.size();++i){if(!f->params[i].initial)fail(p,"missing argument");auto saved=std::move(frames);frames.clear();try{args.push_back(convert(eval(f->params[i].initial),f->params[i].type,p));}catch(...){frames=std::move(saved);throw;}frames=std::move(saved);}
    if(f->builtin)return builtin(f,args,places,p);if(f->external)return native->call(f,args,*this,p);
    auto frame=std::make_unique<Frame>();frame->function=f;frame->receiver=receiver;
    for(size_t i=0;i<f->params.size();++i){auto&param=f->params[i];Place at;if(param.type->composite()&&i<places.size()&&places[i])at=*places[i];else{auto c=cell(copy(args[i]));frame->owned.push_back(c);at.cell=c;}at.type=param.type;at.constant=at.constant||param.constant;frame->params.push_back(at);if(param.symbol)frame->locals[param.symbol]=at;}
    frames.push_back(std::move(frame));auto pop=[&](){for(auto&c:frames.back()->owned)if(!c->retained)c->alive=false;frames.pop_back();};
    try{Flow flow=exec(f->body);std::vector<Value>out;for(size_t i=0;i<flow.values.size();++i)out.push_back(copy(convert(flow.values[i],f->results[i],p)));pop();return out;}catch(...){pop();throw;}
}
Flow VM::exec(const S&s){if(!s)return {};if(++steps>step_limit)fail(s->token.loc,"execution step limit exceeded");if(steps>=next_collection){next_collection=steps+128;collect();}size_t root_base=temporaries.size();struct Guard{std::vector<Value>&r;size_t n;~Guard(){r.resize(n);}}guard{temporaries,root_base};const auto&p=s->token.loc;
    switch(s->form){
    case Stmt::Block:for(auto&x:s->body){auto f=exec(x);if(f.kind!=Flow::Next)return f;}break;
    case Stmt::Variable:{auto v=s->a?convert(eval(s->a),s->type,p):defaults(s->type);auto c=cell(copy(v));Place at{c,{},0,0,s->type,{},s->constant};if(frames.empty())globals[s->symbol]=at;else{frames.back()->locals[s->symbol]=at;frames.back()->owned.push_back(c);}break;}
    case Stmt::Import:run(s->imported);break;
    case Stmt::Expression:eval(s->left[0]);break;
    case Stmt::Assignment:{if(s->op!="="){Place at=locate(s->left[0]);Value old=read(at),rhs=eval(s->right[0]);std::string op=s->op.substr(0,s->op.size()-1);write(at,convert(binary(op,old,rhs,program.common(old.type,rhs.type,p),p),old.type,p),p);break;}
        std::vector<Value>values;if(s->right.size()==1&&s->right[0]->results.size()>1){eval(s->right[0]);values=last_results;}else for(auto&e:s->right)values.push_back(copy(eval(e)));
        for(size_t i=0;i<s->left.size();++i){auto e=s->left[i];if(e->form==Expr::Name&&e->op=="_")continue;values[i]=copy(convert(values[i],e->type,p));temporaries.push_back(values[i]);}
        size_t borrow_base=borrowed.size();struct TargetGuard{std::vector<Place>&v;size_t n;~TargetGuard(){v.resize(n);}}target_guard{borrowed,borrow_base};std::vector<std::optional<Place>>targets;std::set<std::string>seen;
        for(auto&e:s->left){if(e->form==Expr::Name&&e->op=="_"){targets.push_back({});continue;}Place at=locate(e);if(!seen.insert(identity(at)).second)fail(p,"duplicate assignment target");read(at);targets.push_back(at);borrowed.push_back(at);}
        for(size_t i=0;i<targets.size();++i)if(targets[i]){auto&at=*targets[i];if(!at.cell&&(!values[i].aggregate||at.shape!=values[i].aggregate->shape))fail(p,"array region shape mismatch");}
        for(size_t i=0;i<targets.size();++i)if(targets[i])write(*targets[i],values[i],p);break;}
    case Stmt::If:if(eval(s->a).boolean)return exec(s->first);else if(s->second)return exec(s->second);break;
    case Stmt::While:case Stmt::For:{if(s->form==Stmt::For)exec(s->first);while(!s->a||eval(s->a).boolean){temporaries.resize(root_base);auto f=exec(s->form==Stmt::While?s->first:s->second);if(f.kind==Flow::Returned)return f;if(f.kind==Flow::Broken)break;if(s->form==Stmt::For)exec(s->third);if(++steps>step_limit)fail(p,"execution step limit exceeded");}break;}
    case Stmt::Each:{Value source=eval(s->a);temporaries.push_back(source);Place target;if(s->first->form==Stmt::Variable){exec(s->first);target=variable(s->first->symbol,p);}else if(s->first->left[0]->op!="_")target=locate(s->first->left[0]);auto text=source.type->kind==Kind::Str?scalars(source.text):U"";size_t n=source.type->kind==Kind::Str?text.size():size_t(source.aggregate->shape[0]);for(size_t i=0;i<n;++i){Value item;if(source.type->kind==Kind::Str){item.type=program.named("char");item.character=uint32_t(text[i]);}else{auto a=source.aggregate;if(i>=size_t(a->shape[0]))fail(p,"foreach array index removed");if(a->shape.size()==1)item=a->items.at(i)->value;else{size_t count=a->items.size()/size_t(a->shape[0]);std::vector<int64_t>shape(a->shape.begin()+1,a->shape.end());item=read({{},a,i*count,count,program.array(source.type->element,shape),shape});}}if(target.cell||target.area)write(target,convert(item,target.type,p),p);auto f=exec(s->second);if(f.kind==Flow::Returned)return f;if(f.kind==Flow::Broken)break;}break;}
    case Stmt::Switch:{Value value=eval(s->a);Stmt::Arm*selected=nullptr,*fallback=nullptr;for(auto&a:s->arms){if(a.fallback)fallback=&a;for(auto&label:a.labels){std::set<std::pair<size_t,size_t>>seen;if(equal(value,convert(eval(label),value.type,p),seen))selected=&a;}}if(!selected)selected=fallback;if(selected)return exec(selected->body);break;}
    case Stmt::Return:{Flow f;f.kind=Flow::Returned;for(auto&e:s->right)f.values.push_back(copy(eval(e)));return f;}
    case Stmt::Break:return {Flow::Broken,{}};case Stmt::Continue:return {Flow::Continued,{}};
    case Stmt::Fn:case Stmt::Alias:case Stmt::TypeDef:case Stmt::Empty:break;
    }return {};
}
void VM::mark(const Value&v,std::set<size_t>&live){if(v.aggregate)for(auto&c:v.aggregate->items)if(c->alive)mark(c->value,live);if(v.receiver)mark_place(*v.receiver,live);if(v.object&&v.object<heap.size()&&heap[v.object]&&heap[v.object]->alive){if(live.insert(v.object).second)for(auto&c:heap[v.object]->fields)if(c->alive)mark(c->value,live);}}
void VM::index_owners(){
    cell_owners.clear();area_owners.clear();
    std::function<void(const Cell&,size_t)> visit=[&](const Cell& slot,size_t owner){
        if(!slot->alive)return;
        cell_owners.emplace(slot.get(),owner);
        if(slot->value.aggregate){
            auto& area=slot->value.aggregate;
            if(area_owners.emplace(area.get(),owner).second)
                for(auto& child:area->items)visit(child,owner);
        }
    };
    for(size_t id=1;id<heap.size();++id)
        if(heap[id]&&heap[id]->alive)
            for(auto& field:heap[id]->fields)visit(field,id);
}
void VM::mark_place(const Place&p,std::set<size_t>&live){
    // An interior binding roots its containing object. Build the reverse index
    // once per marking phase rather than scanning the heap for every binding.
    size_t owner=0;
    if(p.cell){auto it=cell_owners.find(p.cell.get());if(it!=cell_owners.end())owner=it->second;}
    else if(p.area){auto it=area_owners.find(p.area.get());if(it!=area_owners.end())owner=it->second;}
    if(owner){Value object;object.type=heap[owner]->type;object.object=owner;mark(object,live);}
    if(p.cell){if(p.cell->alive)mark(p.cell->value,live);}
    else if(p.area)for(size_t i=0;i<p.count&&p.start+i<p.area->items.size();++i)
        if(p.area->items[p.start+i]->alive)mark(p.area->items[p.start+i]->value,live);
}
void VM::collect(bool final){if(collecting)return;collecting=true;struct Flag{bool&b;~Flag(){b=false;}}flag{collecting};do{std::set<size_t>live;for(auto&o:heap)if(o)o->references=uint64_t(o->reference.use_count());if(!final){index_owners();for(auto&g:globals)mark_place(g.second,live);for(auto&f:frames){for(auto&l:f->locals)mark_place(l.second,live);for(auto&p:f->params)mark_place(p,live);if(f->receiver)mark_place(*f->receiver,live);}for(auto&v:temporaries)mark(v,live);for(auto&p:borrowed)mark_place(p,live);}
    if(!final)next_collection=steps+std::max<size_t>(128,live.size()*4);
    std::vector<size_t>batch;for(size_t i=1;i<heap.size();++i)if(heap[i]&&heap[i]->alive&&!live.count(i))batch.push_back(i);std::sort(batch.begin(),batch.end(),[&](size_t a,size_t b){return heap[a]->sequence>heap[b]->sequence;});std::optional<Error>error;
    for(auto id:batch){auto&o=*heap[id];o.finalizing=true;if(o.type->destructor){try{Value v;v.type=o.type;v.object=id;call(o.type->destructor,{}, {},Place{cell(v)},o.type->destructor->loc);}catch(const Error&e){if(!error)error=e;}catch(const std::exception&e){if(!error)error=Error({},e.what());}}}
    // Check resurrection after all destructor callbacks, while batch storage remains valid.
    if(!final){index_owners();std::set<size_t>roots;for(auto&g:globals)mark_place(g.second,roots);for(auto&f:frames)for(auto&l:f->locals)mark_place(l.second,roots);for(auto id:batch)if(roots.count(id)&&!error)error=Error({},"destructor resurrected an object");}
    for(auto id:batch){auto&o=*heap[id];try{if(o.release){Value v;v.type=program.named("class");v.object=id;call(o.release,{v},{{}},std::nullopt,{});}if(o.native_release)o.native_release();}catch(const Error&e){if(!error)error=e;}catch(const std::exception&e){if(!error)error=Error({},e.what());}}
    for(auto id:batch){auto&o=*heap[id];o.alive=false;for(auto&c:o.fields)c->alive=false;o.fields.clear();o.buffer.clear();o.native_state.reset();o.native_release={};o.pointer=nullptr;}
    if(error)throw *error;
    }while(final&&std::any_of(heap.begin()+1,heap.end(),[](const auto&o){return o&&o->alive;}));
}
void VM::link(){std::set<Function*>linked;for(auto&entry:native->calls)linked.insert(entry.first);try{for(auto&f:program.functions)if(f->external&&!f->system)native->link(f.get(),program);}catch(...){for(auto it=native->calls.begin();it!=native->calls.end();){if(!linked.count(it->first))it=native->calls.erase(it);else ++it;}throw;}}
void VM::run(Module*m){if(m->executed)return;m->executed=true;size_t borrow_base=borrowed.size();struct ImportGuard{std::vector<Place>&v;size_t n;~ImportGuard(){v.resize(n);}}import_guard{borrowed,borrow_base};for(auto&f:frames){for(auto&v:f->locals)borrowed.push_back(v.second);for(auto&v:f->params)borrowed.push_back(v);if(f->receiver)borrowed.push_back(*f->receiver);}auto saved=std::move(frames);frames.clear();try{exec(m->tree);}catch(...){frames=std::move(saved);throw;}frames=std::move(saved);}
}
