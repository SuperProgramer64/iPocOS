from pathlib import Path
import hashlib,json,subprocess,tempfile,time
S=Path(__file__).resolve().parents[1];image=S/'artifacts/system-ios18-full-v1.apfs';remote='/data/xnu-ios18/system18-v1.apfs';part='/tmp/hakios-full18-transfer.part';block=256*1024*1024
v=json.loads((S/'notes/full18-validation.json').read_text());expected=next(x for x in v['images']if x['path']==str(image));assert image.stat().st_size==expected['size'] and image.stat().st_mtime_ns==expected['mtime_ns']
def adb(*args,timeout=120):return subprocess.check_output(['adb','-P','5038','-s','YOUR_ADB_SERIAL',*args],timeout=timeout,text=True)
assert adb('get-state').strip()=='recovery';adb('shell','test ! -e '+remote+' && touch '+remote)
records=[]
with tempfile.TemporaryDirectory(prefix='full18-transfer-',dir='/path/to/hakios-ios18-build') as td,image.open('rb') as f:
 chunk=Path(td)/'chunk.bin';offset=0
 while data:=f.read(block):
  chunk.write_bytes(data);h=hashlib.sha256(data).hexdigest();adb('push',str(chunk),part);assert adb('shell','sha256sum '+part).split()[0]==h
  result=adb('shell','cat '+part+' >> '+remote+' && sync && stat -c %s '+remote+' && rm '+part)
  offset+=len(data);assert int(result.strip())==offset
  records.append({'offset':offset,'sha256':h});(S/'notes/full18-chunk-copy-progress.json').write_text(json.dumps({'copied':offset,'total':expected['size'],'chunks':records},indent=2))
  print(f'Verified and synced {offset}/{expected["size"]} bytes ({100*offset/expected["size"]:.1f}%)',flush=True)
assert adb('shell','sha256sum '+remote,timeout=600).split()[0]==expected['sha256']
print('FULL PHONE SHA256 MATCHES',flush=True)
subprocess.run(['python3',str(S/'notes/verify-staged-full18-system.py')],check=True)
