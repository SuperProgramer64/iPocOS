from pathlib import Path
import hashlib,json,os,re,shutil,struct,subprocess,time
S=Path(__file__).resolve().parents[1];P=Path('/path/to/duchamp-project')
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
v=json.loads((S/'notes/full18-validation.json').read_text())
for item in v['images']:
 p=Path(item['path']);assert p.stat().st_size==item['size'] and p.stat().st_mtime_ns==item['mtime_ns']
assert json.loads((S/'notes/apfsck-full18-result.json').read_text())['exit']==0
st=json.loads((S/'notes/full18-phone-staging.json').read_text());assert st['state']=='staged, SHA256 matched, extents pinned and rechecked'
root=S/'artifacts/root-ios18-full-v27.apfs';table=S/'artifacts/full18-system-extents.bin';var=S/'artifacts/var18-v1-extents.bin';assert len(table.read_bytes())==st['table_size']
k=S/'artifacts/hakios-kernel-ios18-full-v26'
base_overlay = S / 'staging/full18-boot-overlay-v25'
overlay = S / 'staging/full18-boot-overlay-v27'
assert not root.exists()
if not overlay.exists():
    shutil.copytree(base_overlay, overlay, symlinks=True)
shutil.copy2(S/'tools/HakiosAudio18', overlay/'lib/HakiosAudio.driver/HakiosAudio')

def inventory(directory):
    return {str(p.relative_to(directory)): ('symlink', os.readlink(p)) if p.is_symlink() else
            ('file', sha(p)) for p in directory.rglob('*') if p.is_symlink() or p.is_file()}

previous, candidate = inventory(base_overlay), inventory(overlay)
changes = {key for key in previous.keys() | candidate.keys() if previous.get(key) != candidate.get(key)}
assert changes == {'lib/HakiosAudio.driver/HakiosAudio'}
subprocess.run(['python3', str(S/'tools/mkapfs-limited.py'), '-z', '--plain', 'fw', '-o', str(root),
                'redwood='+str(overlay)], check=True)
reader = '/path/to/hakios-xnu-kernel/apfs-work/apfs-tool'
for path in sorted(changes):
    assert subprocess.check_output([reader, 'cat', str(root), '/'+path]) == (overlay/path).read_bytes()
assert sha(k)=='6f32b3ea0f61cd741f4c40f6e3ebbd58e14bf1fab551d90115ad30f88ac0bba2'
assert not subprocess.check_output(['nm','-u',str(k)]).strip()
loader=S/'artifacts/loader-ios18-full-v27-final.bin';template=S/'artifacts/loader-ios18-full-v26-audio.bin';b=template.read_bytes();epoch=str(int(time.time())).encode();assert len(epoch)==10
b,n=re.subn(rb'epoch=\d{10}',b'epoch='+epoch,b);assert n==1;loader.write_bytes(b)
out=S/'artifacts/poco-ios18-full-v27.img';assert not out.exists()
md0=P/'duchamp-loader/ufs-md0-empty.bin';android=P/'private/poco-performance-2026-11-13/recovery-Image'
env=os.environ.copy();env.update(HAKIOS_KERNEL=str(k),HAKIOS_LOADER=str(loader))
subprocess.run(['python3',str(S/'tools/package-full18-boot.py'),str(out),str(md0),str(root),str(android),str(table),str(var)],env=env,check=True)
img=out.read_bytes();assert len(img)==67108864 and img[:8]==b'ANDROID!';size=struct.unpack_from('<I',img,8)[0]
blob=subprocess.check_output(['/usr/local/bin/lz4','-d','-c'],input=img[4096:4096+size]);md1at=0x1400000+((md0.stat().st_size+0x3fff)&~0x3fff)
for at,p in [(0x100000,k),(0x1400000,md0),(md1at,root),(0x60000,table)]:
 data=p.read_bytes();assert blob[at:at+len(data)]==data
magic,length,at=struct.unpack_from('<4sIQ',blob,0xffff0);assert magic==b'VTBL' and blob[at:at+length]==var.read_bytes()
m={'audio_probe':'On-demand native Settings system-sound and route reporting','battery_change':'Report the unavailable charge-limit backend without blocking Settings','wallpaper_change':'Preserve native paired Collections portal on the affected stock wallpapers','base':'v26','bluetooth_change':'Supply the missing optional H4 shutdown callback, preserving the native transport close','kernel_change':'Acoustic profile 8007 from v26','audio_change':'Report speaker latency and 512-frame scheduling safety margin','image':str(out),'image_sha256':sha(out),'kernel_sha256':sha(k),'loader_sha256':sha(loader),'root_overlay_sha256':sha(root),'system':st,'data':json.loads((S/'notes/var18-v1.json').read_text()),'expected_previous_boot_b_sha256':'7acf182b590089dd933b4a12cdd0d2384a9f992beb35ff3c8ad5febccad728dd','first_bringup_run_limit_seconds':0,'full_ui_verified':False,'flashed':False,'old_ios16_data_modified':False,'payload_roundtrip_verified':True,'created':time.time()}
(S/'artifacts/full18-v27-manifest.json').write_text(json.dumps(m,indent=2)+'\n');print('Full boot image packaged and decompressed payload verified',flush=True)
