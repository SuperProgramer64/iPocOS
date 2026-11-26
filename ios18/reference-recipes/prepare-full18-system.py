from pathlib import Path
import hashlib,json,os,plistlib,shutil,stat,subprocess,time,unicodedata
S=Path(__file__).resolve().parents[1];K=Path('/path/to/hakios-xnu-kernel');P=Path('/path/to/duchamp-project');root=S/'mounts/full-native18';overlay=S/'staging/full18-boot-overlay';status=S/'notes/native18-full-root.json'
while not status.exists():time.sleep(5)
assert json.loads(status.read_text())['state'].startswith('native volumes copied')
assert plistlib.loads((root/'System/Library/CoreServices/SystemVersion.plist').read_bytes())['ProductVersion']=='18.6.2'
assert not (root/'sbin/launchd.darwin').exists()
owners={}
for line in (S/'staging/full-native18-build/owners.tsv').read_text().splitlines():
 name,u,g,mode=line.split('\t');owners[name]=(int(u),int(g))
def uid(path):return owners.get(unicodedata.normalize('NFD',path),(0,0))
def move_owner(old,new):
 for name in list(owners):
  if name==old or name.startswith(old+'/'):owners[new+name[len(old):]]=owners[name]
# Stage default apps at native /Applications paths, retaining their contents/signatures.
apps=root/'Applications';apps.mkdir(exist_ok=True);staged=root/'private/var/staged_system_apps';moved=[]
if staged.exists():
 for app in sorted(staged.glob('*.app')):
  if not (apps/app.name).exists():app.rename(apps/app.name);move_owner('private/var/staged_system_apps/'+app.name,'Applications/'+app.name);moved.append(app.name)
# Use the native18 job cache, not the diagnostic restore job list.
p=root/'System/Library/xpc/launchd.plist';raw=p.read_bytes();(S/'notes/launchd18-full-original.plist').write_bytes(raw);cache=plistlib.loads(raw);panic_flags=0;removed=[]
for section in cache.values():
 if not isinstance(section,dict):continue
 for key,job in list(section.items()):
  if not isinstance(job,dict):continue
  if '_PanicOnCrash'in job:job['_PanicOnCrash']=False;panic_flags+=1
  if job.get('Label')in ('com.apple.CommCenter','com.apple.voicemail.vmd','com.apple.cryptexd'):
   removed.append(job.get('Label'));del section[key]
cc=root/'System/Library/LaunchDaemons/com.apple.CommCenter-noncellular.plist'
if cc.exists():
 job=plistlib.loads(cc.read_bytes());job.pop('_LimitLoadFromDeviceTree',None);job.pop('_PanicOnCrash',None);cache['LaunchDaemons']['/System/Library/LaunchDaemons/'+cc.name]=job
# Early diagnostic using the actual full18 IOSurface.framework, not the16 ABI.
probe=overlay/'bin/iosurface18-probe';sdk=K/'xnu-deps/theos-mac/sdks/iPhoneOS16.5.sdk'
subprocess.run(['clang','-target','arm64e-apple-ios16.5','-isysroot',str(sdk),'-Os',str(S/'tools/iosurface18-probe.c'),'-framework','CoreFoundation','-framework','IOSurface','-o',str(probe)],check=True)
subprocess.run(['codesign','-s','-','-i','org.hakios.surface18.probe',str(probe)],check=True)
job={'Label':'org.hakios.surface18.probe','ProgramArguments':['/redwood/bin/iosurface18-probe'],'RunAtLoad':True,'StandardOutPath':'/dev/console','StandardErrorPath':'/dev/console'}
(root/'System/Library/LaunchDaemons/org.hakios.surface18.probe.plist').write_bytes(plistlib.dumps(job));cache['LaunchDaemons']['/System/Library/LaunchDaemons/org.hakios.surface18.probe.plist']=job
p.write_bytes(plistlib.dumps(cache,fmt=plistlib.FMT_BINARY));p.chmod(0o644)
# Keep the stock18 Data template available read-only for the first persistent Data seed.
template=root/'usr/share/hakios18/var-template';template.parent.mkdir(parents=True,exist_ok=True);assert not template.exists();(root/'private/var').rename(template);(root/'private/var').mkdir();move_owner('private/var','usr/share/hakios18/var-template')
def pref(name,value):
 p=template/'mobile/Library/Preferences'/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(plistlib.dumps(value));p.chmod(0o644);owners[str(p.relative_to(root))]=(501,501)
