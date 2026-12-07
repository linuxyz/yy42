#include "y1.hpp"
#include <fstream>
#include <cctype>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <iconv.h>
#include <langinfo.h>
#endif

namespace y1 {
#include "unicode.inc"
std::u32string decode_utf8(const std::string&s){
    std::u32string r;for(size_t i=0;i<s.size();){uint32_t c=uint8_t(s[i++]);int n=0;uint32_t min=0;
        if(c<128){}else if(c>=0xc2&&c<=0xdf){c&=31;n=1;min=0x80;}else if(c>=0xe0&&c<=0xef){c&=15;n=2;min=0x800;}else if(c>=0xf0&&c<=0xf4){c&=7;n=3;min=0x10000;}else throw std::runtime_error("invalid UTF-8");
        while(n--){if(i==s.size()||(uint8_t(s[i])&0xc0)!=0x80)throw std::runtime_error("invalid UTF-8");c=(c<<6)|(uint8_t(s[i++])&63);}
        if(c<min||c>0x10ffff||(c>=0xd800&&c<=0xdfff))throw std::runtime_error("invalid Unicode scalar");r.push_back(char32_t(c));}return r;
}
std::string utf8(const std::u32string&s){std::string r;for(uint32_t c:s){if(c>0x10ffff||(c>=0xd800&&c<=0xdfff))throw std::runtime_error("invalid Unicode scalar");if(c<128)r+=char(c);else if(c<2048){r+=char(0xc0|(c>>6));r+=char(0x80|(c&63));}else if(c<65536){r+=char(0xe0|(c>>12));r+=char(0x80|((c>>6)&63));r+=char(0x80|(c&63));}else{r+=char(0xf0|(c>>18));r+=char(0x80|((c>>12)&63));r+=char(0x80|((c>>6)&63));r+=char(0x80|(c&63));}}return r;}
std::u16string utf16(const std::u32string&s){std::u16string r;for(uint32_t c:s){if(c<65536)r+=char16_t(c);else{c-=0x10000;r+=char16_t(0xd800+(c>>10));r+=char16_t(0xdc00+(c&1023));}}return r;}
std::u32string scalars(const std::u16string&s){std::u32string r;for(size_t i=0;i<s.size();++i){uint32_t c=s[i];if(c>=0xd800&&c<=0xdbff){if(i+1==s.size()||s[i+1]<0xdc00||s[i+1]>0xdfff)throw std::runtime_error("isolated UTF-16 surrogate");c=0x10000+((c-0xd800)<<10)+(s[++i]-0xdc00);}else if(c>=0xdc00&&c<=0xdfff)throw std::runtime_error("isolated UTF-16 surrogate");r+=char32_t(c);}return r;}
std::string read_source(const fs::path&p){
    std::ifstream f(p,std::ios::binary);if(!f)fail({p.u8string()},"cannot read source file");std::string bytes((std::istreambuf_iterator<char>(f)),{}),codec;bool bom=false;
    if(bytes.substr(0,3)=="\xef\xbb\xbf"){bom=true;codec="utf-8";bytes.erase(0,3);}
    else if(bytes.substr(0,2)=="\xff\xfe"){codec="utf-16le";bytes.erase(0,2);}else if(bytes.substr(0,2)=="\xfe\xff"){codec="utf-16be";bytes.erase(0,2);}
    // Coding declarations are ASCII-compatible. UTF-16 BOM is handled first.
    std::string first=bytes.substr(0,bytes.find('\n')),second;auto nl=bytes.find('\n');if(nl!=std::string::npos)second=bytes.substr(nl+1,bytes.find('\n',nl+1)-nl-1);
    auto coding=[](const std::string&line){std::string r;auto pos=line.find("coding");if(pos==std::string::npos)return r;pos+=6;if(pos==line.size()||(line[pos]!=':'&&line[pos]!='='))return r;++pos;while(pos<line.size()&&isspace(uint8_t(line[pos])))++pos;while(pos<line.size()&&(isalnum(uint8_t(line[pos]))||line[pos]=='-'||line[pos]=='_'))r+=char(tolower(uint8_t(line[pos++])));return r;};
    int skip=-1;std::string declared=coding(first);if(!declared.empty())skip=0;else{size_t q=first.find_first_not_of(" \t\r");if(q==std::string::npos||first.compare(q,2,"//")==0||first.compare(q,2,"/*")==0||first.compare(q,2,"#!")==0){declared=coding(second);if(!declared.empty())skip=1;}}
    if(p.extension()==".y0"){if(!declared.empty())skip=-1;codec="utf-8";}else if(!declared.empty()){if(bom&&declared!="utf-8"&&declared!="utf8")fail({p.u8string()},"UTF-8 BOM conflicts with coding declaration");codec=declared;}
    std::string result;
    try{
        if(codec=="utf-8"||codec=="utf8"){decode_utf8(bytes);result=bytes;}
        else if(codec=="utf-16le"||codec=="utf-16be"){if(bytes.size()%2)throw std::runtime_error("invalid UTF-16 length");std::u16string u;for(size_t i=0;i<bytes.size();i+=2){uint16_t a=uint8_t(bytes[i]),b=uint8_t(bytes[i+1]);u+=char16_t(codec=="utf-16le"?a|(b<<8):b|(a<<8));}result=utf8(scalars(u));}
        else if(codec=="latin-1"||codec=="latin1"||codec=="iso-8859-1"){std::u32string u;for(uint8_t c:bytes)u+=char32_t(c);result=utf8(u);}
        else{
#ifdef _WIN32
            UINT cp=CP_ACP;if(codec=="gbk"||codec=="cp936")cp=936;else if(codec=="gb18030")cp=54936;else if(codec=="big5"||codec=="cp950")cp=950;else if(codec=="cp1252"||codec=="windows-1252")cp=1252;else if(codec=="ascii"||codec=="us-ascii")cp=20127;else if(!codec.empty())throw std::runtime_error("unknown source encoding: "+codec);
            if(bytes.empty())result="";else{int count=MultiByteToWideChar(cp,MB_ERR_INVALID_CHARS,bytes.data(),int(bytes.size()),nullptr,0);if(!count)throw std::runtime_error("invalid source encoding");std::wstring w(size_t(count),0);if(!MultiByteToWideChar(cp,MB_ERR_INVALID_CHARS,bytes.data(),int(bytes.size()),w.data(),count))throw std::runtime_error("invalid source encoding");result=utf8(scalars(std::u16string(w.begin(),w.end())));}
#else
            if(codec.empty())codec=nl_langinfo(CODESET);iconv_t cd=iconv_open("UTF-8",codec.c_str());if(cd==(iconv_t)-1)throw std::runtime_error("unknown source encoding: "+codec);std::vector<char>out(bytes.size()*4+16);char*in=bytes.data(),*op=out.data();size_t il=bytes.size(),ol=out.size();size_t rc=iconv(cd,&in,&il,&op,&ol);iconv_close(cd);if(rc==size_t(-1))throw std::runtime_error("invalid source encoding");result.assign(out.data(),op);
#endif
        }
    }catch(const std::exception&e){fail({p.u8string()},e.what());}
    // Preserve source lines while removing directives.
    if(skip>=0){size_t start=0;if(skip==1)start=result.find('\n')+1;size_t end=result.find_first_of("\r\n",start);if(end==std::string::npos)end=result.size();result.erase(start,end-start);}
    if(result.rfind("#!",0)==0){auto end=result.find_first_of("\r\n");result.erase(0,end==std::string::npos?result.size():end);}
    return result;
}
template<size_t N>static bool in_ranges(uint32_t c,const std::pair<uint32_t,uint32_t>(&r)[N]){auto i=std::upper_bound(std::begin(r),std::end(r),std::make_pair(c,UINT32_MAX));return i!=std::begin(r)&&c<=(--i)->second;}
static char32_t normalized(char32_t c){if(c==U'【')return U'[';if(c==U'】')return U']';if(c>=0xff01&&c<=0xff5e){char32_t a=c-0xfee0;if(a!=U'_'&&!((a>=U'A'&&a<=U'Z')||(a>=U'a'&&a<=U'z')||(a>=U'0'&&a<=U'9')))return a;}if(c==U'＿')return U'_';return c;}
std::vector<Token> lex(const std::string&s,const std::string&file){
    std::u32string u;try{u=decode_utf8(s);}catch(const std::exception&e){fail({file},e.what());}std::vector<Token>r;size_t p=0;int line=1,col=1;bool only_space=true;
    auto get=[&](){char32_t c=u[p++];if(c==U'\r'){if(p<u.size()&&u[p]==U'\n')++p;++line;col=1;only_space=true;return U'\n';}if(c==U'\n'){++line;col=1;only_space=true;}else ++col;return c;};
    auto peek=[&](size_t n=0){return p+n<u.size()?normalized(u[p+n]):char32_t(0);};
    while(p<u.size()){
        Loc loc{file,line,col};char32_t c=peek();if(c==U' '||c==U'\t'){get();continue;}
        if(c==U'\r'||c==U'\n'){get();r.push_back({"\n",loc,Token::Newline});continue;}
        if((c==U'/'&&peek(1)==U'/')||(c==U'#'&&only_space)){while(p<u.size()&&peek()!=U'\r'&&peek()!=U'\n')get();continue;}
        if(c==U'/'&&peek(1)==U'*'){get();get();bool closed=false;while(p<u.size()){if(peek()==U'*'&&peek(1)==U'/'){get();get();closed=true;break;}get();}if(!closed)fail(loc,"unterminated block comment");continue;}
        only_space=false;
        if(u[p]==U'R'&&p+1<u.size()&&(u[p+1]==U'"'||u[p+1]==U'＂'||u[p+1]==U'“')){
            get();char32_t quote=get(),close=quote==U'“'?U'”':quote;std::u32string tag,value;
            while(p<u.size()&&u[p]!=U'('){char32_t x=get();if(tag.size()==16||!(x==U'_'||(x>=U'a'&&x<=U'z')||(x>=U'A'&&x<=U'Z')||(x>=U'0'&&x<=U'9')))fail(loc,"invalid raw string tag");tag+=x;}
            if(p==u.size())fail(loc,"unterminated raw string");get();std::u32string ending=U")"+tag+close;bool closed=false;
            while(p<u.size()){if(u.compare(p,ending.size(),ending)==0){for(size_t i=0;i<ending.size();++i)get();closed=true;break;}value+=get();}
            if(!closed)fail(loc,"unterminated raw string");r.push_back({utf8(value),loc,Token::String});continue;
        }
        char32_t open=u[p],end=0;Token::Kind kind=Token::String;
        if(open==U'"'||open==U'＂')end=open;else if(open==U'“')end=U'”';else if(open==U'\''||open==U'＇'){end=open;kind=Token::Character;}else if(open==U'‘'){end=U'’';kind=Token::Character;}
        if(end){get();std::u32string value;bool closed=false;while(p<u.size()){char32_t x=get();if(x==end){closed=true;break;}if(x==U'\n')fail(loc,"newline in literal");if(x==U'\\'){if(p==u.size())fail(loc,"unfinished escape");x=get();switch(x){case U'n':x=U'\n';break;case U'r':x=U'\r';break;case U't':x=U'\t';break;case U'0':x=0;break;case U'\\':case U'\'':case U'"':break;case U'u':{if(p==u.size()||get()!=U'{')fail(loc,"expected unicode escape brace");uint32_t n=0;int digits_count=0;while(p<u.size()&&u[p]!=U'}'){char32_t d=get();int v=d>=U'0'&&d<=U'9'?int(d-U'0'):d>=U'a'&&d<=U'f'?int(d-U'a'+10):d>=U'A'&&d<=U'F'?int(d-U'A'+10):-1;if(v<0||++digits_count>6)fail(loc,"invalid unicode escape");n=n*16+uint32_t(v);}if(!digits_count||p==u.size()||get()!=U'}'||n>0x10ffff||(n>=0xd800&&n<=0xdfff))fail(loc,"invalid unicode scalar");x=char32_t(n);break;}default:fail(loc,"unknown escape");}}value+=x;}if(!closed)fail(loc,"unterminated literal");if(kind==Token::Character&&value.size()>1)fail(loc,"character requires one scalar");r.push_back({utf8(value),loc,kind});continue;}
        if(c==U'_'||in_ranges(c,letters)){std::u32string word;while(p<u.size()&&(peek()==U'_'||in_ranges(u[p],letters)||in_ranges(u[p],digits)))word+=get();std::string w=utf8(word);if(w.size()>256)fail(loc,"identifier exceeds 256 UTF-8 bytes");r.push_back({w,loc,Token::Word});continue;}
        if(c>=U'0'&&c<=U'9'){std::string n;while(p<u.size()){char32_t x=peek();if((x>=U'0'&&x<=U'9')||(x>=U'a'&&x<=U'z')||(x>=U'A'&&x<=U'Z')||x==U'_'||x==U'.'||((x==U'+'||x==U'-')&&!n.empty()&&((n.size()>1&&n[0]=='0'&&(n[1]=='x'||n[1]=='X'))?(n.back()=='p'||n.back()=='P'):(n.back()=='e'||n.back()=='E')))){n+=char(x);get();}else break;}if(n.front()=='_'||n.back()=='_'||n.find("__")!=std::string::npos)fail(loc,"invalid numeric separator");r.push_back({n,loc,Token::Number});continue;}
        if(c==U'$'){get();std::string n="$";if(peek()==U'#'){get();n+='#';}else{while(peek()>=U'0'&&peek()<=U'9'){n+=char(peek());get();}if(n.size()==1||(n.size()>2&&n[1]=='0'))fail(loc,"invalid parameter token");}r.push_back({n,loc,Token::Word});continue;}
        std::string op;for(int k=3;k>=1;--k){std::string candidate;for(int j=0;j<k;++j){char32_t x=peek(size_t(j));if(x&&x<128)candidate+=char(x);}static const std::set<std::string>multi={"<<=",">>=","+=","-=","*=","/=","%=","&=","|=","^=","==","!=","<=",">=","&&","||","<<",">>","++","--","->"};if(k==1||multi.count(candidate)){op=candidate;for(int j=0;j<k;++j)get();break;}}
        if(op=="++"||op=="--"||op=="->"||op.empty()||std::string("()[]{}.,;:+-*/%&|^~!?=<>" ).find(op[0])==std::string::npos)fail(loc,"invalid token: "+op);r.push_back({op,loc,Token::Symbol});
    }
    r.push_back({"<eof>",{file,line,col},Token::End});return r;
}

Token Parser::need(const std::string&s){if(!at(s))fail(peek().loc,"expected '"+s+"', got '"+peek().text+"'");return take();}
Token Parser::identifier(bool placeholder){Token x=take();if(x.kind!=Token::Word||(!placeholder&&x.text=="_")||(!x.text.empty()&&x.text[0]=='$'))fail(x.loc,"expected identifier");static const std::set<std::string>reserved={"and","async","await","box","enum","from","goto","impl","let","match","mut","or","pointer","ptr","pub","ref","self","Self","trait","union","var","void","where","yield","bool","char","str","i8","i16","i32","i64","i128","i256","u8","u16","u32","u64","u128","u256","f32","f64","true","false","nil","struct","class","using","fn","return","const","new","this","if","else","while","for","switch","case","default","break","continue","import","as","extern","sizeof"};if(reserved.count(x.text))fail(x.loc,"reserved name: "+x.text);return x;}
void Parser::lines(){while(peek().kind==Token::Newline)++p;}
void Parser::ending(){if(eat(";")){lines();return;}if(peek().kind==Token::Newline){lines();return;}if(at("}")||peek().kind==Token::End)return;fail(peek().loc,"expected statement end");}
TS Parser::type(){
    auto n=std::make_shared<TypeSyntax>();n->loc=peek().loc;if(eat("(")){n=type();need(")");}
    else if(eat("fn")){n->function=true;need("(");lines();if(!at(")"))do{lines();bool ro=eat("const");n->params.push_back(type());n->parameter_const.push_back(ro);lines();}while(eat(",")&&!at(")"));need(")");if(!at("[")&&peek().kind!=Token::Newline&&(peek().text=="("||peek().text=="fn"||peek().kind==Token::Word)){// A result is parsed only when followed by a declaration name in statement context.
            static const std::set<std::string>builtin={"bool","char","str","class","i8","i16","i32","i64","i128","i256","u8","u16","u32","u64","u128","u256","f32","f64"};
            if(at("(")||at("fn")||builtin.count(peek().text)||peek(1).kind==Token::Word||peek(1).text==".")n->results=results();
        }}else{Token base=take();if(base.kind!=Token::Word||base.text=="_"||base.text[0]=='$')fail(base.loc,"expected type");n->name=base.text;while(eat("."))n->name+="."+identifier().text;}
    while(eat("[")){TypeSyntax::Suffix s;lines();if(eat("*")){s.mode=-2;need("]");}else if(eat("]")){s.mode=-1;s.dimensions.resize(1);}else if(at(",")){s.mode=-1;s.dimensions.resize(1);while(eat(","))s.dimensions.push_back(nullptr);need("]");}else{do{lines();s.dimensions.push_back(expression());lines();}while(eat(","));need("]");}n->suffix.push_back(std::move(s));}return n;
}
std::vector<TS> Parser::results(){std::vector<TS>r;if(eat("(")){r.push_back(type());need(",");r.push_back(type());while(eat(",")&&!at(")"))r.push_back(type());need(")");}else r.push_back(type());return r;}
std::vector<E> Parser::expressions(const std::string&end,bool fields,std::vector<std::string>*labels){std::vector<E>r;lines();if(!at(end))do{lines();if(fields){labels->push_back(identifier().text);need(":");}r.push_back(expression());lines();}while(eat(",")&&!at(end));need(end);return r;}
E Parser::primary(){
    lines();Token x=take();auto e=std::make_shared<Expr>();e->token=x;
    if(x.kind==Token::Number||x.kind==Token::String||x.kind==Token::Character||x.text=="true"||x.text=="false"||x.text=="nil"){e->form=Expr::Literal;return e;}
    if(x.text=="("){e=expression();need(")");return e;}
    if(x.text=="["){e->form=Expr::ArrayLiteral;e->args=expressions("]");return e;}
    if(x.text=="new"){e->form=Expr::New;if(!at("("))e->syntax=type();need("(");e->args=expressions(")",true,&e->labels);return e;}
    if(x.text=="sizeof"){e->form=Expr::Sizeof;need("(");e->syntax=type();need(")");return e;}
    if(x.text=="+"||x.text=="-"||x.text=="!"||x.text=="~"||x.text=="*"){e->form=Expr::Unary;e->op=x.text;e->args.push_back(expression(13));return e;}
    if(x.kind!=Token::Word)fail(x.loc,"expected expression");e->form=Expr::Name;e->op=x.text;
    // Array type cast, e.g. u8[*](text).
    if(at("[")){size_t save=p-1;try{p=save;auto ts=type();if(at("(")&&!ts->suffix.empty()){take();e->form=Expr::Call;e->op="typecast";e->syntax=ts;e->args=expressions(")");return e;}}catch(const Error&){}p=save+1;}
    return e;
}
E Parser::expression(int minimum){
    E left=primary();static const std::map<std::string,int>prec={{"||",1},{"&&",2},{"|",3},{"^",4},{"&",5},{"==",6},{"!=",6},{"<",7},{"<=",7},{">",7},{">=",7},{"<<",8},{">>",8},{"+",9},{"-",9},{"*",10},{"/",10},{"%",10}};
    for(;;){
        if(at("(")&&14>=minimum){auto e=std::make_shared<Expr>();e->token=take();e->form=Expr::Call;e->args.push_back(left);auto args=expressions(")");e->args.insert(e->args.end(),args.begin(),args.end());left=e;continue;}
        if(at(".")&&14>=minimum){auto e=std::make_shared<Expr>();e->token=take();e->form=Expr::Member;e->op=identifier().text;e->args={left};left=e;continue;}
        if(at("[")&&14>=minimum){auto e=std::make_shared<Expr>();e->token=take();e->form=Expr::Index;e->args={left};lines();if(at("]")||at(",")){e->op="dimension";while(eat(","))e->labels.push_back(",");need("]");}else{auto indices=expressions("]");e->args.insert(e->args.end(),indices.begin(),indices.end());}left=e;continue;}
        if(at("{")&&14>=minimum&&(left->form==Expr::Name||left->form==Expr::Member)){auto e=std::make_shared<Expr>();e->token=take();e->form=Expr::RecordLiteral;e->args={left};auto a=expressions("}",true,&e->labels);e->args.insert(e->args.end(),a.begin(),a.end());left=e;continue;}
        if(at("?")&&minimum<=0){auto e=std::make_shared<Expr>();e->token=take();e->form=Expr::Conditional;e->args={left,expression()};need(":");e->args.push_back(expression());left=e;continue;}
        if(peek().kind!=Token::Symbol)break;auto it=prec.find(peek().text);if(it==prec.end()||it->second<minimum)break;auto e=std::make_shared<Expr>();e->token=take();e->form=Expr::Binary;e->op=e->token.text;e->args={left,expression(it->second+1)};left=e;
    }return left;
}
Function*Parser::function(TP,bool external,std::string lib){Token start=need("fn");auto f=std::make_unique<Function>();f->loc=start.loc;f->external=external;f->library=std::move(lib);f->name=identifier().text;need("(");lines();if(!at(")"))do{lines();Param a;a.loc=peek().loc;a.constant=eat("const");a.syntax=type();a.name=identifier(true).text;if(eat("="))a.initial=expression();f->params.push_back(std::move(a));lines();}while(eat(",")&&!at(")"));need(")");if(!at("{")&&!at("as")&&!at(";")&&peek().kind!=Token::Newline&&peek().kind!=Token::End)f->result_syntax=results();
    if(external){if(eat("as")){Token sym=take();if(sym.kind!=Token::String)fail(sym.loc,"expected external symbol string");f->external_symbol=sym.text;}ending();}else{lines();f->body=block();}
    Function*out=f.get();functions.push_back(std::move(f));return out;
}
S Parser::block(){Token x=need("{");auto s=std::make_shared<Stmt>();s->form=Stmt::Block;s->token=x;lines();while(!at("}")){if(peek().kind==Token::End)fail(peek().loc,"unterminated block");s->body.push_back(statement());lines();}need("}");return s;}
S Parser::simple(bool header){
    auto s=std::make_shared<Stmt>();s->token=peek();size_t save=p;
    try{bool constant=eat("const");TS ts=type();if(peek().kind==Token::Word&&peek().text!="_"){Token n=identifier();if(at("=")||at(";")||at(":")||at(")")||at("}")||peek().kind==Token::Newline||peek().kind==Token::End){s->form=Stmt::Variable;s->syntax=ts;s->name=n.text;s->constant=constant;if(eat("="))s->a=expression();if(!header)ending();return s;}}}catch(const Error&){}p=save;
    s->left.push_back(expression());while(eat(","))s->left.push_back(expression());static const std::set<std::string>assign={"=","+=","-=","*=","/=","%=","<<=",">>=","&=","|=","^="};
    if(assign.count(peek().text)){s->form=Stmt::Assignment;s->op=take().text;s->right.push_back(expression());while(eat(","))s->right.push_back(expression());}else{s->form=Stmt::Expression;if(s->left.size()!=1)fail(s->token.loc,"comma is not an expression");}if(!header)ending();return s;
}
S Parser::statement(bool header){
    lines();Token x=peek();auto s=std::make_shared<Stmt>();s->token=x;
    if(eat(";"))return s;if(at("{"))return block();
    if(at("fn")&&peek(1).text!="("){s->form=Stmt::Fn;s->function=function();return s;}
    if(at("struct")||(at("class")&&peek(2).text=="{")){take();s->form=Stmt::TypeDef;s->is_class=x.text=="class";s->name=identifier().text;need("{");lines();while(!at("}")){if(at("~")){Token d=take();auto f=std::make_unique<Function>();f->loc=d.loc;f->name=identifier().text;f->destructor=true;need("(");need(")");lines();f->body=block();auto m=std::make_shared<Stmt>();m->form=Stmt::Fn;m->token=d;m->function=f.get();functions.push_back(std::move(f));s->body.push_back(m);}else s->body.push_back(statement());lines();}need("}");ending();return s;}
    if(eat("using")){s->form=Stmt::Alias;s->name=identifier().text;need("=");s->syntax=type();ending();return s;}
    if(eat("extern")){s->form=Stmt::Block;s->op="extern";std::string lib;if(eat("(")){Token t=take();if(t.kind!=Token::String)fail(t.loc,"expected library name");lib=t.text;need(")");}need("{");lines();while(!at("}")){auto n=std::make_shared<Stmt>();n->form=Stmt::Fn;n->token=peek();n->function=function(nullptr,true,lib);s->body.push_back(n);lines();}need("}");eat(";");return s;}
    if(eat("import")){s->form=Stmt::Import;if(peek().kind==Token::String)s->path=take().text;else{while(!at(";")&&!at("as")&&peek().kind!=Token::Newline&&peek().kind!=Token::End){s->path+=take().text;}}if(eat("as"))s->name=identifier().text;else{s->name=fs::path(s->path).filename().u8string();auto name_tokens=lex(s->name,x.loc.file);if(name_tokens.size()!=2||name_tokens[0].kind!=Token::Word)fail(x.loc,"module path requires an alias");}ending();return s;}
    if(eat("if")){s->form=Stmt::If;need("(");s->a=expression();need(")");lines();s->first=statement();size_t save=p;lines();if(eat("else")){lines();s->second=statement();}else p=save;return s;}
    if(eat("while")){s->form=Stmt::While;need("(");s->a=expression();need(")");lines();s->first=statement();return s;}
    if(eat("for")){s->form=Stmt::For;need("(");lines();if(!at(";"))s->first=simple(true);if(eat(":")){s->form=Stmt::Each;s->a=expression();need(")");lines();s->second=statement();return s;}need(";");lines();if(!at(";"))s->a=expression();need(";");lines();if(!at(")"))s->third=simple(true);need(")");lines();s->second=statement();return s;}
    if(eat("switch")){s->form=Stmt::Switch;need("(");s->a=expression();need(")");lines();need("{");lines();while(!at("}")){Stmt::Arm arm;if(eat("default"))arm.fallback=true;else{need("case");arm.labels.push_back(expression());while(eat(","))arm.labels.push_back(expression());}need(":");arm.body=std::make_shared<Stmt>();arm.body->form=Stmt::Block;lines();while(!at("case")&&!at("default")&&!at("}")){arm.body->body.push_back(statement());lines();}s->arms.push_back(std::move(arm));}need("}");return s;}
    if(eat("return")){s->form=Stmt::Return;if(!at(";")&&!at("}")&&peek().kind!=Token::Newline&&peek().kind!=Token::End){bool tuple_group=false;if(at("(")){int depth=0;for(size_t i=p;i<t.size();++i){if(t[i].kind!=Token::Symbol)continue;if(t[i].text=="(")++depth;else if(t[i].text==")"){if(--depth==0)break;}else if(t[i].text==","&&depth==1){tuple_group=true;break;}}}bool grouped=tuple_group&&eat("(");s->right.push_back(expression());while(eat(","))s->right.push_back(expression());if(grouped)need(")");}ending();return s;}
    if(eat("break")){s->form=Stmt::Break;ending();return s;}if(eat("continue")){s->form=Stmt::Continue;ending();return s;}
    return simple(header);
}
S Parser::parse(){auto s=std::make_shared<Stmt>();s->form=Stmt::Block;s->token=peek();lines();while(peek().kind!=Token::End){s->body.push_back(statement());lines();}return s;}
}
