"""Materialize reviewable Y0/Y1 corner-case programs from the language contract."""
from pathlib import Path
import argparse
import json
import textwrap

ROOT = Path(__file__).resolve().parents[1]
TARGET = ROOT / 'tests/corners'


def catalog():
    cases = {}

    def add(group, name, body, phase='run', level=None, finish=True, bom=False, **metadata):
        metadata = {'phase': phase, **metadata}
        if level == 'y0':
            metadata['levels'] = ['y0']
        suffix = '.y1' if level == 'y1' else '.y0'
        source = '// coding: utf-8\n// test: '+json.dumps(metadata, ensure_ascii=False)+'\n'
        source += textwrap.dedent(body).strip('\n')+'\n'
        if phase == 'run' and finish:
            source += 'out("ok\\n");\n'
        data = source.encode('utf-8')
        if bom:
            data = b'\xef\xbb\xbf'+data
        path = f'{group}/{name}{suffix}'
        assert path not in cases, path
        cases[path] = data

    def q(value):
        return json.dumps(value, ensure_ascii=False).replace('\\u0000', '\\0')

    add('numbers', 'separators', '''
        assert(1_000_000==1000000); assert(0b1010_0110==166);
        assert(0xAB_CD==43981); assert(0Xab_cd==43981);
        assert(1_234.567_890==1234.567890); assert(1.0e1_0==10000000000.0);
        assert(1_000.0f32==1000.0f32); assert(0755==755);
        i32 _123=7; assert(_123==7);
    ''')
    for token in ('1__0', '1_', '0x_FF', '0b_10', '1_.0', '1._0', '1e_2', '1e+_2', '1_f32'):
        add('numbers', 'bad_separator_'+str(len(cases)), token+';', phase='compile')
    add('numbers', 'hex_e_not_exponent', 'assert(0x1e+2==32); assert(0x1f32==7986); assert(0x1_f32==7986);')
    add('numbers', 'leading_dot', 'f64 value=.5;', phase='compile')
    for signed in (True, False):
        for width in (8, 16, 32, 64, 128, 256):
            typ = ('i' if signed else 'u')+str(width)
            maximum = (1 << (width-1 if signed else width))-1
            alternate = 'i64' if typ == 'i32' else 'i32'
            add('integer_suffix', typ, f'''
                fn tag({alternate} n) i32 {{return 0;}}
                fn tag({typ} n) i32 {{return 1;}}
                assert(tag(1{typ})==1);
                {typ} value={maximum}{typ};
                assert(value==0x{maximum:x}{typ});
                assert(value%{typ}(10)=={typ}({maximum%10}));
                assert(0b1{typ}=={typ}(1));
            ''')
            add('integer_suffix', typ+'_overflow', f'{typ} value={maximum+1}{typ};', phase='compile')
    for name, token in {'signed_bits':'0xFFi8', 'negative_min':'-128i8', 'unknown':'1i7',
                        'too_wide':'1u512', 'uppercase':'1U32', 'underscore':'1_u32',
                        'junk':'1u32tail', 'float_suffix':'1.0i32'}.items():
        add('integer_suffix', name, token+';', phase='compile')
    add('integer_suffix', 'signed_min_conversion', 'i8 value=i8(-128); assert(value==i8(-127)-i8(1));')
    add('integer_suffix', 'unsigned_negative', 'u32 n=1u32; out("before\\n"); u32 result=-n;', phase='runtime')
    add('hex_float', 'values', '''
        assert(0x1.8p+1==3.0); assert(0X1P0f32==1.0f32);
        assert(0x0.8p0==0.5); assert(0x1.p0==1.0);
        assert(0x1.AB_CDp+1_0==0x1.ABCDp10);
        assert(0x1p1_0==1024.0); assert(0x1p-1==0.5);
    ''')
    add('hex_float', 'boundaries', '''
        f32 normal=0x1p-126f32; f32 tiny=0x1p-149f32;
        assert(normal>0.0f32 && tiny>0.0f32 && tiny<normal);
        assert(0x1p-150f32==0.0f32);
        f64 least=0x1p-1074; assert(least>0.0 && least/2.0==0.0);
        assert(0x1.fffffffffffffp1023>1.0e308);
    ''')
    add('hex_float', 'ties_even', '''
        assert(0x1.000001p0f32==1.0f32);
        assert(0x1.000003p0f32==0x1.000004p0f32);
    ''')
    add('hex_float', 'decimal_direct_rounding', 'assert(1.0000000596046448f32==f32(1.0+1.0/8388608.0));')
    for index, token in enumerate(('0x1.8', '0x1p', '0x1p+', '0x1_p0', '0x1p_2',
                                   '0x.8p0', '0x1p0u32', '0x1p1024', '0x1p128f32')):
        add('hex_float', f'invalid_{index:02}', token+';', phase='compile')
    for name, tag, content in (
        ('empty','',''), ('path','',r'C:\DevHome\tools\qbe.exe'),
        ('escapes','TAG',r'\n\r\t\q\u{not-an-escape}'),
        ('tokens','TOKEN',r'// # /* */ $0 $1 $# +== 0x1p0'),
        ('nested','OUTER','R"(inner)" and ordinary "quotes"'),
        ('tag16','ABCDEFGHIJKLMNOP','value'), ('digit_tag','123','value'),
        ('unicode','TEXT','中😀“你好”'),
    ):
        add('raw', name, 'str text=R"'+tag+'('+content+')'+tag+'"; assert(text=='+q(content)+');', args=['ignored'])
    add('raw', 'backslash_before_closer', r'str text=R"(a\)"; assert(text=="a\\");')
    add('raw', 'newline_normalization', 'str text=R"TAG(first\r\n  second\rthird\n)TAG"; assert(text=="first\\n  second\\nthird\\n");')
    add('raw', 'leading_trailing_indent', 'str text=R"(\n  first\n    second\n)"; assert(text=="\\n  first\\n    second\\n");')
    add('raw', 'typographic', 'str text=R“TAG(他说：“你好”；\\q)TAG”; assert(text=="他说：“你好”；\\\\q");', level='y1')
    add('raw', 'fullwidth', 'str text=R＂T(【1，2】；\\n)T＂; assert(text=="【1，2】；\\\\n");', level='y1')
    add('raw', 'prefix_identifier', 'i32 R=7; assert(R==7); str text=R"(ok)"; assert(text=="ok");')
    add('raw', 'explicit_concat', 'str text=R"(first)"+"second"; assert(text=="firstsecond");')
    add('raw', 'nul_scalar', 'str text=R"('+chr(0)+')"; assert(length(text)==1 && ord(text)==u32(0));')
    add('raw', 'bom', 'str text=R"(中😀)"; assert(length(text)==2);', bom=True)
    for name, body in {
        'unclosed':'str text=R"TAG(unclosed;',
        'mismatched_tag':'str text=R"TAG(body)tag";',
        'long_tag':'str text=R"ABCDEFGHIJKLMNOPQ(body)ABCDEFGHIJKLMNOPQ";',
        'invalid_tag':'str text=R"BAD-TAG(body)BAD-TAG";',
        'spaced_prefix':'str text=R "(body)";',
        'missing_paren':'str text=R"TAGbody)TAG";',
        'adjacent':'str text=R"(first)""second";',
        'mixed_quote':'str text=R“TAG(body)TAG";',
        'ordinary_escape':r'str text="\q";',
    }.items():
        add('raw', name, body, phase='compile')

    add('views', 'fixed_dynamic_forward', '''
        fn sum(const i32[] a) i32 {i32 total;for(i32 x:a){total+=x;}return total;}
        fn forward(const i32[] a) i32 {return sum(a);}
        i32[3] fixed=[1,2,3]; i32[*] vary=[4,5];
        assert(forward(fixed)==6 && forward(vary)==9);
    ''')
    add('views', 'writable', 'fn set(i32[] a){a[0]=9;} i32[*] a=[1];set(a);assert(a[0]==9);')
    add('views', 'current_length', '''
        fn inspect(const i32[] view,i32[*] owner){
            assert(view.len==2);owner.pop();assert(view.len==1 && view[-1]==1);
            owner.append(7);assert(view.len==2 && view[-1]==7);
        }
        i32[*] a=[1,2];inspect(a,a);
    ''')
    add('views', 'overload_exact', '''
        fn which(const i32[] a)i32{return 0;}
        fn which(const i32[*] a)i32{return 1;}
        fn which(const i32[2] a)i32{return 2;}
        i32[*] a=[1,2];i32[2] b=[1,2];i32[3] c=[1,2,3];
        assert(which(a)==1 && which(b)==2 && which(c)==0);
    ''')
    add('views', 'literal', 'fn size(const i32[] a)i32{return a.len;} assert(size([1,2,3])==3 && size([])==0);')
    add('views', 'literal_writable', 'fn set(i32[] a){a[0]=9;assert(a[0]==9);} set([1,2]);')
    add('views', 'literal_rectangular', 'fn size(const i32[,] a)i32{return i32(a.len);} assert(size([[1,2],[3,4]])==4);')
    add('views', 'nested_inner_resize', 'fn grow(i32[][*] rows){rows[0].append(3);} i32[*][*] a=[[1],[2]];grow(a);assert(a[0]==[1,3]);')
    add('views', 'copy_dynamic_return', '''
        fn snapshot(const i32[] a)i32[*]{i32[*] copy=a;copy[0]=9;return copy;}
        i32[*] a=[1,2];i32[*] b=snapshot(a);assert(a==[1,2] && b==[9,2]);
    ''')
    add('views', 'copy_fixed', 'fn snapshot(const i32[] a)i32[2]{i32[2] copy=a;return copy;} i32[*] a=[1,2];assert(snapshot(a)==[1,2]);')
    add('views', 'default_argument', 'i32[*] data=[7];fn first(const i32[] a=data)i32{return a[0];} assert(first()==7);')
    for name, body in {
        'no_append':'fn f(i32[] a){a.append(1);}',
        'no_restore_resize':'fn grow(i32[*] a){} fn f(i32[] a){grow(a);}',
        'no_dynamic_to_fixed':'fn f(i32[2] a){} i32[*] a=[1,2];f(a);',
        'no_const_write':'fn f(i32[] a){} const i32[1] a=[1];f(a);',
        'no_inner_view':'fn f(i32[*][] a){}',
        'no_stored_view':'i32[] a;',
        'no_element_covariance':'fn f(i64[] a){} i32[*] a=[1];f(a);',
        'no_ragged_rectangle':'fn f(i32[,] a){} i32[*][*] a=[[1],[2]];f(a);',
        'ragged_literal':'fn f(i32[,] a){} f([[1,2],[3]]);',
        'empty_rectangle':'fn f(i32[,] a){} f([]);',
    }.items():
        add('views', name, body, phase='compile')
    add('views', 'resize_bounds', 'fn f(i32[] a,i32[*] owner){owner.pop();out("before\\n");a[0]=9;} i32[*] a=[1];f(a,a);', phase='runtime')
    add('views', 'copy_shape_error', 'fn f(const i32[] a){out("before\\n");i32[3] b=a;} i32[2] a=[1,2];f(a);', phase='runtime')
    add('views', 'invalidated_element', '''
        struct Item{i32 value;};
        fn f(Item item,Item[*] owner){owner.pop();owner.append(Item{value:2});out("before\\n");item.value=9;}
        Item[*] a=[Item{value:1}];f(a[0],a);
    ''', phase='runtime')

    add('functions', 'readonly_type', 'fn read(const i32[] a)i32{return a[0];} fn(const i32[]) i32 f=read;const i32[1] a=[1];assert(f(a)==1);')
    add('functions', 'readonly_weaken', 'fn read(const i32[] a)i32{return a[0];} fn(i32[]) i32 f=read;i32[1] a=[1];assert(f(a)==1);')
    add('functions', 'literal_indirect', 'fn size(const i32[] a)i32{return a.len;} fn(const i32[]) i32 f=size;assert(f([1,2])==2 && f([])==0);')
    add('functions', 'explicit_copy', 'fn set(i32[] a){a[0]=9;}fn(i32[]) f=set;const i32[1] a=[1];f(*a);assert(a[0]==1);')
    for name, body in {
        'indirect_const_violation':'fn set(i32[] a){a[0]=9;} fn(i32[]) f=set;const i32[1] a=[1];f(a);',
        'mutable_into_readonly':'fn set(i32[] a){} fn(const i32[]) f=set;',
        'weakened_call_uses_type':'fn read(const i32[] a)i32{return a[0];}fn(i32[]) i32 f=read;const i32[1] a=[1];f(a);',
        'outer_const_duplicate':'fn f(i32[] a){} fn f(const i32[] a){}',
        'signature_shape':'fn f(i32[*] a){} fn(i32[]) g=f;',
    }.items():
        add('functions', name, body, phase='compile')
    add('conditional', 'class_nil', 'class Node{};Node a=new();Node b=true?a:nil;Node c=false?nil:a;assert(b!=nil && c!=nil);')
    add('conditional', 'function_nil', 'fn answer()i32{return 42;}fn() i32 f=true?answer:nil;fn() i32 g=false?nil:answer;assert(f()==42 && g()==42);')
    add('conditional', 'nil_nil', 'class Node{};Node a=true?nil:nil;', phase='compile')
    add('conditional', 'short_circuit', 'i32[*] a;bool result=false && a[0]==1;assert(!result);i32 x=true?1:a[0];assert(x==1);')
    add('methods', 'class_capture_identity', '''
        class Counter{i32 value;fn get()i32{return value;}};
        Counter a=new(value:1);Counter b=new(value:1);Counter alias=a;
        fn() i32 first=a.get;fn() i32 same=alias.get;fn() i32 second=b.get;
        assert(first==same && first!=second);a=b;alias.value=7;
        assert(first()==7 && second()==1);
    ''')
    add('methods', 'struct_location', 'struct Counter{i32 value;fn get()i32{return value;}};Counter a=Counter{value:1};Counter b=a;fn()i32 f=a.get;fn()i32 g=b.get;assert(f!=g);a.value=9;assert(f()==9 && g()==1);')
    add('methods', 'escaped_local', 'struct Counter{i32 value;fn get()i32{return value;}};fn make()fn()i32{Counter local=Counter{value:9};return local.get;}fn()i32 f=make();out("before\\n");f();', phase='runtime')
    add('methods', 'invalidated_receiver', 'struct Item{i32 value;fn get()i32{return value;}};Item[*] a=[Item{value:1}];fn()i32 f=a[0].get;a.pop();a.append(Item{value:2});out("before\\n");f();', phase='runtime')
    add('methods', 'nil_receiver', 'class Node{fn get()i32{return 1;}};Node node;out("before\\n");fn()i32 f=node.get;', phase='runtime')
    add('assignment', 'compound_order', 'i32 at;fn rhs()i32{at=1;return 5;}i32[2] a=[10,20];a[at]+=rhs();assert(a==[15,20] && at==1);')
    add('assignment', 'compound_old_value', 'i32 value=10;fn rhs()i32{value=100;return 5;}value+=rhs();assert(value==15);')
    add('assignment', 'simple_left_first', 'i32 cursor;fn next()i32{i32 old=cursor;cursor+=1;return old;}i32[2] a=[10,20];a[next()]=a[next()]+1;assert(a==[21,20] && cursor==2);')
    add('assignment', 'compound_invalidation', 'i32[*] a=[10];fn rhs()i32{a.pop();out("before\\n");return 1;}a[0]+=rhs();', phase='runtime')
    add('assignment', 'duplicate_targets', 'i32 a;out("before\\n");a,a=1,2;', phase='runtime')
    add('switch', 'valid_constants', 'const i32 label=1; i32 result;switch(i64(2)){case label,2:result=7;default:result=0;}assert(result==7);')
    for name, body in {
        'dynamic_label':'i32 label=1;switch(1){case label:;default:;}',
        'function_label':'fn label()i32{return 1;}switch(1){case label():;default:;}',
        'duplicate_list':'switch(1){case 1,1:;default:;}',
        'duplicate_arms':'switch(1){case 1:;case 1:;default:;}',
        'duplicate_converted':'switch(i64(1)){case 1:;case i64(1):;default:;}',
        'missing_default':'switch(1){case 1:;}',
        'duplicate_default':'switch(1){default:;default:;}',
    }.items():
        add('switch', name, body, phase='compile')

    add('system', 'join_fixed', 'str[2] pieces=["中","a"];assert(join(",",pieces)=="中,a");')
    # File contents are compared element-by-element, independent of UTF-8 encoding.
    add('system', 'file_fixed_bytes', 'import sys/fs;u8[3] data=[u8(0),u8(255),u8(65)];class h=fs.open("bytes.bin","wb");assert(h!=nil && fs.write(h,data)==3);assert(fs.close(h));h=fs.open("bytes.bin","rb");u8[*] got=fs.read(h,9);assert(got.len==3 && got[0]==u8(0) && got[1]==u8(255) && got[2]==u8(65));assert(fs.close(h) && fs.unlink("bytes.bin"));', level='y1')
    add('system', 'socket_fixed_bytes', 'import sys/socket;class a;class b;a,b=socket.socketpair();assert(a!=nil && b!=nil);assert(socket.setsockopt(b,"recv_timeout_ms",2000));u8[2] data=[u8(0),u8(255)];assert(socket.send(a,data)==2);u8[*] got=socket.recv(b,2);assert(got.len==2 && got[0]==u8(0) && got[1]==u8(255));assert(socket.close(a) && socket.close(b));', level='y1')
    add('system', 'process_fixed_arguments', 'import sys/process;str value;bool present;value,present=process.env("YY42_CORNER_CHILD");assert(present);str[2] args=[value,"--version"];i32 status;str output;str errors;status,output,errors=process.run(args);assert(status==0 && length(output)>0);', level='y1')
    add('system', 'raw_source_not_text_parser', 'str text=R"(42i64)";out("before\\n");int(text);', phase='runtime')
    add('system', 'stdout_bytes', 'out("中😀\\r\\nb\\rc\\n");', finish=False, raw_stdout=True, stdout='中😀\r\nb\rc\n')
    add('system', 'input_cr_only', 'str first;str second;bool a;bool b;first,a=in();second,b=in();assert(a && b && first=="first" && second=="second");', input='first\rsecond\r')
    add('system', 'y0_no_extern', 'extern{fn puts(i32 value)i32;}', phase='compile', level='y0')
    add('system', 'y0_no_sizeof', 'u64 size=sizeof(i32);', phase='compile', level='y0')
    add('system', 'y1_layout', 'assert(sizeof(i32)==u64(4));', level='y1')
    add('system', 'integer_text_rejects_suffix', 'out("before\\n");int("42i64");', phase='runtime')
    add('system', 'hex_text_rejects_exponent', 'out("before\\n");hex("1p0");', phase='runtime')
    add('fields', 'direct_child', 'struct A{i32 x;};struct B{A a;};fn value(A a)i32{return a.x;}B b=B{a:A{x:7}};assert(value(b)==7);')
    add('fields', 'grandchild_explicit', 'struct A{i32 x;};struct B{A a;};struct C{B b;};fn value(A a)i32{return a.x;}C c=C{b:B{a:A{x:7}}};assert(value(c.b)==7);')
    add('fields', 'grandchild_implicit', 'struct A{i32 x;};struct B{A a;};struct C{B b;};fn value(A a)i32{return a.x;}C c;value(c);', phase='compile')
    add('views', 'write_region_preserves_length', 'fn replace(i32[] target,const i32[] source){target=source;}i32[*] a=[1,2];i32[2] b=[3,4];replace(a,b);assert(a==[3,4]);a.append(5);assert(a==[3,4,5]);')
    add('views', 'write_region_shape_error', 'fn replace(i32[] target,const i32[] source){out("before\\n");target=source;}i32[*] a=[1];i32[2] b=[3,4];replace(a,b);', phase='runtime')
    add('views', 'alias_length_warning', 'fn inspect(i32[] view,i32[*] owner){owner.pop();assert(view.len==1);}i32[*] a=[1,2];inspect(a,a);', warning=True)
    add('functions', 'copy_const_warning', 'fn size(const i32[] a)i32{return a.len;}const i32[2] a=[1,2];assert(size(*a)==2);', warning=True)
    add('functions', 'copy_outside_call', 'i32[2] a=[1,2];i32[2] b=*a;', phase='compile')
    add('methods', 'default_arguments', 'i32 base=7;\nclass Calculator {\n    fn sum(i32 x=base,i32 y=2)i32{return x+y;}\n    fn pick(i32 n)i32{return n+1;}\n    fn pick(str s)i32{return length(s);}\n}\nCalculator calculator=new();\nassert(calculator.sum()==9&&calculator.sum(3)==5&&calculator.sum(3,4)==7);\nassert(calculator.pick(2)==3&&calculator.pick("hello")==5);\nbase=11;assert(calculator.sum()==13);\nstruct Counter {i32 value;fn add(i32 n=3)i32{value+=n;return value;}}\nCounter counter=Counter{};assert(counter.add()==3&&counter.add(2)==5);\n', phase='run')
    add('methods', 'function_value_requires_arguments', 'class Calculator {fn sum(i32 x=1)i32{return x;}}\nCalculator calculator=new();\nfn(i32)i32 saved=calculator.sum;\nsaved();', phase='compile')
    add('methods', 'control_constant_loop', 'const bool forever=true;\nfn value()i32{while(forever){return 7;}}\nfn nested()i32{for(;;){while(true){break;}return 3;}}\nfn floating()i32{while(1.5<2.5){return 9;}}\nfn converted()i32{while(i32(1)==1){return 4;}}\nfn exits()i32{while(true){break;}return 6;}\nassert(value()==7&&nested()==3&&floating()==9&&converted()==4&&exits()==6);\n', phase='run')
    add('methods', 'control_unreachable', 'out("must not execute\\n");\nfn bad()i32{return 1;out("bad");}', phase='compile')
    add('methods', 'control_loop_break_fallthrough', 'out("must not execute\\n");\nfn bad()i32{while(true){break;}}', phase='compile')
    add('methods', 'overload_quality', 'fn cross(i16 a,i16 b)i32{return 1;}\nfn cross(i8 a,i64 b)i32{return 2;}\nfn defaults(i16 a,i16 b,i32 extra=0)i32{return 3;}\nfn defaults(i8 a,i64 b)i32{return 4;}\nfn equal(i8 a,i32 extra=0)i32{return 5;}\nfn equal(i8 a)i32{return 6;}\nfn dominant(i8 a,i64 b)i32{return 7;}\nfn dominant(i16 a,i8 b)i32{return 8;}\nfn dominant(i8 a,i8 b)i32{return 9;}\ni8 x=i8(1);\nassert(cross(x,x)==1&&defaults(x,x)==3&&equal(x)==6&&dominant(x,x)==9);\nclass Receiver {\n    fn pick(i16 a,i16 b)i32{return 10;}\n    fn pick(i8 a,i64 b)i32{return 11;}\n}\nReceiver receiver=new();assert(receiver.pick(x,x)==10);')
    return cases


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    cases = catalog()
    for name, data in cases.items():
        path = TARGET/name
        if args.check:
            if not path.exists() or path.read_bytes() != data:
                raise SystemExit('Corner case out of date: '+name)
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
    extra = {path.relative_to(TARGET).as_posix() for path in TARGET.rglob('*.y[01]')}-cases.keys()
    manual_groups = {'c11_codegen', 'c11_optimization', 'direct_field', 'position_returns', 'storage', 'fast_numeric', 'numeric_vm'}
    unexpected = {name for name in extra if name.split('/')[0] not in manual_groups
                  and name != 'views/direct_field_array_view.y0'}
    if unexpected:
        raise SystemExit('Unexpected corner programs: '+', '.join(sorted(unexpected)))
    print(f'{len(cases)} corner-case programs '+('verified' if args.check else 'generated'))


if __name__ == '__main__':
    main()
