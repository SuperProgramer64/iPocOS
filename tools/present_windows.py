#!/usr/bin/env python3
"""Presentation windows, distinct from Metal command submission intervals.

Reports measured frame counts / elapsed time, never panel Hz or command rate.
Five-second windows cannot establish per-frame p95 or app launch latency.
Use timestamps to align later with explicit tour action markers.
"""
import argparse,json,re
from pathlib import Path
PATTERN=re.compile(r'\[\s*([\d.]+)\]: MiniIOMobileFramebuffer: (\d+) frames in (\d+) ms \(\d+ a second\), (\d+) us each in the driver, after (\d+) us waiting for the GPU')
def parse(text):
 return [dict(end_s=float(t),start_s=float(t)-int(ms)/1000,frames=int(n),duration_ms=int(ms),fps=int(n)*1000/int(ms),driver_us=int(d),gpu_wait_us=int(g)) for t,n,ms,d,g in PATTERN.findall(text) if int(ms)>0]
def summarize(rows):
 frames=sum(r['frames'] for r in rows);ms=sum(r['duration_ms'] for r in rows)
 return dict(windows=len(rows),frames=frames,seconds=ms/1000,fps=frames*1000/ms if ms else None,driver_us=sum(r['driver_us']*r['frames'] for r in rows)/frames if frames else None,gpu_wait_us=sum(r['gpu_wait_us']*r['frames'] for r in rows)/frames if frames else None)
def parse_actions(text):
 return [dict(start_s=int(us)/1000000,label=label) for us,label in re.findall(r'perf_action: (\d+) us ([^\r\n]+)',text)]
def action_summaries(rows,actions):
 result=[]
 for i,a in enumerate(actions):
  end=actions[i+1]['start_s'] if i+1<len(actions) else None
  contained=[r for r in rows if end is not None and r['start_s']>=a['start_s'] and r['end_s']<=end]
  result.append(dict(label=a['label'],start_s=a['start_s'],end_s=end,summary=summarize(contained)))
 return result
def main():
 p=argparse.ArgumentParser();p.add_argument('directory',type=Path);p.add_argument('--start',type=float,default=0);p.add_argument('--end',type=float,default=float('inf'));a=p.parse_args()
 console=(a.directory/'console-ramoops-0').read_bytes().decode('latin1')
 rows=parse(console)
 run=(a.directory/'run.log').read_bytes().decode('latin1') if (a.directory/'run.log').exists() else console
 actions=parse_actions(run)
 rows=[r for r in rows if r['start_s']>=a.start and r['end_s']<=a.end]
 print(json.dumps(dict(summary=summarize(rows),windows=rows,actions=action_summaries(rows,actions),limitations=['Recovered console may contain only the tail of the run.','Intervals include idle time; select the same action window for comparisons.','No per-frame percentiles or first-interactive app latency available from these aggregate lines.','GPU wait includes synchronization and is not shader execution time.']),indent=2))
if __name__=='__main__':main()
