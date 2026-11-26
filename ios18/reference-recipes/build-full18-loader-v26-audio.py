from pathlib import Path
import hashlib,json,subprocess,time
S=Path(__file__).resolve().parents[1];src=S/'source/loader/duchamp-loader-ios18-profile';work=S/'source/loader/build-full18-v26-audio';work.mkdir(exist_ok=True);out=S/'artifacts/loader-ios18-full-v26-audio.bin';assert not out.exists()
args=('debug=0x8 cpus=7 keepsyms=1 battery=2 usb=2 diag=0 rd=md0 wdt=-1 small_cores_after=0 fb_beam=0 serial=3 '
 f'epoch={int(time.time())} fb_scan=1 fbwidth=1290 fbheight=2796 fbscale=3 fbsubtype=2796 fbdpi=460 '
 'buttons=4 touchscreen=5 touch_coalesce=1 hakios_native_ui=1 mali=3 mali_steps=6 csf_transport=1 metal=2 metal_m2v=1 '
 'mtkhaptic=5 caenv=CA_DISABLE_PRECOMPILED_PIPELINES=1 mtk_cpufreq=2 csf_async=3 csf_seed=1 gpu_mark=1 csf_lazy_after=1 mtkbt=1 mtk_audio_acoustic_id=8007 '
 'hakiosarm64e=1 unentitled_ios_sim_launch=1 ignition_level=1 launchd_unsecure_cache=1 launchd_disable_all_timeouts=1')
defines={'XNU_UFS_BRINGUP':1,'XNU_CORES':7,'LOADER_WATCH':1,'XNU_FULL_SCREEN':1,'XNU_RUN_LIMIT_S':'0u','XNU_UFS_ROOT':1}
flags=['--target=aarch64-linux-gnu','-ffreestanding','-nostdlib','-fno-builtin','-fno-stack-protector','-fno-pic','-fno-pie','-mgeneral-regs-only','-mstrict-align','-Os','-Wall','-Wextra']+['-D'+k+'='+str(v)for k,v in defines.items()]+['-DXNU_BOOT_ARGS="'+args+'"']
with (S/'logs/build-full18-loader-v26-audio.log').open('w')as log:
 for name in ['start.S','duchamp_xnu.c']:subprocess.run(['clang',*flags,'-c',str(src/name),'-o',str(work/(name+'.o'))],cwd=src,stdout=log,stderr=subprocess.STDOUT,check=True)
 subprocess.run([str(Path.home()/'.local/zig-x86_64-macos-0.14.1/zig'),'ld.lld','-T',str(src/'link.ld'),'--build-id=none','--oformat','binary',str(work/'start.S.o'),str(work/'duchamp_xnu.c.o'),'-o',str(out)],stdout=log,stderr=subprocess.STDOUT,check=True)
assert out.stat().st_size<0x60000
(S/'notes/full18-loader-v26-audio.json').write_text(json.dumps({'loader':str(out),'sha256':hashlib.sha256(out.read_bytes()).hexdigest(),'boot_args':args,'identity':'D74AP/iPhone15,3/t8120','display':'1290x2796@3,460dpi, scaled by existing physical-panel driver','ufs_root':True,'table_offset':0x60000,'table_room':0x9fff0,'reserved_kernel_hole_guard_preserved':True,'watcher':'WFE with local Generic Timer event stream','first_bringup_run_limit_seconds':0,'old_quartzcore_metallib_override':False},indent=2)+'\n');print('Full18 D74 loader built and fits before the extent table')