pref('com.apple.migration.plist',{'LastSystemVersion':'22G100','DMUserDataDisposition':{'SyntheticDidUpgrade':False,'buildVersion':'22G100'}})
pref('com.apple.purplebuddy.plist',{'SetupDone':True,'SetupFinishedAllSteps':True,'SetupVersion':11,'daemonizeNeedsToRun':False})
pref('com.apple.springboard.plist',{'BKNoWatchdogs':True,'SBShowBatteryPercentage':True})
kb=template/'keybags/systembag.kb';kb.parent.mkdir(parents=True,exist_ok=True);kb.parent.chmod(0o700)
if not kb.exists():kb.write_bytes(plistlib.dumps({'KeyBagKeys':b'HAKIOS18'}));kb.chmod(0o600)
# Generate all directory, symlink and regular-file seeds with native18 uid/gid.
dirs={};links=[];files=[];seed_bytes=0
for folder,subdirs,names in os.walk(template,followlinks=False):
 for name in list(subdirs)+names:
  path=Path(folder)/name;rel=path.relative_to(template).as_posix()
  if rel=='staged_system_apps'or rel.startswith('staged_system_apps/'):continue
  st=path.lstat();u,g=uid(path.relative_to(root).as_posix());dest='/private/var/'+rel;mode=stat.S_IMODE(st.st_mode)
  if stat.S_ISDIR(st.st_mode):dirs[dest]=(mode,u,g)
  elif stat.S_ISLNK(st.st_mode):links.append('l\t'+os.readlink(path)+'\t'+dest)
  elif stat.S_ISREG(st.st_mode):files.append(f'f\t{mode:o}\t{u}\t{g}\t{dest}\t/usr/share/hakios18/var-template/{rel}');seed_bytes+=st.st_size
# Existing generic runtime directories, not any old file/account contents.
for line in (P/'private/claude-gpu-2026-11-14/root-gpu167/etc/var.skel').read_text().splitlines():
 fields=line.split('\t')
 if fields[0]=='d':dirs.setdefault(fields[4],tuple(map(lambda x:int(x,8),fields[1:2]))+tuple(map(int,fields[2:4])))
skel='\n'.join([f'd\t{m:o}\t{u}\t{g}\t{path}'for path,(m,u,g)in sorted(dirs.items())]+links+files)+'\n';assert len(skel.encode())<8*1024*1024-1;assert seed_bytes<6<<30
(overlay/'etc/var.skel').write_text(skel)
# Native launchd and dyld remain unchanged; the static stage0 mounts our small overlay.
(root/'sbin/launchd').rename(root/'sbin/launchd.darwin');move_owner('sbin/launchd','sbin/launchd.darwin');shutil.copy2(K/'userland/obj/stage0',root/'sbin/launchd');owners['sbin/launchd']=(0,0)
(root/'redwood').mkdir(exist_ok=True)
if not os.path.lexists(root/'fw'):(root/'fw').symlink_to('/redwood/fw')
# Manifest exports ownership while keeping the actual merged type/mode (cryptex symlink collisions stay directories).
manifest=S/'artifacts/full18-system.manifest'
with manifest.open('w')as out:
 for folder,subdirs,names in os.walk(root,followlinks=False):
  for name in list(subdirs)+names:
   path=Path(folder)/name;rel=path.relative_to(root).as_posix();st=path.lstat();u,g=uid(rel);tail='\t'+os.readlink(path)if stat.S_ISLNK(st.st_mode)else'';out.write(f'{st.st_mode:o}\t{u}\t{g}\t{rel}{tail}\n')
report={'state':'adapted; packaging immutable APFS and boot overlay','root':str(root),'staged_apps_moved':moved,'native_launchd_jobs':len(cache['LaunchDaemons']),'panic_on_crash_flags_disabled_for_bringup':panic_flags,'unavailable_hardware_jobs_removed':removed,'data_seed_bytes':seed_bytes,'data_seed_files':len(files),'var_skeleton_bytes':len(skel.encode()),'native_quartzcore_metallib':str(root/'System/Library/Frameworks/QuartzCore.framework/default.metallib'),'old_q_metallib_used':False,'old_ios16_data_migrated':False}
(S/'notes/full18-adaptation.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2),flush=True)
# Four compression workers, bounded prefetch. Keep dyld cache uncompressed for demand mapping.
subprocess.run(['python3',str(S/'tools/mkapfs-limited.py'),'-z','--plain','System/Library/Caches/com.apple.dyld','-o',str(S/'artifacts/system-ios18-full-v1.apfs'),'iOS18='+str(root)+',manifest='+str(manifest)],check=True)
subprocess.run(['python3',str(S/'tools/mkapfs-limited.py'),'-z','--plain','fw','-o',str(S/'artifacts/root-ios18-full-v1.apfs'),'redwood='+str(overlay)],check=True)
report['state']='full system and boot overlay packaged; validation pending';(S/'notes/full18-adaptation.json').write_text(json.dumps(report,indent=2)+'\n');print(report['state'],flush=True)
