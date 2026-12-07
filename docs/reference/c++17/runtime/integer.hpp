#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace y1 {
// Signed mathematical integer. Width/range belong to the Y1 type, not this storage.
struct Integer {
    bool negative = false;
    std::vector<uint32_t> words;
    Integer(int64_t n = 0) {
        negative = n < 0;
        uint64_t u = negative ? uint64_t(-(n + 1)) + 1 : uint64_t(n);
        if (u) words.push_back(uint32_t(u));
        if (u >> 32) words.push_back(uint32_t(u >> 32));
    }
    void trim() { while (!words.empty() && !words.back()) words.pop_back(); if (words.empty()) negative = false; }
    bool zero() const { return words.empty(); }
    int bits() const { if (zero()) return 0; uint32_t w = words.back(); int b = 0; while (w) { ++b; w >>= 1; } return int((words.size()-1)*32)+b; }
    bool bit(int n) const { return n >= 0 && size_t(n/32) < words.size() && ((words[size_t(n/32)] >> (n%32)) & 1); }
    void set(int n) { if (size_t(n/32) >= words.size()) words.resize(size_t(n/32)+1); words[size_t(n/32)] |= uint32_t(1) << (n%32); }
    static int magnitude(const Integer& a, const Integer& b) {
        if (a.words.size() != b.words.size()) return a.words.size() < b.words.size() ? -1 : 1;
        for (size_t i=a.words.size(); i--;) if (a.words[i] != b.words[i]) return a.words[i] < b.words[i] ? -1 : 1;
        return 0;
    }
    friend int compare(const Integer& a,const Integer& b) {
        if (a.negative != b.negative) return a.negative ? -1 : 1;
        return magnitude(a,b)*(a.negative?-1:1);
    }
    friend bool operator==(const Integer&a,const Integer&b){ return compare(a,b)==0; }
    friend bool operator!=(const Integer&a,const Integer&b){ return compare(a,b)!=0; }
    friend bool operator<(const Integer&a,const Integer&b){ return compare(a,b)<0; }
    friend bool operator>(const Integer&a,const Integer&b){ return compare(a,b)>0; }
    friend bool operator<=(const Integer&a,const Integer&b){ return compare(a,b)<=0; }
    friend bool operator>=(const Integer&a,const Integer&b){ return compare(a,b)>=0; }
    Integer operator-() const { Integer r=*this; if(!r.zero())r.negative=!r.negative;return r; }
    static Integer addmag(const Integer&a,const Integer&b) {
        Integer r; r.words.resize(std::max(a.words.size(),b.words.size())); uint64_t c=0;
        for(size_t i=0;i<r.words.size();++i){c+=(i<a.words.size()?a.words[i]:0ULL)+(i<b.words.size()?b.words[i]:0ULL);r.words[i]=uint32_t(c);c>>=32;}
        if(c)r.words.push_back(uint32_t(c));return r;
    }
    static Integer submag(const Integer&a,const Integer&b) {
        Integer r;r.words.resize(a.words.size());uint64_t borrow=0;
        for(size_t i=0;i<a.words.size();++i){uint64_t x=a.words[i],y=(i<b.words.size()?b.words[i]:0ULL)+borrow;r.words[i]=uint32_t(x-y);borrow=x<y;}
        r.trim();return r;
    }
    friend Integer operator+(const Integer&a,const Integer&b){
        Integer r;if(a.negative==b.negative){r=addmag(a,b);r.negative=a.negative;}else if(magnitude(a,b)>=0){r=submag(a,b);r.negative=a.negative;}else{r=submag(b,a);r.negative=b.negative;}r.trim();return r;
    }
    friend Integer operator-(const Integer&a,const Integer&b){return a+(-b);}
    friend Integer operator*(const Integer&a,const Integer&b){
        Integer r;r.words.resize(a.words.size()+b.words.size());
        for(size_t i=0;i<a.words.size();++i){uint64_t c=0;for(size_t j=0;j<b.words.size();++j){uint64_t x=uint64_t(a.words[i])*b.words[j]+r.words[i+j]+c;r.words[i+j]=uint32_t(x);c=x>>32;}if(!b.zero())r.words[i+b.words.size()]=uint32_t(c);}
        r.negative=a.negative!=b.negative;r.trim();return r;
    }
    Integer shifted(int n) const {
        if(n<0)throw std::runtime_error("negative shift");Integer r;
        if(zero())return r;r.words.resize(words.size()+size_t(n/32)+1);uint64_t c=0;
        for(size_t i=0;i<words.size();++i){uint64_t x=(uint64_t(words[i])<<(n%32))|c;r.words[i+size_t(n/32)]=uint32_t(x);c=x>>32;}
        r.words[words.size()+size_t(n/32)]=uint32_t(c);r.negative=negative;r.trim();return r;
    }
    static std::pair<Integer,Integer> divmod(const Integer&a,const Integer&b){
        if(b.zero())throw std::runtime_error("division by zero");Integer q,r,den=b;den.negative=false;
        for(int i=a.bits();i--;){r=r.shifted(1);if(a.bit(i))r=r+Integer(1);if(magnitude(r,den)>=0){r=submag(r,den);q.set(i);}}
        q.negative=!q.zero()&&(a.negative!=b.negative);r.negative=!r.zero()&&a.negative;return {q,r};
    }
    friend Integer operator/(const Integer&a,const Integer&b){return divmod(a,b).first;}
    friend Integer operator%(const Integer&a,const Integer&b){return divmod(a,b).second;}
    uint64_t low() const {uint64_t x=words.empty()?0:words[0];if(words.size()>1)x|=uint64_t(words[1])<<32;return x;}
    int64_t signed64() const {uint64_t u=low();if(!negative)return int64_t(u);return -int64_t(u-1)-1;}
    double real() const {double n=0;for(size_t i=words.size();i--;)n=std::ldexp(n,32)+words[i];return negative?-n:n;}
    static Integer from_real(double x){
        if(!std::isfinite(x))throw std::runtime_error("non-finite integer conversion");Integer r;bool neg=x<0;x=std::trunc(std::abs(x));
        while(x>=1){double hi=std::floor(std::ldexp(x,-32));r.words.push_back(uint32_t(x-std::ldexp(hi,32)));x=hi;}r.negative=neg;r.trim();return r;
    }
    static Integer parse(std::string s,int base=0){
        Integer r;size_t i=0;bool neg=false;if(!s.empty()&&(s[0]=='-'||s[0]=='+')){neg=s[0]=='-';++i;}
        if(!base){base=10;if(s.size()>i+2&&s[i]=='0'&&(s[i+1]=='x'||s[i+1]=='X')){base=16;i+=2;}else if(s.size()>i+2&&s[i]=='0'&&(s[i+1]=='b'||s[i+1]=='B')){base=2;i+=2;}}
        bool any=false;for(;i<s.size();++i){char c=s[i];if(c=='_')continue;int d=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;if(d<0||d>=base)throw std::runtime_error("invalid integer");r=r*Integer(base)+Integer(d);any=true;if(r.bits()>4096)throw std::runtime_error("integer literal too large");}
        if(!any)throw std::runtime_error("empty integer");r.negative=neg&&!r.zero();return r;
    }
    std::string str() const {if(zero())return "0";Integer x=*this;x.negative=false;std::string s;while(!x.zero()){auto qr=divmod(x,Integer(10));s.push_back(char('0'+qr.second.low()));x=qr.first;}if(negative)s.push_back('-');std::reverse(s.begin(),s.end());return s;}
    static Integer pow2(int n){Integer r;r.set(n);return r;}
    bool fits(int width,bool sign)const {if(sign)return *this>=-pow2(width-1)&&*this<pow2(width-1);return !negative&&*this<pow2(width);}
    static Integer bitop(Integer a,Integer b,int width,bool sign,char op){
        Integer mod=pow2(width);if(a.negative)a=a+mod;if(b.negative)b=b+mod;Integer r;
        for(int i=0;i<width;++i){bool x=a.bit(i),y=b.bit(i);if(op=='&'?(x&&y):op=='|'?(x||y):(x!=y))r.set(i);}
        if(sign&&r.bit(width-1))r=r-mod;return r;
    }
};
}
