"""Mac-only first stage: merge verified native iOS18 volumes into a NEW sparse HFSX image.
No PAC/code rewrite, phone access, userdata flash, jailbreak, or old var migration.
"""
from pathlib import Path
from types import SimpleNamespace
import importlib.util,json,os,sys,time
S=Path(__file__).resolve().parents[1];ref=S/'source/bergamota-reference/tools/renegade';sys.path.insert(0,str(ref));spec=importlib.util.spec_from_file_location('rootcopy_reference',ref/'mkroot-full.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
metadata=S/'notes/root18-components.json'
while not metadata.exists()or json.loads(metadata.read_text()).get('state')!='three_verified_volumes_mounted_readonly':time.sleep(5)
r=json.loads(metadata.read_text());dmgs={ {'OS':'os','Cryptex1,SystemOS':'sysos','Cryptex1,AppOS':'appos'}[v['key']]:v['plain_image']for v in r['volumes']}
image=S/'artifacts/system-ios18-native.hfs';assert not image.exists()
work=S/'staging/full-native18-build';work.mkdir(exist_ok=True);mnt=S/'mounts/full-native18';mnt.mkdir(exist_ok=True)
m.ROOT=str(S);m.W=str(work);m.JB_OWNERS=str(work/'unused-jb-owners.tsv');m.MIN_FREE=15<<30
# Preserve all firmware content at this stage, except debug-only cache symbols which stage_copy prunes explicitly.
m.EXCLUDE={}
a=SimpleNamespace(skip_sources='',size='32g',delete_sources=False)
m.stage_copy(a,str(image),str(mnt),dmgs)
report={'state':'native volumes copied; root mounted for adaptation; not phone-ready','image':str(image),'mount':str(mnt),'owners':str(work/'owners.tsv'),'instruction_rewriting':False,'phone_writes':False,'sources_preserved':True};(S/'notes/native18-full-root.json').write_text(json.dumps(report,indent=2)+'\n');print(report['state'],flush=True)
