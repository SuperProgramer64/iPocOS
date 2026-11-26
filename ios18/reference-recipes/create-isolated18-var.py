from pathlib import Path
import importlib.util,os,subprocess,sys,json
S=Path(__file__).resolve().parents[1];P=Path('/path/to/duchamp-project');os.environ['ADB_SERVER_SOCKET']='tcp:localhost:5038';sys.path.insert(0,str(P/'tools'))
spec=importlib.util.spec_from_file_location('isolated_var_reference',P/'tools/duchamp_var_volume.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
m.REMOTE='/data/xnu-ios18/var18-v1.hfs';m.ROOT=P
subprocess.run(['adb','-P','5038','shell','test ! -e '+m.REMOTE],check=True);(P/'private/var-volume').mkdir(exist_ok=True)
sys.argv=['create-isolated18-var','YOUR_ADB_SERIAL',str(S/'artifacts/var18-v1-extents.bin'),'--create','8'];m.main()
(S/'notes/var18-v1.json').write_text(json.dumps({'remote':m.REMOTE,'size_bytes':8<<30,'purpose':'new journaled iOS18 Data, no old iOS16 data migrated','table':str(S/'artifacts/var18-v1-extents.bin'),'initialized':'fresh HFS+, table marker verified'},indent=2)+'\n')
