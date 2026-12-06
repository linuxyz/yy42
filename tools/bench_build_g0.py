"""Build an isolated C11 g0 benchmark executable from a g0-only source snapshot."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tarfile

p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--archive',type=Path,required=True)
p.add_argument('--output',type=Path,required=True)
p.add_argument('--ffi-include',type=Path,required=True)
p.add_argument('--stdlib',type=Path,required=True)
p.add_argument('--opt',choices=['2','3'],default='2')
p.add_argument('--lto',action='store_true')
p.add_argument('--profile',action='store_true')
p.add_argument('--cc',default='/usr/bin/gcc')
a=p.parse_args()
output=a.output.resolve();output.mkdir(parents=True,exist_ok=True)
source=output/'source';source.mkdir(exist_ok=True)
with tarfile.open(a.archive,'r:gz') as package:
 for member in package.getmembers():
  path=(source/member.name).resolve()
  if member.issym() or member.islnk() or source not in path.parents or not member.name.startswith('g0/'):
   raise ValueError('invalid source archive member')
 package.extractall(source)
flags=['-std=c11','-O'+a.opt,'-pedantic-errors','-Wall','-Wextra','-Wno-parentheses','-Wno-misleading-indentation',
       '-D_GNU_SOURCE','-D_FILE_OFFSET_BITS=64','-fPIC','-pthread','-I'+str(source/'g0/include'),'-I'+str(a.ffi_include.resolve())]
if a.profile:flags.append('-pg')
if a.lto:flags.append('-flto')
sources=sorted((source/'g0').rglob('*.c'))
command=[a.cc,*flags,*map(str,sources),'-lm','-ldl','-pthread','-o',str(output/'y1-g0')]
subprocess.run(command,check=True)
library=output/'lib'
if not library.exists():library.symlink_to(a.stdlib.resolve(),target_is_directory=True)
settings=dict(compiler=a.cc,compiler_version=subprocess.check_output([a.cc,'--version'],text=True).splitlines()[0],
              flags=flags,platform='linux',runtime_linkage='static',source_archive_sha256=hashlib.sha256(a.archive.read_bytes()).hexdigest())
(output/'compile-settings.json').write_text(json.dumps(settings,indent=2))
print(output/'y1-g0',flush=True)
