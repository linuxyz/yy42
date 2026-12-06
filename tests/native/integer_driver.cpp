#include "runtime/integer.hpp"
#include <iostream>
int main(){std::string op,first,second;while(std::cin>>op>>first>>second){auto a=y1::Integer::parse(first),b=y1::Integer::parse(second);try{auto r=op.size()>1&&op[0]=='b'?y1::Integer::bitop(a,b,std::stoi(op.substr(2)),true,op[1]):op=="+"?a+b:op=="-"?a-b:op=="*"?a*b:op=="/"?a/b:a%b;std::cout<<r.str()<<"\n";}catch(const std::exception&e){std::cout<<"error:"<<e.what()<<"\n";}}}
