"""End-to-end QBE tests: Y1 compiler -> per-module IL -> native runtime calls."""
import argparse
import json
import os
import re
from pathlib import Path
import subprocess
import sys
from contextlib import nullcontext
import uuid

ROOT = Path(__file__).resolve().parents[1]


def run(command, *, check=True):
    result = subprocess.run(list(map(str, command)), cwd=ROOT, capture_output=True, text=True, encoding='utf-8', timeout=120)
    if check and result.returncode:
        raise AssertionError(f'{command}\n{result.stdout}\n{result.stderr}')
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', type=Path, default=ROOT / 'build/g0' / ('y1-g0.exe' if os.name == 'nt' else 'y1-g0'))
    parser.add_argument('--qbe', type=Path, default=ROOT / 'build/tools/qbe-1.3' / ('qbe.exe' if os.name == 'nt' else 'qbe'))
    parser.add_argument('--cc', default='C:/DevHome/.tools/llvm-mingw/bin/clang.exe' if os.name == 'nt' else 'cc')
    parser.add_argument('--runtime', type=Path, default=ROOT / 'build/g0/liby1_runtime.a')
    parser.add_argument('--filter', help='regular expression matched against case names')
    args = parser.parse_args()
    run([sys.executable, ROOT / 'tools/generate_g1_builtins.py', '--check', '--host', args.host])
    python_exe = json.dumps(Path(sys.executable).as_posix(), ensure_ascii=False)
    python_script = json.dumps("import sys; sys.stdout.write(sys.stdin.read()); sys.stderr.write('err'); sys.exit(7)")
    gated_child = json.dumps("""import sys, time
from pathlib import Path
gate = Path(sys.argv[1])
deadline = time.monotonic() + 10
while not gate.exists():
    if time.monotonic() >= deadline:
        sys.exit(99)
    time.sleep(0.01)
sys.stdout.write("first")
sys.stderr.write("first error")
sys.exit(7)
""")
    ready_child = json.dumps('import sys; print("second", end=""); sys.stderr.write("second error"); sys.exit(23)')
    cases = [
        ('ref_each', (ROOT / 'tests/corners/storage/ref_each.y0').read_text(encoding='utf-8'), 0, 'ok\n', ''),
        ('ref_each_resize', (ROOT / 'tests/corners/storage/ref_each_resize.y0').read_text(encoding='utf-8'),
         1, 'before\n', 'structure change during array traversal'),
        ('ref_each_resize_alias', (ROOT / 'tests/corners/storage/ref_each_resize_alias.y0').read_text(encoding='utf-8'),
         1, 'before\n', 'structure change during array traversal'),
        ('ref_each_value_iteration', (ROOT / 'tests/corners/storage/ref_each_value_iteration.y0').read_text(encoding='utf-8'),
         0, 'ok\n', ''),
        ('temporary_matrix_row', '''
fn matrix() i32[2,2] { return [[1,2],[3,4]]; }
fn sum(const i32[] row) i32 { return row[0]+row[1]; }
out(sum(matrix()[1]));
''', 0, '7', ''),
        ('function_value_array', '''
using Action=fn(i32)i32;
fn twice(i32 x)i32{return x*2;}
fn triple(i32 x)i32{return x*3;}
Action initial=twice;
Action replacement=triple;
Action[2] actions=[initial,initial];
for(ref action:actions){action=replacement;}
out(actions[0](4));
''', 0, '12', ''),
        ('string_slot_ownership', '''
class Box { str value; };
struct Record { str value; };
fn echo(const str value) str { return value; }
fn suffixes(const str value) (str,str) { return value+"x", value+"y"; }
str base="ab";
str current=base+"c";
str saved=current;
Box holder=new Box(value:current);
Record record=Record{value:current};
Record snapshot=record;
str[*] values=[current];
str[*] copied=values;
current=echo(base+"d");
current=current;
record.value=current;
assert(snapshot.value==saved);
values[0]=current;
assert(saved=="abc" && holder.value==saved && record.value==current && copied[0]==saved);
assert(values.pop()=="abd");
str first; str second;
first,second=suffixes(base);
first,second=second,first;
assert(first=="aby" && second=="abx");
str local;
for(i32 i=0;i<1000;i+=1){ local=base+"e"; assert(local.len==3); }
out(local);
''', 0, 'abe', ''),
        ('math', 'assert(sqrt(81.0)==9.0); assert(sin(0.0)==0.0); assert(cos(0.0)==1.0); assert(exp(0.0)==1.0); assert(log(1.0)==0.0); assert(atan2(0.0,1.0)==0.0); assert(floor(2.8)==2.0); assert(ceil(2.2)==3.0); assert(abs(-7)==7); assert(abs(f32(-2.5))==f32(2.5)); out(42); out("\\n中文\\0end\\n"); err("stderr\\n"); err(-9);', 0, '42\n中文\0end\n', 'stderr\n-9'),
        ('domain', 'out("before\\n"); f64 x=sqrt(-1.0);', 1, 'before\n', 'sqrt'),
        ('finite', 'f64 x=exp(1000.0);', 1, '', 'non-finite'),
        ('abs_overflow', 'i32 x=-2147483647-1; out(abs(x));', 1, '', 'overflow'),
        ('loop', 'i32 total; for(i32 i=0;i<1000;i+=1){total+=i32(sqrt(f64(i*i)));} out(total);', 0, '499500', ''),
        ('constant_table', '''
fn table() i32[16] {
    return [0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,2147483647];
}
i32[16] a=table();
a[15]=0;
assert(table()[15]==2147483647);
i32[2,8] matrix=[[0,1,2,3,4,5,6,7],[8,9,10,11,12,13,14,15]];
assert(matrix[1,7]==15);
i32 side_effect;
fn next()i32 { side_effect+=1; return side_effect; }
i32[16] mixed=[0,1,2,3,4,5,6,7,8,9,10,11,12,next(),14,next()];
assert(mixed[13]==1 && mixed[15]==2);
assert("shared"=="shared");
out("ok");
''', 0, 'ok', ''),
        ('function', 'fn root(f64 x)f64{return sqrt(x);} assert(root(25.0)==5.0); out("ok");', 0, 'ok', ''),
        ('named_class_fields', '''
class Buffer { i32 value; };
class Owner { Buffer buffer; i32 length; };
fn snapshot(Owner owner)(Buffer,i32) {
    Buffer saved; i32 saved_length;
    saved,saved_length=owner.buffer,owner.length;
    return saved,saved_length;
}
Owner instance=new Owner(buffer:new Buffer(value:20),length:22);
Buffer copy; i32 size;
copy,size=snapshot(instance);
instance.buffer=new Buffer(value:100);
out(copy.value+size);
''', 0, '42', ''),
        ('scalar_class_field_borrow', '''
class Node { i32 value; };
Node[*] nodes=[new Node(value:20),new Node(value:22)];
fn sum(const Node[] items)i32 {
    i32 result;
    for(ref item:items){result+=item.value;}
    return result;
}
i32 index_value=0;
fn replace_first()i32 {nodes[0]=new Node(value:1);return 0;}
assert(nodes[index_value].value+replace_first()==20);
nodes[0]=new Node(value:20);
out(sum(nodes));
''', 0, '42', ''),
        ('scalar_class_field_nil', '''
class Node { i32 value; };
fn read_value(Node item)i32 {return item.value;}
Node absent;
out(read_value(absent));
''', 1, '', 'nil or expired class reference'),
        ('nonnegative_index', '''
fn masked(const i32[] values,i32 raw)i32 {
    const i32 mask=2147483647;
    const i32 index_value=raw&mask;
    return values[index_value];
}
fn signed_index(const i32[] values,i32 index_value)i32 {return values[index_value];}
i32[3] values=[10,20,30];
assert(masked(values,-2147483647)==20);
assert(signed_index(values,-1)==30);
out("ok");
''', 0, 'ok', ''),
        ('nonnegative_index_bounds', '''
fn access(const i32[] values,i32 raw)i32 {
    const i32 index_value=raw&2147483647;
    return values[index_value];
}
i32[2] values=[10,20];
out(access(values,-1));
''', 1, '', 'array index out of bounds'),
        ('indexed_record_fields', '''
struct Pair { i32 left; i32 right; };
Pair[2] pairs = [Pair{left:1, right:2}, Pair{left:20, right:22}];
fn read_last(const Pair[] entries, i32 position)i32 {
    i32 result;
    position,result=entries[position].left,entries[position].right;
    return position+result;
}
i32 cursor;
fn take_index()i32 { i32 result=cursor; cursor+=1; return result; }
i32 left; i32 right;
left,right=pairs[take_index()].left,pairs[take_index()].right;
assert(left==1&&right==22&&cursor==2);
out(read_last(pairs,-1));
''', 0, '42', ''),
        ('indexed_record_fields_mixed', '''
class Buffer { i32 value; };
struct Entry { Buffer buffer; f64 weight; };
fn lookup(const Entry[] entries,i32 position)(Buffer,f64) {
    Buffer hold; f64 weight;
    hold,weight=entries[position].buffer,entries[position].weight;
    return hold,weight;
}
Entry[1] entries=[Entry{buffer:new Buffer(value:21), weight:2.0}];
Buffer saved; f64 factor;
saved,factor=lookup(entries,0);
entries[0].buffer=new Buffer(value:0);
out(i32(f64(saved.value)*factor));
''', 0, '42', ''),
        ('indexed_record_fields_bounds', '''
struct Pair { i32 left; i32 right; };
fn read_pair(const Pair[] entries, i32 position) {
    i32 left; i32 right;
    left,right=entries[position].left,entries[position].right;
}
Pair[1] pairs;
read_pair(pairs,-2);
''', 1, '', 'array index out of bounds'),
        ('inline_struct_array', '''
import ./records;
records.Entry[*] rows;
rows.append(records.Entry{key:7,item:new records.Item(value:42)});
records.Entry[*] copy=rows;
assert(rows==copy && rows[0]==copy[0]);
rows[0].key=11;
assert(rows!=copy && rows[0]!=copy[0] && copy[0].key==7);
records.Entry popped=rows.pop();
assert(rows.len==0 && popped.key==11 && popped.item.value==42);
for(records.Entry entry:copy){assert(entry.item.value==42);}
records.Entry[2] defaults;
assert(defaults[1].key==13 && defaults[1].item==nil);
assert(defaults[0]==defaults[1]);
bool[2] bytes=[true,false];
assert(bytes[0] && !bytes[1]);
str supplementary="😀";
assert(supplementary.len==2);
out("ok");
''', 0, 'ok', ''),
        ('native_host_adapters', '''
import sys/fs;
import sys/process;
str changed="abc\\n";
assert(chomp(changed)==1 && changed=="abc");
assert(chop(changed)=='c' && changed=="ab");
assert(hex("ff")==255u64 && int(42.75)==42i64);
assert(process.pid()>0u64);
str path=fs.join(fs.parent($0),"raw.bin");
class file=fs.open(path,"wb");
u8[2] data=[1u8,2u8];
assert(fs.write(file,data)==2);
assert(fs.flush(file) && fs.close(file));
bool exists; i64 size; bool regular; bool directory;
exists,size,regular,directory=fs.stat(path);
assert(exists && size==2i64 && regular && !directory);
assert(fs.unlink(path));
out("ok");
''', 0, 'ok', ''),
        ('function_value', '''
class Dispatch {
    fn(Dispatch,i32)i32 apply;
    i32 base;
};
fn add(Dispatch instance,i32 increment)i32{return instance.base+increment;}
fn calculate(fn(Dispatch,i32)i32 operation,Dispatch instance)i32{return operation(instance,2);}
fn choose() fn(Dispatch,i32)i32{return add;}
Dispatch dispatch=new(apply:add,base:40);
fn(Dispatch,i32)i32 callback=choose();
assert(callback!=nil);
assert(dispatch.apply(dispatch,2)==42);
out(calculate(callback,dispatch));
''', 0, '42', ''),
        ('function_value_nil', 'fn(i32)i32 callback; out(callback(42));', 1, '', 'nil function value'),
        ('extern_default_c', '''
extern {
    fn parse_f32(class input,class end)f32 as "strtof";
    fn parse_f64(class input,class end)f64 as "strtod";
}
assert(parse_f32(cstr("0x1p2"),nil)==f32(4.0));
class input=cstr("42.5");
assert(parse_f64(input,nil)==42.5);
out("ok");
''', 0, 'ok', ''),
        ('extended_integers', '''
class Number { i256 value; u16 tag; };
i256 high=i256(1)<<200;
i256 mixed=(high+10)*3;
assert(mixed/3==high+10 && mixed%3==i256(0));
i256[*] first=[high,mixed];
i256[*] second=[i256(1)<<200,(high+10)*3];
assert(first==second && first[0]==high);
Number left=new(value:first[1],tag:40u16);
Number right=new(value:second[1],tag:40u16);
assert(left==right);
u128 zero;
assert((~zero)>>127==1u128);
i16 negative=-2i16;
assert(i32(negative)==-2);
out(i32(left.tag)+i32((mixed-mixed)+4));
''', 0, '44', ''),
        ('nested_class', '''
class Packet {
    class Buffer { i32 used; };
    class Item { Buffer storage; };
    Item item;
};
using Payload=Packet.Buffer;
Payload payload=new(used:42);
Packet packet=new(item:new Packet.Item(storage:payload));
out(packet.item.storage.used);
''', 0, '42', ''),
        ('filesystem', 'import sys/fs as paths; import sys/process; str cwd=paths.cwd(); str p=paths.join(cwd,"CMakeLists.txt"); assert(paths.is_absolute(p)); assert(paths.isfile(p)); assert(paths.isdir(paths.parent(p))); assert(paths.exists(paths.absolute("CMakeLists.txt"))); assert(!paths.exists(p+".missing")); out(paths.filename(p)); out(paths.extension(p)); bool terminal=process.is_terminal(1); assert(!terminal);', 0, 'CMakeLists.txt.txt', ''),
        ('file_roundtrip', 'import std/fs; import sys/fs as paths; str path=paths.join(paths.parent($0),"roundtrip.txt"); fs.write_text(path,"甲😀\\0\\n"); out(fs.read_text(path)); fs.write_text(path,""); assert(fs.read_text(path)==""); assert(paths.unlink(path));', 0, '甲😀\0\n', ''),
        ('file_ownership', '''
import std/fs;
import sys/fs as native;
fn make(const str path) class {
    class handle=native.open(path,"wb");
    assert(handle!=nil);
    return handle;
}
fn write(class handle) { native.print(handle,"payload"); }
fn finished(const str path) {
    class first=make(path);
    class second=first;
    first=nil;
    write(second);
    second=second;
    assert(second!=nil);
}
str path=native.join(native.parent($0),"owned.txt");
finished(path);
out(fs.read_text(path));
class reader=native.open(path,"rb");
class alias=reader;
assert(native.close(alias));
assert(!native.close(reader));
assert(native.unlink(path));

class current;
fn location() class& { return current; }
fn value() class { return current; }
location()=make(path);
value()=nil;
assert(current!=nil);
write(location());
location()=nil;
assert(fs.read_text(path)=="payload");
assert(native.unlink(path));
''', 0, 'payload', ''),
        ('file_closed', 'import sys/fs; class h=fs.open($0,"rb"); class alias=h; assert(fs.close(alias)); fs.read(h,1);', 1, '', 'invalid or closed file handle'),
        ('file_utf8', 'import std/fs; import sys/fs as paths; str path=paths.join(paths.parent($0),"invalid.txt"); out(fs.read_text(path));', 1, '', 'invalid UTF-8'),
        ('file_chunks', 'import std/fs; import sys/fs as paths; str path=paths.join(paths.parent($0),"chunks.txt"); str content=fs.read_text(path); assert(length(content)==65537); out(substr(content,-2));', 0, '😀\0', ''),
        ('named_classes', '''
import ./classes;
classes.Pair first=new(left:5);
classes.Pair same=first;
same.left+=2;
assert(first==same && first.left==7 && first.label=="" && !first.ready);
first.ready=true;
assert(same.ready);
classes.Pair separate=classes.make();
assert(separate!=first && separate.left==2);
classes.Pair equal=new(ready:true,left:7,label:"");
assert(equal==same);
classes.Pair nil_value;
assert(nil_value==nil);
classes.Box holder=new(item:first);
first=nil;
same=nil;
assert(holder.item.left==7);
out(holder.item.left);
''', 0, '7', ''),
        ('named_class_defaults', '''
fn fallback() i32 { out("D"); return 2; }
fn supplied() i32 { out("E"); return 5; }
class Record { i32 left=fallback(); i32 right=fallback(); };
Record record=new(left:supplied());
out(record.left+record.right);
''', 0, 'ED7', ''),
        ('named_class_expired', '''
class Node { i32 value; };
Node node=new(value:1);
fn clear() i32 { node=nil; return 2; }
node.value=clear();
''', 1, '', 'expired class field position'),
        ('named_class_nil', 'class Node { i32 value; }; Node node; out(node.value);', 1, '', 'nil or expired class reference'),
        ('named_class_array_fields', '''
str[*] supplied=["one","two"];
class Unit { str[*] imports; i32[2] indexes=[3,4]; bool[*] flags; };
Unit entry=new(imports:supplied);
Unit clone=new(imports:supplied);
assert(entry==clone);
supplied[0]="changed";
assert(entry.imports[0]=="one");
entry.imports.append("three");
assert(entry!=clone);
assert(entry.imports.pop()=="three"&&entry==clone);
entry.indexes=[9,8];
assert(entry.indexes[0]==9);
fn set_first(str[] items){items[0]="written";}
set_first(entry.imports);
assert(entry.imports[0]=="written");
fn make() Unit {return new(imports:["temporary"]);}
assert(make().imports[0]=="temporary");
fn first(const str[] items)str{return items[0];}
assert(first(make().imports)=="temporary");
out("ok");
''', 0, 'ok', ''),
        ('named_class_array_expired', '''
class Unit { i32[*] items=[1]; };
Unit entry=new();
fn clear() i32 {entry=nil;return 9;}
entry.items[0]=clear();
''', 1, '', 'array view invalidated'),
        ('direct_class_methods', '''
import ./counter;
counter.Counter object=new();
assert(object.read()==2);
assert(object.add()==4);
assert(object.add(3)==7);
assert(object.add("x")==8);
assert(object.clone_ref()==object);
const counter.Counter readonly=object;
assert(readonly.read()==8);
i32[*] empty;
readonly.visit(empty);
assert(object.indirect(4)==12);
counter.Counter saved=object;
fn drop_root() i32 {object=nil;return 8;}
assert(object.add(drop_root())==20 && object==nil);
assert(saved.read()==20);
out("ok");
''', 0, 'ok', ''),
        ('direct_method_const', '''
fn rhs() i32 {out("bad");return 9;}
class Counter {
    i32 value;
    fn write(){this.value=rhs();}
    fn forward(){this.write();}
};
const Counter object=new();
object.forward();
''', 1, '', 'write through const receiver'),
        ('direct_method_const_array', '''
fn mutate(i32[] values){values[0]=4;}
class Counter {
    i32[*] values=[1];
    fn write(){mutate(this.values);}
};
const Counter object=new();
object.write();
''', 1, '', 'write through const receiver'),
        ('array_axis_lengths', '''
fn shape(const i32[,] cells) u64 {
    assert(cells[].len==2 && cells[,].len==3);
    return cells.len;
}
i32[2,3] matrix=[[1,2,3],[4,5,6]];
i32[*] vector=[1,2,3,4];
assert(shape(matrix)==6u64 && vector[].len==4);
out("ok");
''', 0, 'ok', ''),
        ('join_native', r'''
str[3] pieces=["甲","", "😀\0"];
assert(join("/",pieces)=="甲//😀\0");
assert(join("",["a","b"])=="ab");
str[*] empty;
assert(join(",",empty)=="");
out("ok");
''', 0, 'ok', ''),
        ('reference_arrays', '''
import ./nodes;
nodes.Node first=new(value:3);
nodes.Node[*] source=[first];
source.append(nil);
nodes.Bucket bucket=new(items:source);
source[0]=nil;
first=nil;
assert(bucket.items[0].value==3 && bucket.items[1]==nil);
bucket.items.pop();
bucket.items.append(new nodes.Node(value:4));
nodes.Node transferred=bucket.items.pop();
assert(transferred.value==4);
fn update(nodes.Node[] items){
    items[0]=new(value:8);
}
update(bucket.items);
assert(bucket.items[0].value==8);
fn returned() nodes.Node[*] {
    nodes.Node[*] owned=[new nodes.Node(value:5),new nodes.Node(value:7)];
    return owned;
}
fn total(const nodes.Node[] values) i32 {
    i32 sum;
    for(nodes.Node item:values){sum+=item.value;}
    return sum;
}
assert(total(returned())==12);
nodes.Node[*] copied=returned();
copied=copied;
assert(total(copied)==12 && returned()[0].value==5);
out("ok");
''', 0, 'ok', ''),
        ('reference_array_cycles', '''
class Node { i32 value; Node[*] children; };
Node a=new(value:3);
Node b=new(value:3);
a.children.append(a);
b.children.append(b);
assert(a==b && a.children==b.children);
b.value=4;
assert(a!=b && a.children!=b.children);
a.children.pop();
b.children.pop();
assert(a.children==b.children);
Node holder=new();
holder.children.append(holder);
fn detach() Node[*] { holder=nil; Node[*] empty; return empty; }
holder.children=detach();
assert(holder==nil);
out("ok");
''', 0, 'ok', ''),
        ('reference_array_position_expired', '''
class Node { i32 value; };
Node[*] items=[new Node(value:1)];
fn reinsert() Node {Node last=items.pop();items.append(last);return last;}
items[0]=reinsert();
''', 1, '', 'array position invalidated'),
        ('recursive_class_layout', '''
class Node { i32 value; Node next; };
Node first=new(value:3);
Node second=new(value:3);
first.next=first;
second.next=second;
assert(first==second);
second.value=5;
assert(first!=second);
second.value=3;
second.next=nil;
assert(first!=second);
first.next=nil;
assert(first==second);
out("ok");
''', 0, 'ok', ''),
        ('default_arguments', '''
import ./defaults;
i32 shared=100;
i32[2] data=[1,2];
fn supplied() i32 { defaults.change(); return 4; }
assert(defaults.sum(supplied())==11);
assert(defaults.sum(1,2)==3);
assert(defaults.with_script()=="first");
assert(defaults.array_value()==8);
assert(defaults.array_value(data)==3);
out("ok");
''', 0, 'ok', ''),
        ('unicode_frontend', r'''
char empty;
assert(empty=='' && empty<'\0');
assert(str(empty)=="");
char[2] blanks;
assert(blanks[0]=='' && blanks[1]=='');
str source="字😀\0";
char[*] chars=['字','😀','\0'];
assert(chars.len==3 && chars[-1]=='\0' && chars[1]=='😀');
assert(ord(chars[0])==23383u32 && chr(ord(chars[1]))=='😀');
assert(i32(ord('b')-ord('a'))==1);
assert(str(chars[1])=="😀");
u8[*] bytes=u8[*](source);
assert(bytes.len==8 && bytes[-1]==u8(0) && str(bytes)==source);
str joined;
for(char item:source){joined+=str(item);}
assert(joined==source);
out("ok");
''', 0, 'ok', ''),
        ('invalid_unicode_scalar', 'char invalid=chr(55296);', 1, '', 'invalid Unicode scalar'),
        ('array_pop_preserves_positions', '''
i32[*] values=[1,2,3];
fn replace_last() i32 {
    i32 last=values.pop();
    values.append(9);
    return last;
}
values[0]+=replace_last();
assert(values[0]==4 && values[2]==9);
fn take(const i32[] view,i32[*] vary) i32 {i32 last=vary.pop();return last+view.len;}
assert(take(values,values)==11);
assert(values.len==2 && values.pop()==2);
str[*] words=["x","y"];
assert(words.pop()=="y");
out(values.pop());
''', 0, '4', ''),
        ('array_pop_invalidates_removed_position', '''
i32[*] values=[1,2];
fn remove_and_replace() i32 {values.pop();values.append(3);return 5;}
values[-1]=remove_and_replace();
''', 1, '', 'array position invalidated'),
        ('array_pop_empty', 'i32[*] values; values.pop();', 1, '', 'array bounds'),
        ('wide_integer', '''
fn signed_ops(i64 a,i64 b) i64 {
    assert(a+b==-12 && a-b==-22 && a*b==-85);
    assert(a/b==-3 && a%b==-2);
    return a;
}
fn unsigned_ops(u64 a,u64 b) u64 {
    assert(a+b==18446744073709551610u64 && a-b==18446744073709551600u64);
    assert(a/b==3689348814741910321u64 && a%b==0u64);
    assert(a>9223372036854775807u64 && b*2u64==10u64);
    return a;
}
i64[2] signed_values=[signed_ops(-17,5),-9223372036854775807i64-1];
u64[2] unsigned_values=[unsigned_ops(18446744073709551605u64,5u64),0u64];
assert(signed_values[0]==-17 && signed_values[1]%-1==0);
assert(signed_values[1]*1==signed_values[1]);
assert(unsigned_values[0]>>63u64==1u64 && unsigned_values[1]*18446744073709551615u64==0u64);
assert((1u64<<63u64)==9223372036854775808u64);
out("ok");
''', 0, 'ok', ''),
        ('wide_signed_add', 'i64 a=9223372036854775807i64; i64 b=1; a+=b;', 1, '', 'integer overflow'),
        ('wide_signed_sub', 'i64 a=-9223372036854775807i64-1; i64 b=1; a-=b;', 1, '', 'integer overflow'),
        ('wide_signed_mul', 'i64 a=-9223372036854775807i64-1; i64 b=-1; a*=b;', 1, '', 'integer overflow'),
        ('wide_signed_div', 'i64 a=-9223372036854775807i64-1; i64 b=-1; a/=b;', 1, '', 'integer overflow'),
        ('wide_unsigned_add', 'u64 a=18446744073709551615u64; u64 b=1u64; a+=b;', 1, '', 'integer overflow'),
        ('wide_unsigned_sub', 'u64 a=0u64; u64 b=1u64; a-=b;', 1, '', 'integer overflow'),
        ('wide_unsigned_mul', 'u64 a=9223372036854775808u64; u64 b=2u64; a*=b;', 1, '', 'integer overflow'),
        ('wide_unsigned_div_zero', 'u64 a=10u64; u64 b; a/=b;', 1, '', 'division by zero'),
        ('strings', 'str x="甲😀甲"; assert(length(x)==3); assert(index(x,"😀")==1); assert(index(x,"甲",1)==2); assert(rindex(x,"甲")==2); assert(rindex(x,"甲",0)==0); assert(substr(x,-2,1)=="😀"); assert(substr(x,2)=="甲"); assert("a\\0b"!="a\\0c"); assert("a" < "ab"); assert("😀" > "甲"); assert(""==""); out(sprintf("[%s]",reverse("甲😀")));', 0, '[😀甲]', ''),
        ('process_run', f'import sys/process; import sys/fs; i32 code; str stdout; str stderr; code,stdout,stderr=process.run([{python_exe},"-c",{python_script}],"input",fs.cwd()); assert(code==7); out(stdout); out(stderr);', 0, 'inputerr', ''),
        ('process_parallel', f'''
import sys/process;
import sys/fs as paths;
import std/fs as files;
str directory=paths.parent($0);
str gate=paths.join(directory,"release");
paths.unlink(gate);
str first_out=paths.join(directory,"first.stdout");
str first_err=paths.join(directory,"first.stderr");
str second_out=paths.join(directory,"second.stdout");
str second_err=paths.join(directory,"second.stderr");
class first=process.start([{python_exe},"-c",{gated_child},gate],first_out,first_err);
class second=process.start([{python_exe},"-c",{ready_child}],second_out,second_err);
i32 index;
i32 status;
index,status=process.wait_any([first,second]);
assert(index==1 && status==23);
assert(files.read_text(second_out)=="second" && files.read_text(second_err)=="second error");
files.write_text(gate,"");
index,status=process.wait_any([first]);
assert(index==0 && status==7);
assert(files.read_text(first_out)=="first" && files.read_text(first_err)=="first error");
paths.unlink(gate);
out("ok");
''', 0, 'ok', ''),
        ('dynamic_assert', 'fn message(i32 n)str{out("message"); return sprintf("number is %d",n);} assert(true,message(5)); assert(false,message(-2));', 1, 'messagemessage', 'number is -2'),
        ('parameters', 'import sys/fs; import ./a; fn names(i32 first,i32 _)str{first+=1; assert($1==first && $2==8 && $#==2); return $0;} assert($#==2 && $1=="first" && $2=="two words" && $3=="" && $9223372036854775809==""); assert(fs.filename($0)=="main.y1" && a.same_entry($0)); out(names(2,8));', 0, 'Anames', ''),
        ('foreach', 'fn sum(const i32[] values)i32{i32 total; for(i32 n:values){if(n==2){continue;} if(n==4){break;} total+=n;} return total;} i32[*] a=[1,2,3,4,5]; i32 last; for(last:a){} for(_:a){} i32[*] empty; for(i32 zero:empty){} str[2] words; assert(words[0]==""); words[1]="ok"; for(str word:words){out(word);} out(zero); out(last); out(sum(a));', 0, 'ok054', ''),
        ('modules', 'out("E"); import ./a; import ./b; assert(a.calc(4)==2); assert(b.calc(9)==3); out("ok");', 0, 'ELABok', ''),
        ('module_result_overload', 'import ./a; import ./b; bool flag=a.calc(4); i32 number=b.calc(9); assert(flag&&number==3);out("ok");', 0, 'ABok', ''),
        ('module_nested_overload', '''
import ./typed;
typed.Packet packet=typed.make();
out(typed.read(packet.item));
''', 0, '42', ''),
        ('module_lazy_bodies', 'import ./provider as api; import ./provider as again; fn()i32 callback=api.selected; out(callback()); out(again.selected());', 0, 'LP4242', ''),
        ('array_copy', 'fn change(i32[] a){a[0]+=1;} i32[2] a=[1,2]; change(a); i32[2] b=a; b[0]=9; assert(a[0]==2); out(a[-1]);', 0, '2', ''),
        ('matrix', 'fn sum(const f64[,] a)f64{return a[0,0]+a[1,1];} f64[2,2] a=[[1.5,2.5],[3.5,4.5]]; out(sprintf("%.2f",sum(a))+"!");', 0, '6.00!', ''),
        ('results', 'fn pair(i32 x)(i32,i32){return x,x+1;} i32[2] a; a[0],a[1]=pair(4); out(a[0]); out(a[1]);', 0, '45', ''),
        ('scalar_position', 'i32 cell=1; fn location()i32&{out("L");return cell;} fn forward()i32&{return location();} fn read()const i32&{return cell;} fn delta()i32{out("R");return 6;} forward()+=delta(); out(read());', 0, 'LR7', ''),
        ('bounds', 'i32[2] a; out(a[2]);', 1, '', 'array'),
        ('shape', 'i32[2] a; i32[3] b; a=b;', 1, '', 'array'),
        ('view_tracks_growth', 'fn change(const i32[] a,i32[*] b){b.append(2);out(a.len);out(a[1]);} i32[*] x; x.append(1); change(x,x);', 0, '22', ''),
        ('saved_element_survives_growth', 'fn grow(i32[*] a)i32{a.append(2);return 3;} i32[*] x; x.append(1); x[0]=grow(x); out(x[0]);out(x[1]);', 0, '32', ''),
        ('saved_element_invalidated_by_replacement', 'fn replace(i32[*] a)i32{i32[*] b=[2]; a=b;return 3;} i32[*] x; x.append(1); x[0]=replace(x);', 1, '', 'array'),
        ('negative_bounds', 'i32[2] a; out(a[-3]);', 1, '', 'array'),
        ('negative_matrix', 'i32[2,2] a=[[1,2],[3,4]]; out(a[-1,-1]);', 0, '4', ''),
        ('pure_math_position', 'i32[2] a; a[1]=i32(sqrt(16.0)); out(a[1]);', 0, '4', ''),
        ('assignment_invalidated', 'i32[*] x; x.append(1); i32[*] y; y.append(2); y.append(3); x,x[0]=y,9;', 1, '', 'array'),
    ]
    reports = []
    temporary_root = ROOT / 'build/tests'
    temporary_root.mkdir(parents=True, exist_ok=True)
    with nullcontext(temporary_root / ('g1-qbe-' + uuid.uuid4().hex[:10])) as temp:
        work = Path(temp)
        work.mkdir()
        for name, source, expected_code, expected_out, expected_error in cases:
            if args.filter and not re.search(args.filter, name):
                continue
            case = work / name
            case.mkdir()
            program = case / 'main.y1'
            program.write_text('// coding: utf-8\n' + source, encoding='utf-8')
            if name == 'inline_struct_array':
                (case / 'records.y1').write_text('''
class Item { i32 value; }
struct Entry { i32 key=13; Item item; }
''', encoding='utf-8')
            if name == 'named_classes':
                (case / 'classes.y1').write_text('''
class Pair {
    bool ready;
    i32 left=2;
    i32 right=2;
    str label;
};
class Box { Pair item; };
fn make() Pair { return new(); }
''', encoding='utf-8')
            if name == 'default_arguments':
                (case / 'defaults.y1').write_text('''
i32 shared=2;
i32[*] items=[3,5];
fn change(){shared=7;}
fn sum(i32 first,i32 second=shared) i32{return first+second;}
fn with_script(const str value=$1) str{return value;}
fn array_value(const i32[] input=items) i32{return input[0]+input[1];}
''', encoding='utf-8')
            if name == 'reference_arrays':
                (case / 'nodes.y1').write_text('''
class Node { i32 value; };
class Bucket { Node[*] items; };
''', encoding='utf-8')
            if name == 'direct_class_methods':
                (case / 'counter.y1').write_text('''
i32 baseline=2;
class Counter {
    i32 _value=2;
    fn read() i32 {return _value;}
    fn add(i32 delta=baseline) i32 {_value+=delta;return this.read();}
    fn add(const str label) i32 {this._value+=length(label);return read();}
    fn indirect(i32 delta) i32 {assert($#==1&&$0=="indirect");return add($1);}
    fn visit(const i32[] entries){for(_value:entries){}}
    fn clone_ref() Counter {return this;}
};
''', encoding='utf-8')
            if name == 'file_utf8':
                (case / 'invalid.txt').write_bytes(b'\xff')
            if name == 'file_chunks':
                (case / 'chunks.txt').write_bytes(b'x' * 65535 + '😀\0'.encode('utf-8'))
            for module, marker in [('a', 'A'), ('b', 'B')]:
                overload = ' fn calc(i32 x)bool{return x==4;}' if name == 'module_result_overload' else ''
                if name == 'parameters':
                    overload = ' str entry=$0; fn same_entry(const str path)bool{return entry==path;}'
                dependency = 'import ./leaf; ' if name == 'modules' else ''
                (case / f'{module}.y1').write_text(dependency + f'out("{marker}"); fn calc(i32 x)i32{{return i32(sqrt(f64(x)));}}' + overload, encoding='utf-8')
            if name == 'modules':
                (case / 'leaf.y1').write_text('out("L");', encoding='utf-8')
            if name == 'module_lazy_bodies':
                (case / 'leaf.y1').write_text('out("L"); fn make()i32{return 41;}', encoding='utf-8')
                (case / 'provider.y1').write_text(
                    'import ./leaf; out("P"); fn _helper()i32{return leaf.make()+1;} '
                    'fn selected()i32{return _helper();} fn dormant() { switch(0){default: out(0);} }',
                    encoding='utf-8')
            if name == 'module_nested_overload':
                (case / 'typed.y1').write_text('''
class Packet {
    class Item { i32 amount; };
    Item item;
};
fn make()Packet{return new(item:new Packet.Item(amount:42));}
fn read(Packet packet)i32{return 0;}
fn read(Packet.Item item)i32{return item.amount;}
''', encoding='utf-8')
            output = case / 'ir'
            run([args.host, ROOT / 'g1/compiler_main.y1', '--emit-il', program, '-o', output])
            objects = []
            il_text = ''
            module_text = ''
            for relative in (output / 'modules.txt').read_text().splitlines():
                il = output / relative
                il_text += il.read_text(encoding='utf-8')
                if relative not in ('_runtime.il', '_main.il'):
                    module_text += il.read_text(encoding='utf-8')
                assembly = il.with_suffix('.s')
                obj = il.with_suffix('.o')
                run([args.qbe, '-t', 'amd64_win' if os.name == 'nt' else 'amd64_sysv', '-o', assembly, il])
                run([args.cc, '-c', assembly, '-o', obj])
                objects.append(obj)
            assert not re.search(r'\b(?:YValue|Value|YCell|Cell|YVec)\b', il_text), name
            if name == 'named_class_fields':
                body = re.search(r'^export function [^\n]*__f_snapshot__[^\n]*\n(.*?)^}',
                                 module_text, re.MULTILINE | re.DOTALL)
                assert body is not None
                fields = body[1]
                assert fields.count('call $y1_g1_resource_pointer') == 1, fields
                assert fields.count('call $y1_g1_resource_retain') == 2, fields
                assert 'call $y1_g1_object_borrow' not in fields, fields
            if name == 'scalar_class_field_borrow':
                body = re.search(r'^export function [^\n]*__f_sum__[^\n]*\n(.*?)^}',
                                 module_text, re.MULTILINE | re.DOTALL)
                assert body is not None
                assert body[1].count('call $y1_g1_resource_pointer') == 1, body[1]
                for helper in ('resource_retain', 'resource_release', 'object_borrow', 'object_unborrow'):
                    assert f'call $y1_g1_{helper}' not in body[1], body[1]
            if name == 'nonnegative_index':
                for name_fragment, has_normalization in [('masked', False), ('signed_5Findex', True)]:
                    fn = re.search(rf'^export function [^\n]*__f_{name_fragment}__[^\n]*\n(.*?)^}}',
                                   module_text, re.MULTILINE | re.DOTALL)
                    assert fn is not None
                    assert (' =w csltl ' in fn[1]) == has_normalization, fn[1]
                    assert fn[1].count(' =w cultl ') == 1, fn[1]
            if name == 'indexed_record_fields_mixed':
                fields = re.search(r'^export function [^\n]*__f_lookup__[^\n]*\n(.*?)^}',
                                   module_text, re.MULTILINE | re.DOTALL)
                assert fields is not None
                assert fields[1].count(' =w cultl ') == 1 and 'call $memcpy' not in fields[1], fields[1]
            if name == 'indexed_record_fields':
                fetch = re.search(r'^export function [^\n]*__f_read_5Flast__[^\n]*\n(.*?)^}',
                                  module_text, re.MULTILINE | re.DOTALL)
                assert fetch is not None
                assert fetch[1].count(' =w cultl ') == 1 and 'call $memcpy' not in fetch[1], fetch[1]
            if name == 'module_lazy_bodies':
                assert '__f_selected__' in module_text and '__f__5Fhelper__' in module_text
                assert '__f_make__' in module_text and '__f_dormant__' not in module_text
                assert run([args.host, '--no-warnings', ROOT / 'g1/main.y1', program]).stdout == expected_out
            for helper in ('array_index', 'array_position', 'array_validate'):
                assert 'call $y1_g1_' + helper not in module_text, (name, helper)
            # Both platform ABI selectors must accept the same runtime contracts.
            for relative in (output / 'modules.txt').read_text().splitlines():
                run([args.qbe, '-t', 'amd64_sysv' if os.name == 'nt' else 'amd64_win', '-o', case / 'alternate.s', output / relative])
            binary = case / ('native.exe' if os.name == 'nt' else 'native')
            libraries = ['-lws2_32'] if os.name == 'nt' else ['-lm', '-ldl', '-lpthread']
            run([args.cc, *objects, args.runtime, *libraries, '-o', binary])
            script_args = ['first', 'two words'] if name in ('parameters', 'default_arguments') else []
            actual = run([binary, *script_args], check=False)
            assert actual.returncode == expected_code, (name, actual)
            assert actual.stdout == expected_out, (name, repr(actual.stdout), repr(expected_out))
            assert expected_error in actual.stderr, (name, actual.stderr)
            # These cases check native reference lifetime and the specified order of field initialization.
            if expected_code == 0 and name not in ('file_ownership', 'named_class_defaults'):
                interpreted = run([args.host, program, *script_args])
                compiler_warning = 'aliased composite arguments may be invalidated by array length changes'
                interpreter_stderr = ''.join(line for line in interpreted.stderr.splitlines(keepends=True)
                                             if ': warning:' not in line or compiler_warning not in line)
                assert (actual.stdout, actual.stderr) == (interpreted.stdout, interpreter_stderr), name
            reports.append({'case': name, 'passed': True})
            print(f'PASS {name}', flush=True)
            if name in ('function', 'modules'):
                native = case / ('driver.exe' if os.name == 'nt' else 'driver')
                run([args.host, ROOT / 'g1/compiler_main.y1', '--native', program, '-o', native,
                     '--qbe', args.qbe, '--cc', args.cc, '--target',
                     'amd64_win' if os.name == 'nt' else 'amd64_sysv', '--runtime-lib', args.runtime])
                assert run([native]).stdout == expected_out
                if name == 'modules':
                    artifacts = Path(str(native) + '.g1-build')
                    inputs = (artifacts / 'modules.txt').read_text().splitlines()
                    assert inputs == ['_runtime.il', 'app/leaf_2Ey1.il', 'app/a_2Ey1.il', 'app/b_2Ey1.il',
                                      'app/main_2Ey1.il', '_main.il']
                    assert all((artifacts / (item + '.o')).is_file() for item in inputs)
                    sequential = case / 'native-serial'
                    if os.name == 'nt':
                        sequential = sequential.with_suffix('.exe')
                    native_args = [args.host, '--no-warnings', ROOT / 'g1/compiler_main.y1',
                                   '--native', program, '-o', sequential, '--qbe', args.qbe.resolve(),
                                   '--cc', args.cc, '--target', 'amd64_win' if os.name == 'nt' else 'amd64_sysv',
                                   '--runtime-lib', args.runtime.resolve()]
                    run([*native_args, '--jobs', '1'])
                    assert run([sequential]).stdout == expected_out
                    serial_artifacts = Path(str(sequential) + '.g1-build')
                    assert (serial_artifacts / 'modules.txt').read_bytes() == (artifacts / 'modules.txt').read_bytes()
                    for item in inputs:
                        assert all((serial_artifacts / (item + suffix)).read_bytes() ==
                                   (artifacts / (item + suffix)).read_bytes() for suffix in ('', '.s'))
                    failure_source = case / 'qbe-failure.c'
                    failure_source.write_text(
                        '#include <stdio.h>\nint main(void) { fputs("tool probe failed\\n", stderr); return 23; }\n',
                        encoding='utf-8')
                    failure_tool = case / ('qbe-failure.exe' if os.name == 'nt' else 'qbe-failure')
                    run([args.cc, failure_source, '-o', failure_tool])
                    failed_native = case / ('native-failed.exe' if os.name == 'nt' else 'native-failed')
                    failed_args = native_args.copy()
                    failed_args[failed_args.index('-o') + 1] = failed_native
                    failed_args[failed_args.index('--qbe') + 1] = failure_tool
                    failed = run([*failed_args, '--jobs', '4'], check=False)
                    failed_tree = Path(str(failed_native) + '.g1-build')
                    assert (failed.returncode == 1 and '[E1905]' in failed.stderr and
                            'tool probe failed' in failed.stderr and 'exit code 23' in failed.stderr), failed
                    assert not failed_native.exists() and not failed_tree.exists()
                    partial = Path(str(failed_tree) + '.partial')
                    assert (partial / '_runtime.il.qbe.stderr').read_text().strip() == 'tool probe failed'
                    listed = run([args.host, '--no-warnings', ROOT / 'g1/compiler_main.y1', '--list-units', program])
                    assert listed.stdout.splitlines() == inputs[1:-1]
                    selected = case / 'selected'
                    run([args.host, '--no-warnings', ROOT / 'g1/compiler_main.y1', '--emit-il', program, '-o', selected,
                         '--unit', 'app/b_2Ey1.il'])
                    assert (selected / 'modules.txt').read_text().splitlines() == ['_runtime.il', 'app/b_2Ey1.il', '_main.il']
                    assert (selected / 'app/b_2Ey1.il').read_bytes() == (output / 'app/b_2Ey1.il').read_bytes()
                driver_case = 'native_driver' if name == 'function' else 'native_driver_dependency_order'
                reports.append({'case': driver_case, 'passed': True})
                print(f'PASS {driver_case}', flush=True)
        for name, source in [('unsupported', 'out(hex("abc"));'), ('no_overload', 'sqrt(true);'),
                             ('readonly_position', 'i32 x; fn get()const i32&{return x;} get()=1;'),
                             ('readonly', 'fn write(i32[] a){a[0]=1;} const i32[2] x=[0,0]; write(x);'),
                             ('dynamic_parameter', 'fn grow(i32[*] a){a.append(1);} i32[2] x; grow(x);')]:
            if args.filter and not re.search(args.filter, name):
                continue
            program = work / f'{name}.y1'
            if name == 'unsupported':
                (work / 'earlier.y1').write_text('out("dependency");', encoding='utf-8')
                source = 'import ./earlier; ' + source
            program.write_text(source, encoding='utf-8')
            output = work / f'{name}-ir'
            actual = run([args.host, ROOT / 'g1/compiler_main.y1', '--emit-il', program, '-o', output], check=False)
            assert actual.returncode != 0 and not output.exists(), (name, actual)
            if name == 'unsupported':
                partial = Path(str(output) + '.partial')
                assert (partial / 'app/earlier_2Ey1.il').is_file()
                assert not (partial / '_main.il').exists()
            reports.append({'case': name, 'passed': True})
            print(f'PASS {name}')
    report = ROOT / 'build/reports' / ('g1-qbe-filtered.json' if args.filter else 'g1-qbe-tests.json')
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps(reports, indent=2), encoding='utf-8')
    print(f'{len(reports)} compiler cases passed')


if __name__ == '__main__':
    main()
