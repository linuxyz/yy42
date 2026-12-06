"""Materialize self-contained Y1 implementations + assertions, one algorithm/file.

Algorithms run in Y1. This generator only writes source; it does not compute their
answers or dispatch to a native algorithm implementation.
"""
from pathlib import Path
import json
import textwrap
from algorithm_signatures import array_parameters

ROOT=Path(__file__).resolve().parents[1]/'examples/algorithms'
manifest=[]

def add(name,code,test,group='std17',note=''):
    path=ROOT/group/(name+'.y1')
    path.parent.mkdir(parents=True,exist_ok=True)
    body='// coding: utf-8\n// '+name+((': '+note) if note else '')+'\n'
    body+=array_parameters(textwrap.dedent(code).strip()+'\n'+textwrap.dedent(test).strip())+'\nout("ok\\n");\n'
    path.write_text(body,encoding='utf-8')
    manifest.append({'name':name,'group':group,'file':str(path.relative_to(ROOT)).replace('\\','/'),'adaptation':note})

LESS='fn less(i32 a,i32 b) bool { return a<b; }\n'
PRED='fn positive(i32 x) bool { return x>0; }\n'
SORT='''fn insertion(i32[*] a) { for(i32 i=1;i<a.len;i+=1){i32 key=a[i];i32 j=i-1;while(j>=0 && a[j]>key){a[j+1]=a[j];j-=1;}a[j+1]=key;} }\n'''
VECTOR='''fn zeros(i32 n) i32[*] { i32[*] a; for(i32 i=0;i<n;i+=1){a.append(0);} return a; }\n'''

