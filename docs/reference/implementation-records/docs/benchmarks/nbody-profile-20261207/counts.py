"""Isolated diagnostic build: count interpreter paths, never use its timings."""
from pathlib import Path
import hashlib
import json
import shutil
import subprocess

base = Path('/data/codex/yy42/build')
original = base/'numeric-moves-20261207/sdk/source/g0'
work = base/'nbody-profile-20261207'
source = work/'count-source/g0'
shutil.copytree(original, source, dirs_exist_ok=True)
sites = [
    ('runtime/vm.c', 'YValue y_eval(Y *y, YNode *n) {', 'y_eval'),
    ('runtime/vm.c', 'static YValue eval(Y *y, YNode *n) {', 'generic_eval'),
    ('runtime/vm.c', 'static YFlow execute(Y *y, YNode *n) {', 'generic_statement'),
    ('runtime/vm.c', 'YCell *y_locate(Y *y, YNode *n) {', 'y_locate'),
    ('runtime/vm.c', 'if (n->kind == YN_INDEX) {', 'generic_index_location'),
    ('runtime/vm.c', 'if (f->builtin) {', 'builtin_call'),
    ('runtime/numeric.inc', 'static double number_eval(Y *y, YNode *n, NumberFrame *f) {', 'number_eval'),
    ('runtime/numeric.inc', 'static YValue number_value(double x, YType *t) {', 'number_value'),
    ('runtime/numeric.inc', 'static double number_call_plan(Y *y, YNode *call, NumberFrame *caller) {', 'unused'),
    ('runtime/scalar.inc', 'static int64_t scalar_eval(Y *y,YNode *node) {', 'scalar_eval'),
    ('runtime/scalar.inc', 'static YAggregate *scalar_array(Y *y,YNode *name,YLoc loc) {', 'scalar_array'),
    ('runtime/value.c', 'YValue y_copy(Y *y, YValue v) {', 'y_copy'),
    ('core/memory.c', 'void *y_alloc(Y *y, size_t n) {', 'y_alloc'),
    ('runtime/number_plan.inc', 'static double number_call_plan(Y *y, YNode *call, NumberFrame *caller) {', 'number_plan_call'),
    ('runtime/scalar_ir.inc', 'static void scalar_run_plan(Y *y,YScalarPlan *plan,YFlow *out) {', 'integer_plan_call'),
]
# Optional signatures are checked explicitly below; never silently miss a counter.
sites = [site for site in sites if site[2] not in ('unused', 'integer_plan_call')]
names = [site[2] for site in sites]
for index, (file, signature, name) in enumerate(sites):
    p = source/file
    text = p.read_text()
    assert text.count(signature) == 1, (file, name, text.count(signature))
    text = text.replace(signature, signature+' ++yy_nbody_counts['+str(index)+'];')
    if file in ('runtime/value.c', 'core/memory.c'):
        text = 'extern unsigned long long yy_nbody_counts[];\n'+text
    p.write_text(text)
p = source/'runtime/vm.c'
text = p.read_text()
text = 'unsigned long long yy_nbody_counts['+str(len(names))+'];\n'+text
fmt = '{"sizeof_YValue":%zu,"sizeof_YCell":%zu,"calls":{'+','.join(json.dumps(n)+':%llu' for n in names)+'}}\n'
text += '\n__attribute__((destructor)) static void yy_nbody_report(void) { fprintf(stderr,'+json.dumps(fmt)+',sizeof(YValue),sizeof(YCell),'+','.join('yy_nbody_counts['+str(i)+']' for i in range(len(names)))+'); }\n'
p.write_text(text)
binary = work/'y1-g0-counts'
flags = ['-std=c11', '-O2', '-D_GNU_SOURCE', '-D_FILE_OFFSET_BITS=64', '-fPIC', '-pthread',
         '-I'+str(source/'include'), '-I'+str(base/'numeric-moves-20261207/third_party/libffi')]
command = ['/usr/bin/gcc', *flags, *map(str, sorted(source.rglob('*.c'))), '-lm', '-ldl', '-pthread', '-o', str(binary)]
subprocess.run(command, check=True)
report = {'purpose': 'Diagnostic counts only; instrumentation changes optimization and execution time.',
          'build_command': command, 'sites': sites, 'runs': []}
for n in [0, 1000]:
    run = subprocess.run(['taskset', '-c', '0', str(binary), '--stdlib',
        str(base/'numeric-moves-20261207/lib'),
        str(base/'nbody-20261207/examples/benchmarks/n-body.y1'), str(n)],
        text=True, capture_output=True, check=True)
    counts = json.loads(run.stderr.strip().splitlines()[-1])
    report['runs'].append(dict(n=n, stdout=run.stdout, **counts))
report['per_step_delta'] = {name: (report['runs'][1]['calls'][name]-report['runs'][0]['calls'][name])/1000
                            for name in names}
(work/'counts.json').write_text(json.dumps(report, indent=2)+'\n')
print(json.dumps(report, indent=2), flush=True)
