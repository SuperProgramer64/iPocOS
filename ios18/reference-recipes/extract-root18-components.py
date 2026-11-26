"""Extract verified Apple firmware volumes, then decrypt/mount read-only on the Mac.
No phone commands, partitions, existing iOS trees, or credentials are touched.
"""
from pathlib import Path
import hashlib,json,os,plistlib,shutil,subprocess,time,zipfile
root=Path(__file__).resolve().parents[1];meta=root/'notes/firmware-download.json';source=root/'downloads/iPhone15,3_18.6.2_22G100_Restore.ipsw';out=root/'downloads/22G100-root';out.mkdir(exist_ok=True)
def sha(p):
 h=hashlib.sha256()
 with p.open('rb')as f:
  for chunk in iter(lambda:f.read(8<<20),b''):h.update(chunk)
 return h.hexdigest()
def record(m):
 (root/'notes/root18-components.json').write_text(json.dumps(m,indent=2)+'\n')
while not source.exists():
 state=json.loads(meta.read_text())['state']
 if state in ('checksum_mismatch','size_mismatch'):raise RuntimeError(state)
 time.sleep(5)
m=json.loads(meta.read_text());assert source.stat().st_size==m['size'] and sha(source)==m['sha256'];print('Full IPSW checksum verified; extracting three filesystem components',flush=True)
report={'source':str(source),'source_sha256':m['sha256'],'state':'extracting','volumes':[]};record(report)
with zipfile.ZipFile(source)as z:
 mf=plistlib.loads(z.read('BuildManifest.plist'));assert mf['ProductVersion']=='18.6.2' and mf['ProductBuildVersion']=='22G100'
 identity=next(i for i in mf['BuildIdentities']if i.get('Info',{}).get('DeviceClass','').lower()=='d74ap')
 for key,tag in [('Cryptex1,AppOS','appos'),('Cryptex1,SystemOS','sysos'),('OS','os')]:
  name=identity['Manifest'][key]['Info']['Path'];info=z.getinfo(name);assert '/'not in name and info.file_size<12<<30
  target=out/name
  if not target.exists():
   assert shutil.disk_usage(out).free>info.file_size+(35<<30)
   tmp=target.with_suffix(target.suffix+'.extracting');assert not tmp.exists()
   with z.open(name)as src,tmp.open('xb')as dst:shutil.copyfileobj(src,dst,8<<20)
   assert tmp.stat().st_size==info.file_size;os.replace(tmp,target)
  plain=target
  if name.endswith('.aea'):
   plain=out/name[:-4]
   if not plain.exists():
    with (root/f'logs/decrypt-root18-{tag}.log').open('wb')as log:subprocess.run([str(root/'tools/ipsw/ipsw'),'fw','aea',str(target),'-o',str(out)],stdout=log,stderr=subprocess.STDOUT,check=True)
   assert plain.exists()
  mount=root/f'mounts/root18-{tag}';mount.mkdir(exist_ok=True)
  if not os.path.ismount(mount):
   r=subprocess.run(['hdiutil','attach','-plist','-readonly','-nobrowse','-noverify','-mountpoint',str(mount),'-imagekey','diskimage-class=CRawDiskImage',str(plain)],capture_output=True,check=True)
   (root/f'logs/root18-{tag}-mount.plist').write_bytes(r.stdout)
  report['volumes'].append({'key':key,'member':name,'crc32':f'{info.CRC:08x}','sha256':sha(target),'plain_image':str(plain),'mount_readonly':str(mount)});record(report);print(f'{tag}: extracted, decrypted if needed, mounted read-only',flush=True)
report['state']='three_verified_volumes_mounted_readonly';record(report);print(report['state'],flush=True)
