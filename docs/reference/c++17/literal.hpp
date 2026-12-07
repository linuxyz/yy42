#pragma once
#include "y1.hpp"
#include <cstdlib>

namespace y1 {
struct NumericLiteral {
    std::string type;
    Integer integer;
    double real=0;
    bool floating=false;
};
inline NumericLiteral numeric_literal(std::string text,const Loc&loc) {
    NumericLiteral out;
    bool hex=text.size()>2&&text[0]=='0'&&(text[1]=='x'||text[1]=='X');
    bool bin=text.size()>2&&text[0]=='0'&&(text[1]=='b'||text[1]=='B');
    auto digit=[&](char c){return c>='0'&&c<=(bin?'1':'9')||(hex&&((c>='a'&&c<='f')||(c>='A'&&c<='F')));};
    size_t exponent=text.find_first_of(hex?"pP":"eE");
    for(size_t i=0;i<text.size();++i)if(text[i]=='_'){
        auto valid=[&](char c){return exponent!=std::string::npos&&i>exponent?c>='0'&&c<='9':digit(c);};
        if(!i||i+1==text.size()||!valid(text[i-1])||!valid(text[i+1]))fail(loc,"invalid numeric separator");
    }
    text.erase(std::remove(text.begin(),text.end(),'_'),text.end());
    for(int bits:{8,16,32,64,128,256})for(char sign:{'i','u'}){
        std::string suffix=std::string(1,sign)+std::to_string(bits);
        if(text.size()>suffix.size()&&text.compare(text.size()-suffix.size(),suffix.size(),suffix)==0){out.type=suffix;text.resize(text.size()-suffix.size());}
    }
    out.floating=!bin&&((hex&&text.find_first_of("pP")!=std::string::npos)||(!hex&&(text.find_first_of(".eE")!=std::string::npos||text.size()>3&&(text.substr(text.size()-3)=="f32"||text.substr(text.size()-3)=="f64"))));
    if(out.floating){
        if(!out.type.empty())fail(loc,"integer suffix on floating literal");
        out.type="f64";
        if(text.size()>3&&(text.substr(text.size()-3)=="f32"||text.substr(text.size()-3)=="f64")){out.type=text.substr(text.size()-3);text.resize(text.size()-3);}
        if(hex&&(text.size()<3||!digit(text[2])))fail(loc,"hex float requires a leading digit");
        char*end=nullptr;out.real=out.type=="f32"?double(std::strtof(text.c_str(),&end)):std::strtod(text.c_str(),&end);
        if(end!=text.c_str()+text.size()||!std::isfinite(out.real))fail(loc,"invalid or overflowing float literal");
    }else{
        try{out.integer=Integer::parse(text);}catch(const std::exception&e){fail(loc,e.what());}
        if(!out.type.empty()){
            if(!out.integer.fits(std::stoi(out.type.substr(1)),out.type[0]=='i'))fail(loc,"integer literal outside suffix range");
        }else{
            for(int bits:{32,64,128,256})if(out.integer.fits(bits,true)){out.type="i"+std::to_string(bits);break;}
            if(out.type.empty())fail(loc,"integer literal exceeds i256");
        }
    }
    return out;
}
}