def standard():
    for name,result,stop in [('all_of','true','!pred(x)'),('any_of','false','pred(x)'),('none_of','true','pred(x)')]:
        early='false' if result=='true' else 'true'
        add(name,PRED+f'fn {name}(const i32[*] a,fn(i32) bool pred) bool {{ for(i32 x:a){{if({stop}){{return {early};}}}}return {result}; }}',
            f'i32[*] yes=[1,2,3]; i32[*] empty; i32[*] mixed=[-1,2]; assert({name}(yes,positive)=='+('false' if name=='none_of' else 'true')+f'); assert({name}(empty,positive)=={result}); assert({name}(mixed,positive)=='+('true' if name=='any_of' else 'false')+');')
    for name,limited in [('for_each',False),('for_each_n',True)]:
        params='const i32[*] a, '+('i32 n, ' if limited else '')+'fn(i32) action'
        bound='n' if limited else 'a.len'
        add(name,'i32 total;\nfn visit(i32 x){total+=x;}\n'+f'fn {name}({params}) {{ for(i32 i=0;i<{bound};i+=1){{action(a[i]);}} }}',f'i32[*] a=[1,2,3]; {name}(a,'+('2,' if limited else '')+'visit); assert(total=='+('3' if limited else '6')+');',note='Function values replace C++ callable templates; side effects are explicit.')
    add('count','fn count(const i32[*] a,i32 value) i32 {i32 n;for(i32 x:a){if(x==value){n+=1;}}return n;}','i32[*] a=[2,1,2,3]; assert(count(a,2)==2); assert(count(a,9)==0);')
    add('count_if',PRED+'fn count_if(const i32[*] a,fn(i32) bool pred) i32 {i32 n;for(i32 x:a){if(pred(x)){n+=1;}}return n;}','i32[*] a=[-2,1,0,3]; assert(count_if(a,positive)==2);')
    for name,condition in [('find','a[i]==value'),('find_if','pred(a[i])'),('find_if_not','!pred(a[i])')]:
        param='i32 value' if name=='find' else 'fn(i32) bool pred'
        add(name,(PRED if name!='find' else '')+f'fn {name}(const i32[*] a,{param}) i32 {{for(i32 i=0;i<a.len;i+=1){{if({condition}){{return i;}}}}return a.len;}}',f'i32[*] a=[-2,1,0,3]; assert({name}(a,'+('0' if name=='find' else 'positive')+')=='+('2' if name=='find' else '1' if name=='find_if' else '0')+');',note='Iterator result -> index; end -> array.len.')
    add('mismatch','fn mismatch(const i32[*] a,const i32[*] b) (i32,i32) {i32 i;while(i<a.len && i<b.len && a[i]==b[i]){i+=1;}return i,i;}','i32[*] a=[1,2,3];i32[*] b=[1,7,3];i32 i;i32 j;i,j=mismatch(a,b);assert(i==1 && j==1);')
    add('equal','fn equal(const i32[*] a,const i32[*] b) bool {if(a.len!=b.len){return false;}for(i32 i=0;i<a.len;i+=1){if(a[i]!=b[i]){return false;}}return true;}','i32[*] a=[1,2];i32[*] b=[1,2];i32[*] c=[1,3];assert(equal(a,b));assert(!equal(a,c));')
    search='''fn search(const i32[*] a,const i32[*] needle) i32 {for(i32 i=0;i+needle.len<=a.len;i+=1){i32 j;while(j<needle.len && a[i+j]==needle[j]){j+=1;}if(j==needle.len){return i;}}return a.len;}'''
    add('search',search,'i32[*] a=[1,2,3,2,3];i32[*] b=[2,3];i32[*] empty;assert(search(a,b)==1);assert(search(a,empty)==0);')
    add('find_end','fn find_end(const i32[*] a,const i32[*] b) i32 {if(b.len==0){return a.len;}i32 result=a.len;for(i32 i=0;i+b.len<=a.len;i+=1){i32 j;while(j<b.len && a[i+j]==b[j]){j+=1;}if(j==b.len){result=i;}}return result;}','i32[*] a=[1,2,3,2,3];i32[*] b=[2,3];assert(find_end(a,b)==3);')
    add('find_first_of','fn find_first_of(const i32[*] a,const i32[*] b) i32 {for(i32 i=0;i<a.len;i+=1){for(i32 x:b){if(a[i]==x){return i;}}}return a.len;}','i32[*] a=[1,2,3];i32[*] b=[9,3];assert(find_first_of(a,b)==2);')
    add('adjacent_find','fn adjacent_find(const i32[*] a) i32 {for(i32 i=1;i<a.len;i+=1){if(a[i-1]==a[i]){return i-1;}}return a.len;}','i32[*] a=[1,2,2,3];assert(adjacent_find(a)==1);')
    add('search_n','fn search_n(const i32[*] a,i32 n,i32 value) i32 {if(n<=0){return 0;}i32 run;for(i32 i=0;i<a.len;i+=1){if(a[i]==value){run+=1;}else{run=0;}if(run==n){return i-n+1;}}return a.len;}','i32[*] a=[1,2,2,2,3];assert(search_n(a,3,2)==1);assert(search_n(a,4,2)==a.len);')
    for name in ['copy','copy_n','copy_if','copy_backward','move','move_backward']:
        params='const i32[*] a'+(',i32 n' if name=='copy_n' else ',fn(i32) bool pred' if name=='copy_if' else '')
        if name.endswith('backward'):
            code=VECTOR+f'fn {name}({params}) i32[*] {{i32[*] r=zeros(a.len);for(i32 i=a.len-1;i>=0;i-=1){{r[i]=a[i];}}return r;}}'
        else:
            bound='n' if name=='copy_n' else 'a.len'
            push='if(pred(a[i])){r.append(a[i]);}' if name=='copy_if' else 'r.append(a[i]);'
            code=(PRED if name=='copy_if' else '')+f'fn {name}({params}) i32[*] {{i32[*] r;for(i32 i=0;i<{bound};i+=1){{{push}}}return r;}}'
        call='a,2' if name=='copy_n' else 'a,positive' if name=='copy_if' else 'a'
        expected='[1,2]' if name=='copy_n' else '[1,2,3]' if name!='copy_if' else '[1,2,3]'
        add(name,code,f'i32[*] a=[1,2,3];i32[*] r={name}({call});assert(r=={expected});',note='Typed Y1 value copy; C++ move ownership is not imported.' if name.startswith('move') else '')
    for name in ['fill','fill_n']:
        params='i32[*] a,'+('i32 n,' if name=='fill_n' else '')+'i32 value';bound='n' if name=='fill_n' else 'a.len'
        add(name,f'fn {name}({params}) {{for(i32 i=0;i<{bound};i+=1){{a[i]=value;}}}}',f'i32[*] a=[1,2,3];{name}(a,'+('2,' if name=='fill_n' else '')+'9);assert(a=='+('[9,9,3]' if name=='fill_n' else '[9,9,9]')+');')
    add('transform','fn square(i32 x) i32{return x*x;}\nfn plus(i32 a,i32 b) i32{return a+b;}\nfn transform(const i32[*] a,fn(i32) i32 op) i32[*]{i32[*] r;for(i32 x:a){r.append(op(x));}return r;}\nfn transform(const i32[*] a,const i32[*] b,fn(i32,i32) i32 op) i32[*]{i32[*] r;for(i32 i=0;i<a.len;i+=1){r.append(op(a[i],b[i]));}return r;}','i32[*] a=[1,2,3];assert(transform(a,square)==[1,4,9]);assert(transform(a,a,plus)==[2,4,6]);')
    for name in ['generate','generate_n']:
        code='i32 next_value;\nfn next() i32{next_value+=1;return next_value;}\n'
        if name=='generate':code+='fn generate(i32[*] a,fn() i32 gen){for(i32 i=0;i<a.len;i+=1){a[i]=gen();}}';test='i32[*] a=[0,0,0];generate(a,next);assert(a==[1,2,3]);'
        else:code+='fn generate_n(i32 n,fn() i32 gen) i32[*]{i32[*] a;for(i32 i=0;i<n;i+=1){a.append(gen());}return a;}';test='assert(generate_n(3,next)==[1,2,3]);'
        add(name,code,test)
    for name in ['remove','remove_if','remove_copy','remove_copy_if']:
        predicate=name.endswith('_if');copied='_copy' in name;condition='pred(a[i])' if predicate else 'a[i]==value';params=('const ' if copied else '')+'i32[*] a,'+('fn(i32) bool pred' if predicate else 'i32 value')
        if copied:body=f'i32[*] r;for(i32 i=0;i<a.len;i+=1){{if(!({condition})){{r.append(a[i]);}}}}return r;';ret='i32[*]'
        else:body=f'i32 end;for(i32 i=0;i<a.len;i+=1){{if(!({condition})){{a[end]=a[i];end+=1;}}}}return end;';ret='i32'
        code=(PRED if predicate else '')+f'fn {name}({params}) {ret} {{{body}}}'
        arg='positive' if predicate else '2';a='[-1,2,0,3]' if predicate else '[1,2,3,2]';expected='[-1,0]' if predicate else '[1,3]'
        test=f'i32[*] a={a};'+(f'assert({name}(a,{arg})=={expected});' if copied else f'i32 end={name}(a,{arg});assert(end==2);assert(a[0]=='+('-1' if predicate else '1')+' && a[1]=='+('0' if predicate else '3')+');')
        add(name,code,test,note='Removal returns logical new end; trailing elements retained.' if not copied else '')
    for name in ['replace','replace_if','replace_copy','replace_copy_if']:
        pred=name.endswith('_if');copied='_copy' in name;condition='pred(a[i])' if pred else 'a[i]==old_value';params=('const ' if copied else '')+'i32[*] a,'+('fn(i32) bool pred,' if pred else 'i32 old_value,')+'i32 new_value'
        body='i32[*] r;' if copied else '';body+=f'for(i32 i=0;i<a.len;i+=1){{'+(f'r.append(({condition})?new_value:a[i]);' if copied else f'if({condition}){{a[i]=new_value;}}')+'}';body+='return r;' if copied else ''
        add(name,(PRED if pred else '')+f'fn {name}({params}) '+('i32[*] ' if copied else '')+'{'+body+'}',f'i32[*] a=[-1,2,0];'+('assert(' if copied else '')+f'{name}(a,'+('positive' if pred else '2')+',9)'+('==[-1,9,0]);' if copied else ';assert(a==[-1,9,0]);'))
    add('swap','fn swap(i32 a,i32 b) (i32,i32){return b,a;}','i32 a=1;i32 b=2;a,b=swap(a,b);assert(a==2 && b==1);',note='Scalar parameters are values: replacement pair is explicitly returned.')
    add('iter_swap','fn iter_swap(i32[*] a,i32 i,i32[*] b,i32 j){i32 x=a[i];a[i]=b[j];b[j]=x;}','i32[*] a=[1,2,3];iter_swap(a,0,a,2);assert(a==[3,2,1]);')
    add('swap_ranges','fn swap_ranges(i32[*] a,i32[*] b){assert(a.len==b.len);for(i32 i=0;i<a.len;i+=1){i32 x=a[i];a[i]=b[i];b[i]=x;}}','i32[*] a=[1,2];i32[*] b=[3,4];swap_ranges(a,b);assert(a==[3,4] && b==[1,2]);')
    add('reverse','fn reverse(i32[*] a){i32 i;i32 j=a.len-1;while(i<j){a[i],a[j]=a[j],a[i];i+=1;j-=1;}}','i32[*] a=[1,2,3,4];reverse(a);assert(a==[4,3,2,1]);i32[*] empty;reverse(empty);')
    add('reverse_copy','fn reverse_copy(const i32[*] a) i32[*]{i32[*] r;for(i32 i=a.len-1;i>=0;i-=1){r.append(a[i]);}return r;}','i32[*] a=[1,2,3];assert(reverse_copy(a)==[3,2,1]);')
    add('rotate','fn reverse_range(i32[*] a,i32 first,i32 last){last-=1;while(first<last){a[first],a[last]=a[last],a[first];first+=1;last-=1;}}\nfn rotate(i32[*] a,i32 middle) i32{assert(middle>=0 && middle<=a.len);reverse_range(a,0,middle);reverse_range(a,middle,a.len);reverse_range(a,0,a.len);return a.len-middle;}','i32[*] a=[1,2,3,4,5];assert(rotate(a,2)==3);assert(a==[3,4,5,1,2]);')
    add('rotate_copy','fn rotate_copy(const i32[*] a,i32 middle) i32[*]{i32[*] r;for(i32 i=middle;i<a.len;i+=1){r.append(a[i]);}for(i32 j=0;j<middle;j+=1){r.append(a[j]);}return r;}','i32[*] a=[1,2,3,4];assert(rotate_copy(a,2)==[3,4,1,2]);')
    for name in ['unique','unique_copy']:
        if name=='unique':code='fn unique(i32[*] a) i32{if(a.len==0){return 0;}i32 end=1;for(i32 i=1;i<a.len;i+=1){if(a[i]!=a[end-1]){a[end]=a[i];end+=1;}}return end;}';test='i32[*] a=[1,1,2,2,1];assert(unique(a)==3);assert(a[0]==1 && a[1]==2 && a[2]==1);'
        else:code='fn unique_copy(const i32[*] a) i32[*]{i32[*] r;for(i32 x:a){if(r.len==0 || r[-1]!=x){r.append(x);}}return r;}';test='i32[*] a=[1,1,2,2,1];assert(unique_copy(a)==[1,2,1]);'
        add(name,code,test)
    add('shuffle',SORT+'fn shuffle(i32[*] a){for(i32 i=a.len-1;i>0;i-=1){i32 j=i32(int(rand(f64(i+1))));if(i!=j){a[i],a[j]=a[j],a[i];}}}','srand(u64(42));i32[*] a=[1,2,3,4,5,6,7,8];shuffle(a);insertion(a);assert(a==[1,2,3,4,5,6,7,8]);',note='Fisher-Yates with explicit seedable Y1 generator.')
    add('sample','fn sample(const i32[*] a,i32 n) i32[*]{assert(n>=0);i32[*] r;i32 remaining=n;for(i32 i=0;i<a.len && remaining>0;i+=1){if(rand(f64(a.len-i))<f64(remaining)){r.append(a[i]);remaining-=1;}}return r;}','srand(u64(7));i32[*] a=[1,2,3,4,5];i32[*] r=sample(a,3);assert(r.len==3 && r[0]<r[1] && r[1]<r[2]);')
    add('is_partitioned',PRED+'fn is_partitioned(const i32[*] a,fn(i32) bool pred) bool{bool second=false;for(i32 x:a){if(!pred(x)){second=true;}else if(second){return false;}}return true;}','i32[*] a=[1,2,-1,0];i32[*] b=[1,-1,2];assert(is_partitioned(a,positive));assert(!is_partitioned(b,positive));')
    add('partition',PRED+'fn partition(i32[*] a,fn(i32) bool pred) i32{i32 end;for(i32 i=0;i<a.len;i+=1){if(pred(a[i])){if(i!=end){a[i],a[end]=a[end],a[i];}end+=1;}}return end;}','i32[*] a=[-1,2,0,3];i32 end=partition(a,positive);assert(end==2);for(i32 i=0;i<a.len;i+=1){assert((i<end)==positive(a[i]));}')
    add('partition_copy',PRED+'fn partition_copy(const i32[*] a,fn(i32) bool pred) (i32[*],i32[*]){i32[*] yes;i32[*] no;for(i32 x:a){if(pred(x)){yes.append(x);}else{no.append(x);}}return yes,no;}','i32[*] a=[-1,2,0,3];i32[*] yes;i32[*] no;yes,no=partition_copy(a,positive);assert(yes==[2,3] && no==[-1,0]);')
    add('stable_partition',PRED+'fn stable_partition(i32[*] a,fn(i32) bool pred) i32{i32[*] yes;i32[*] no;for(i32 x:a){if(pred(x)){yes.append(x);}else{no.append(x);}}i32 middle=yes.len;for(i32 y:no){yes.append(y);}a=yes;return middle;}','i32[*] a=[-1,2,0,3];assert(stable_partition(a,positive)==2);assert(a==[2,3,-1,0]);')
    add('partition_point',PRED+'fn partition_point(const i32[*] a,fn(i32) bool pred) i32{i32 lo;i32 hi=a.len;while(lo<hi){i32 mid=lo+(hi-lo)/2;if(pred(a[mid])){lo=mid+1;}else{hi=mid;}}return lo;}','i32[*] a=[1,2,3,0,-1];assert(partition_point(a,positive)==3);')
    add('is_sorted','fn is_sorted(const i32[*] a) bool{for(i32 i=1;i<a.len;i+=1){if(a[i]<a[i-1]){return false;}}return true;}','i32[*] a=[1,1,2];i32[*] b=[1,0];assert(is_sorted(a));assert(!is_sorted(b));')
    add('is_sorted_until','fn is_sorted_until(const i32[*] a) i32{for(i32 i=1;i<a.len;i+=1){if(a[i]<a[i-1]){return i;}}return a.len;}','i32[*] a=[1,2,4,3];assert(is_sorted_until(a)==3);')
    quick='''fn quick(i32[*] a,i32 lo,i32 hi){if(lo>=hi){return;}i32 pivot=a[lo+(hi-lo)/2];i32 i=lo;i32 j=hi;while(i<=j){while(a[i]<pivot){i+=1;}while(a[j]>pivot){j-=1;}if(i<=j){if(i!=j){a[i],a[j]=a[j],a[i];}i+=1;j-=1;}}if(lo<j){quick(a,lo,j);}if(i<hi){quick(a,i,hi);}}\n'''
    add('sort',quick+'fn sort(i32[*] a){if(a.len>1){quick(a,0,a.len-1);}}','i32[*] a=[4,-1,3,3,0,9];sort(a);assert(a==[-1,0,3,3,4,9]);i32[*] empty;sort(empty);')
    merge_sort='''fn mergesort(i32[*] a,i32 lo,i32 hi){if(hi-lo<=1){return;}i32 mid=lo+(hi-lo)/2;mergesort(a,lo,mid);mergesort(a,mid,hi);i32[*] tmp;i32 i=lo;i32 j=mid;while(i<mid || j<hi){if(j==hi || (i<mid && a[i]<=a[j])){tmp.append(a[i]);i+=1;}else{tmp.append(a[j]);j+=1;}}for(i32 k=0;k<tmp.len;k+=1){a[lo+k]=tmp[k];}}\n'''
    add('stable_sort',merge_sort+'fn stable_sort(i32[*] a){mergesort(a,0,a.len);}','i32[*] a=[4,1,3,1,2];stable_sort(a);assert(a==[1,1,2,3,4]);',note='Stable merge chooses left element on equality.')
    add('partial_sort','fn partial_sort(i32[*] a,i32 middle){assert(middle>=0 && middle<=a.len);for(i32 i=0;i<middle;i+=1){i32 best=i;for(i32 j=i+1;j<a.len;j+=1){if(a[j]<a[best]){best=j;}}if(best!=i){a[i],a[best]=a[best],a[i];}}}','i32[*] a=[5,2,4,1,3];partial_sort(a,3);assert(a[0]==1 && a[1]==2 && a[2]==3);')
    add('partial_sort_copy',SORT+'fn partial_sort_copy(const i32[*] a,i32 count) i32[*]{i32[*] tmp=a;insertion(tmp);i32[*] result;for(i32 i=0;i<count && i<tmp.len;i+=1){result.append(tmp[i]);}return result;}','i32[*] a=[5,2,4,1,3];assert(partial_sort_copy(a,3)==[1,2,3]);')
    add('nth_element','fn nth_element(i32[*] a,i32 nth){assert(nth>=0 && nth<a.len);i32 lo;i32 hi=a.len-1;while(lo<hi){i32 pivot=a[hi];i32 i=lo;for(i32 j=lo;j<hi;j+=1){if(a[j]<pivot){if(i!=j){a[i],a[j]=a[j],a[i];}i+=1;}}if(i!=hi){a[i],a[hi]=a[hi],a[i];}if(i==nth){return;}if(i<nth){lo=i+1;}else{hi=i-1;}}}','i32[*] a=[7,2,5,1,9,3];nth_element(a,3);assert(a[3]==5);for(i32 i=0;i<3;i+=1){assert(a[i]<=a[3]);}for(i32 j=4;j<a.len;j+=1){assert(a[j]>=a[3]);}')
    lower='fn lower_bound(const i32[*] a,i32 value) i32{i32 lo;i32 hi=a.len;while(lo<hi){i32 mid=lo+(hi-lo)/2;if(a[mid]<value){lo=mid+1;}else{hi=mid;}}return lo;}\n'
    upper='fn upper_bound(const i32[*] a,i32 value) i32{i32 lo;i32 hi=a.len;while(lo<hi){i32 mid=lo+(hi-lo)/2;if(a[mid]<=value){lo=mid+1;}else{hi=mid;}}return lo;}\n'
    add('lower_bound',lower,'i32[*] a=[1,2,2,4];assert(lower_bound(a,2)==1);assert(lower_bound(a,9)==4);')
    add('upper_bound',upper,'i32[*] a=[1,2,2,4];assert(upper_bound(a,2)==3);')
    add('binary_search',lower+'fn binary_search(const i32[*] a,i32 value) bool{i32 i=lower_bound(a,value);return i<a.len && a[i]==value;}','i32[*] a=[1,2,4,8];assert(binary_search(a,4));assert(!binary_search(a,3));')
    add('equal_range',lower+upper+'fn equal_range(const i32[*] a,i32 value) (i32,i32){return lower_bound(a,value),upper_bound(a,value);}','i32[*] a=[1,2,2,4];i32 first;i32 last;first,last=equal_range(a,2);assert(first==1 && last==3);')
    merge='fn merge(const i32[*] a,const i32[*] b) i32[*]{i32[*] r;i32 i;i32 j;while(i<a.len || j<b.len){if(j==b.len || (i<a.len && a[i]<=b[j])){r.append(a[i]);i+=1;}else{r.append(b[j]);j+=1;}}return r;}\n'
    add('merge',merge,'i32[*] a=[1,3,3];i32[*] b=[2,3,4];assert(merge(a,b)==[1,2,3,3,3,4]);')
    add('inplace_merge',merge+'fn inplace_merge(i32[*] a,i32 middle){i32[*] left;i32[*] right;for(i32 i=0;i<middle;i+=1){left.append(a[i]);}for(i32 j=middle;j<a.len;j+=1){right.append(a[j]);}a=merge(left,right);}','i32[*] a=[1,3,5,2,4,6];inplace_merge(a,3);assert(a==[1,2,3,4,5,6]);')
    add('includes','fn includes(const i32[*] a,const i32[*] b) bool{i32 i;i32 j;while(j<b.len){if(i==a.len || b[j]<a[i]){return false;}if(a[i]==b[j]){j+=1;}i+=1;}return true;}','i32[*] a=[1,2,2,3];i32[*] b=[2,2];i32[*] c=[2,2,2];assert(includes(a,b));assert(!includes(a,c));')
    for name in ['set_union','set_intersection','set_difference','set_symmetric_difference']:
        onleft='r.append(a[i]);' if name!='set_intersection' else ''
        onright='r.append(b[j]);' if name in ['set_union','set_symmetric_difference'] else ''
        onequal='r.append(a[i]);' if name in ['set_union','set_intersection'] else ''
        code=f'fn {name}(const i32[*] a,const i32[*] b) i32[*]{{i32[*] r;i32 i;i32 j;while(i<a.len || j<b.len){{if(j==b.len || (i<a.len && a[i]<b[j])){{{onleft}i+=1;}}else if(i==a.len || b[j]<a[i]){{{onright}j+=1;}}else{{{onequal}i+=1;j+=1;}}}}return r;}}'
        expected={'set_union':'[1,2,2,3,4]','set_intersection':'[2]','set_difference':'[1,2,4]','set_symmetric_difference':'[1,2,3,4]'}[name]
        add(name,code,f'i32[*] a=[1,2,2,4];i32[*] b=[2,3];assert({name}(a,b)=={expected});')
    sift='''fn sift(i32[*] a,i32 root,i32 count){while(root*2+1<count){i32 child=root*2+1;if(child+1<count && a[child]<a[child+1]){child+=1;}if(a[root]>=a[child]){return;}a[root],a[child]=a[child],a[root];root=child;}}\n'''
    make=sift+'fn make_heap(i32[*] a){for(i32 i=a.len/2-1;i>=0;i-=1){sift(a,i,a.len);}}\n'
    valid='fn is_heap_until(const i32[*] a) i32{for(i32 i=1;i<a.len;i+=1){if(a[(i-1)/2]<a[i]){return i;}}return a.len;}\n'
    add('is_heap_until',valid,'i32[*] a=[9,7,8,1,10];assert(is_heap_until(a)==4);')
    add('is_heap',valid+'fn is_heap(const i32[*] a) bool{return is_heap_until(a)==a.len;}','i32[*] a=[9,7,8,1];assert(is_heap(a));a[3]=10;assert(!is_heap(a));')
    add('make_heap',make+valid,'i32[*] a=[1,7,3,9,2];make_heap(a);assert(a[0]==9);assert(is_heap_until(a)==a.len);')
    add('push_heap','fn push_heap(i32[*] a){i32 i=a.len-1;while(i>0){i32 parent=(i-1)/2;if(a[parent]>=a[i]){return;}a[parent],a[i]=a[i],a[parent];i=parent;}}'+valid,'i32[*] a=[9,7,8];a.append(10);push_heap(a);assert(a[0]==10);assert(is_heap_until(a)==a.len);')
    add('pop_heap',sift+'fn pop_heap(i32[*] a){if(a.len>1){a[0],a[-1]=a[-1],a[0];sift(a,0,a.len-1);}}','i32[*] a=[9,7,8,1];pop_heap(a);assert(a[-1]==9);assert(a[0]==8);')
    add('sort_heap',make+'fn sort_heap(i32[*] a){for(i32 end=a.len-1;end>0;end-=1){a[0],a[end]=a[end],a[0];sift(a,0,end);}}','i32[*] a=[1,7,3,9,2];make_heap(a);sort_heap(a);assert(a==[1,2,3,7,9]);')
    add('min','fn min(i32 a,i32 b) i32{return b<a?b:a;}','assert(min(3,-2)==-2);')
    add('max','fn max(i32 a,i32 b) i32{return a<b?b:a;}','assert(max(3,-2)==3);')
    add('minmax','fn minmax(i32 a,i32 b) (i32,i32){if(b<a){return b,a;}return a,b;}','i32 lo;i32 hi;lo,hi=minmax(7,2);assert(lo==2 && hi==7);')
    for name,op in [('min_element','<'),('max_element','>')]:
        add(name,f'fn {name}(const i32[*] a) i32{{if(a.len==0){{return 0;}}i32 best;for(i32 i=1;i<a.len;i+=1){{if(a[i]{op}a[best]){{best=i;}}}}return best;}}',f'i32[*] a=[3,1,9,1,9];assert({name}(a)=='+('1' if name=='min_element' else '2')+');')
    add('minmax_element','fn minmax_element(const i32[*] a) (i32,i32){if(a.len==0){return 0,0;}i32 lo;i32 hi;for(i32 i=1;i<a.len;i+=1){if(a[i]<a[lo]){lo=i;}if(a[i]>=a[hi]){hi=i;}}return lo,hi;}','i32[*] a=[3,1,9,1,9];i32 lo;i32 hi;lo,hi=minmax_element(a);assert(lo==1 && hi==4);')
    add('clamp','fn clamp(i32 value,i32 lo,i32 hi) i32{assert(lo<=hi);return value<lo?lo:(hi<value?hi:value);}','assert(clamp(-1,0,9)==0);assert(clamp(3,0,9)==3);assert(clamp(12,0,9)==9);')
    add('lexicographical_compare','fn lexicographical_compare(const i32[*] a,const i32[*] b) bool{i32 i;while(i<a.len && i<b.len){if(a[i]<b[i]){return true;}if(b[i]<a[i]){return false;}i+=1;}return a.len<b.len;}','i32[*] a=[1,2];i32[*] b=[1,2,0];assert(lexicographical_compare(a,b));assert(!lexicographical_compare(b,a));')
    add('is_permutation','fn is_permutation(const i32[*] a,const i32[*] b) bool{if(a.len!=b.len){return false;}for(i32 x:a){i32 ca;i32 cb;for(i32 y:a){if(x==y){ca+=1;}}for(i32 z:b){if(x==z){cb+=1;}}if(ca!=cb){return false;}}return true;}','i32[*] a=[1,2,2];i32[*] b=[2,1,2];i32[*] c=[1,1,2];assert(is_permutation(a,b));assert(!is_permutation(a,c));')
    for name,op in [('next_permutation','<'),('prev_permutation','>')]:
        rev='fn reverse_tail(i32[*] a,i32 i){i32 j=a.len-1;while(i<j){a[i],a[j]=a[j],a[i];i+=1;j-=1;}}\n'
        add(name,rev+f'fn {name}(i32[*] a) bool{{if(a.len<2){{return false;}}i32 i=a.len-2;while(i>=0 && !(a[i]{op}a[i+1])){{i-=1;}}if(i<0){{reverse_tail(a,0);return false;}}i32 j=a.len-1;while(!(a[i]{op}a[j])){{j-=1;}}a[i],a[j]=a[j],a[i];reverse_tail(a,i+1);return true;}}',f'i32[*] a='+('[1,2,3]' if name=='next_permutation' else '[3,2,1]')+f';assert({name}(a));assert(a=='+('[1,3,2]' if name=='next_permutation' else '[3,1,2]')+');')

