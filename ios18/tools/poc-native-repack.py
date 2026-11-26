"""Repack the diagnostic dylinker path and preserve every instruction word.
Uses the inspected Renegade signer/dependency tool on private firmware copies.
No instruction rewriting is enabled in this native-PAuth diagnostic variant.
"""
from pathlib import Path
import sys,importlib.util
root=Path(__file__).resolve().parents[1]
ref=root/'source/bergamota-reference/tools/renegade'
sys.path.insert(0,str(ref))
spec=importlib.util.spec_from_file_location('native_repack_reference',ref/'pacstrip.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
original=m.process_slice
def preserve_code(buf,base,write,verbose,name,counts,fj_sites):
    return original(buf,base,False,verbose,name,counts,fj_sites)
m.process_slice=preserve_code
if __name__=='__main__':
    print('Native diagnostic mode: all instruction bytes retained; only dylinker/signature may change.',flush=True)
    m.main()
