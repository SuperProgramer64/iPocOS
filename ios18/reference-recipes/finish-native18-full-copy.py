from pathlib import Path
from types import SimpleNamespace
import importlib.util,json,os,sys
S=Path(__file__).resolve().parents[1];ref=S/'source/bergamota-reference/tools/renegade';sys.path.insert(0,str(ref));spec=importlib.util.spec_from_file_location('finish_copy_reference',ref/'mkroot-full.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
r=json.loads((S/'notes/root18-components.json').read_text());dmgs={ {'OS':'os','Cryptex1,SystemOS':'sysos','Cryptex1,AppOS':'appos'}[v['key']]:v['plain_image']for v in r['volumes']};oldmount={v['plain_image']:v['mount_readonly']for v in r['volumes']};work=S/'staging/full-native18-build';image=S/'artifacts/system-ios18-native.hfs';mnt=S/'mounts/full-native18'
m.ROOT=str(S);m.W=str(work);m.JB_OWNERS=str(work/'unused-jb-owners.tsv');m.MIN_FREE=10<<30;m.EXCLUDE={}
# AppOS and SystemOS were completely copied before unsupported host F_PUNCHHOLE stopped the optional trim.
# Recover their original owner maps without recopying data. Only the newly-created HFS image is modified.
table={}
for key in ('appos','sysos'):
 dest=work/('owners-'+key);dest.mkdir(exist_ok=True)
 dev=m.rplat.attach_ipsw(dmgs[key],str(dest),owners=True)
 try:m.walk_owners(str(dest),table)
 finally:m.rplat.detach(dev,check=True)
m.write_map(table,str(work/'owners.tsv'))
original=m.rplat.attach_ipsw
seen=set()
def attach_no_duplicate(img,dest,owners=False):
 if img not in seen:
  if os.path.ismount(oldmount[img]):m.rplat.detach(oldmount[img],check=True)
  seen.add(img)
 return original(img,dest,owners=owners)
m.rplat.attach_ipsw=attach_no_duplicate
m.stage_copy(SimpleNamespace(skip_sources='appos,sysos',size='32g',delete_sources=False),str(image),str(mnt),dmgs)
report={'state':'native volumes copied; root mounted for adaptation; not phone-ready','image':str(image),'mount':str(mnt),'owners':str(work/'owners.tsv'),'instruction_rewriting':False,'phone_writes':False,'sources_preserved':True,'host_sparse_punch_supported':False};(S/'notes/native18-full-root.json').write_text(json.dumps(report,indent=2)+'\n');print(report['state'],flush=True)
