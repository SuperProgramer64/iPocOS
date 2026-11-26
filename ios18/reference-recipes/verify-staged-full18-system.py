from pathlib import Path
import hashlib,importlib.util,json,subprocess
S=Path(__file__).resolve().parents[1];P=Path('/path/to/duchamp-project');v=json.loads((S/'notes/full18-validation.json').read_text());image=S/'artifacts/system-ios18-full-v1.apfs';expected=next(x for x in v['images']if x['path']==str(image));assert image.stat().st_size==expected['size']and image.stat().st_mtime_ns==expected['mtime_ns'];remote='/data/xnu-ios18/system18-v1.apfs';serial='YOUR_ADB_SERIAL'
spec=importlib.util.spec_from_file_location('full_extent_reference',P/'tools/duchamp_extents.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
def adb(*a,timeout=90):return subprocess.check_output(['adb','-P','5038','-s',serial,*a],text=True,timeout=timeout)
assert adb('get-state').strip()=='recovery'
size=int(adb('shell','stat -c %s '+remote).strip());assert size==expected['size'], (size,expected['size'])
assert adb('shell','sha256sum '+remote,timeout=300).split()[0]==expected['sha256']
print('Existing phone copy full SHA256 matches host; no retransmission',flush=True)
adb('push',str(P/'private/tools/fiemap'),'/tmp/fiemap');text=adb('shell','chmod 755 /tmp/fiemap; sync; /tmp/fiemap -p '+remote+' 2>&1');(S/'logs/full18-system-extents.log').write_text(text);rows=m.parse_rows(text);assert rows
with image.open('rb')as f:
 def block(at):f.seek(at);return f.read(4096)
 table=m.build_table(rows,block)
assert len(table)<=0xdfff0 and sum(x[2]for x in rows)==image.stat().st_size
assert m.parse_rows(adb('shell','/tmp/fiemap -a '+remote+' 2>&1'))==rows
out=S/'artifacts/full18-system-extents.bin';out.write_bytes(table);record={'state':'staged, SHA256 matched, extents pinned and rechecked','remote':remote,'sha256':expected['sha256'],'size':expected['size'],'extent_count':len(rows),'table_size':len(table),'table':str(out),'old_ios16_files_modified':False,'boot_partition_modified':False};(S/'notes/full18-phone-staging.json').write_text(json.dumps(record,indent=2)+'\n');print(json.dumps(record,indent=2),flush=True)