def numeric():
    add('iota','fn iota(i32[*] a,i32 value){for(i32 i=0;i<a.len;i+=1){a[i]=value;value+=1;}}','i32[*] a=[0,0,0];iota(a,4);assert(a==[4,5,6]);')
    for name in ['accumulate','reduce']:
        add(name,f'fn {name}(const i32[*] a,i32 initial) i32{{for(i32 x:a){{initial+=x;}}return initial;}}',f'i32[*] a=[1,2,3];assert({name}(a,10)==16);',note='Sequential specialization; parallel execution policies are outside Y1.')
    add('inner_product','fn inner_product(const i32[*] a,const i32[*] b,i32 initial) i32{assert(a.len==b.len);for(i32 i=0;i<a.len;i+=1){initial+=a[i]*b[i];}return initial;}','i32[*] a=[1,2,3];i32[*] b=[4,5,6];assert(inner_product(a,b,0)==32);')
    add('adjacent_difference','fn adjacent_difference(const i32[*] a) i32[*]{i32[*] r;if(a.len==0){return r;}r.append(a[0]);for(i32 i=1;i<a.len;i+=1){r.append(a[i]-a[i-1]);}return r;}','i32[*] a=[1,3,6,10];assert(adjacent_difference(a)==[1,2,3,4]);')
    for name in ['partial_sum','inclusive_scan','exclusive_scan','transform_inclusive_scan','transform_exclusive_scan']:
        transform=name.startswith('transform_');exclusive='exclusive' in name;params='const i32[*] a'+(',i32 initial' if exclusive else '')+(',fn(i32) i32 op' if transform else '')
        body='i32[*] r;i32 total'+('=initial' if exclusive else '')+';for(i32 x:a){'+('r.append(total);' if exclusive else '')+'total+='+('op(x)' if transform else 'x')+';'+('' if exclusive else 'r.append(total);')+'}return r;'
        code=('fn square(i32 x) i32{return x*x;}\n' if transform else '')+f'fn {name}({params}) i32[*]{{{body}}}'
        call='a'+(',0' if exclusive else '')+(',square' if transform else '')
        expected='[0,1,5]' if transform and exclusive else '[1,5,14]' if transform else '[0,1,3]' if exclusive else '[1,3,6]'
        add(name,code,f'i32[*] a=[1,2,3];assert({name}({call})=={expected});')
    add('transform_reduce','fn square(i32 x) i32{return x*x;}\nfn transform_reduce(const i32[*] a,i32 initial,fn(i32) i32 op) i32{for(i32 x:a){initial+=op(x);}return initial;}\nfn transform_reduce(const i32[*] a,const i32[*] b,i32 initial) i32{assert(a.len==b.len);for(i32 i=0;i<a.len;i+=1){initial+=a[i]*b[i];}return initial;}','i32[*] a=[1,2,3];assert(transform_reduce(a,0,square)==14);assert(transform_reduce(a,a,0)==14);')
    gcd='fn gcd(i32 a,i32 b) i32{a=abs(a);b=abs(b);while(b!=0){i32 r=a%b;a=b;b=r;}return a;}\n'
    add('gcd',gcd,'assert(gcd(48,18)==6);assert(gcd(-48,18)==6);assert(gcd(0,0)==0);')
    add('lcm',gcd+'fn lcm(i32 a,i32 b) i32{if(a==0 || b==0){return 0;}return abs((a/gcd(a,b))*b);}','assert(lcm(12,18)==36);assert(lcm(0,9)==0);')

if __name__=='__main__':
    standard();numeric()
    from classic_algorithms import generate
    generate(add,VECTOR,SORT)
    (ROOT/'manifest.json').write_text(json.dumps(manifest,indent=2),encoding='utf-8')
    print(f'{len(manifest)} independent algorithm examples generated')
