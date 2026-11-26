#!/usr/bin/env python3
"""Parse and summarize a HakiOS phone log directory (run.log + console-ramoops-0)."""
import pathlib
import re
import sys

M2V = r"metal2vulkan:\s+(?:frames\s+|cache\s+|textures\s+|pass\s+|memory\s+|rt\s+|host\s+|remaps\s+)?"
SECTIONS = [
    ("RUN_LOG & CACHE SETUP", re.compile(r"(!run_log:|run_log:|HakiosMetal: shader cache|HakiosMetal: telemetry|mem_bw_test)")),
    ("SHADER & PIPELINE CACHE (SC / V vkpipe / cache hits)", re.compile(M2V + r"(SCb?\s|V\s|cache hits)")),
    ("FRAME ATTRIBUTION (FA0..FA3)", re.compile(M2V + r"FA[0-3]\b")),
    ("STAGE & FRAME TIMING (T / G / H / J)", re.compile(M2V + r"(T\s|G\s|H\s|J\s)")),
    ("RENDER TARGETS, PASS SHAPES & DESCRIPTOR FLUSHES (rt / ps / PS / DF / WC)", re.compile(r"(metal2vulkan:\s+rt\s|metal2vulkan:\s+ps\s|" + M2V + r"(PS\s|DF\s|WC\d*\b))")),
    ("MEMORY, REMAPS & TEXTURE COPIES (MEM / MA / L / N / W / Wb / SR / P / K / E)", re.compile(M2V + r"(MEM\s|MA\b|L\s|N\s|W\s|Wb\s|SR\s|P[01]b?\b|[KE]\d+\b)|pitched image refused")),
    ("MALI CSF, GPU HARDWARE & CACHE CLEANING (malicsf / HakiosCSF)", re.compile(r"(malicsf:|HakiosCSF:)")),
    ("FRAMEBUFFER & SWAPWAIT (MiniIOMobileFramebuffer)", re.compile(r"MiniIOMobileFramebuffer:")),
    ("CPU TOP & GPU STAMPS", re.compile(r"(cpu_top|gpu_stamps)")),
    ("WARNINGS, FAULTS & ERRORS", re.compile(r"(panic|fault|userabort|corrupt|GPU_FAULT|CS_FAULT|rd-fail|wfail)", re.IGNORECASE)),
]


def find_latest_log_dir(base: pathlib.Path) -> pathlib.Path:
    dirs = sorted([d for d in base.iterdir() if d.is_dir() and d.name[0].isdigit()])
    if not dirs:
        raise SystemExit(f"No log directories found in {base}")
    return dirs[-1]


def load_lines(log_dir: pathlib.Path):
    run_log = log_dir / "run.log"
    ramoops = log_dir / "console-ramoops-0"
    sources = []
    lines = []
    for p in (run_log, ramoops):
        if p.exists() and p.stat().st_size > 0:
            sources.append(p.name)
            text = p.read_bytes().decode("utf-8", errors="replace").replace("\x00", "")
            lines.extend(text.splitlines())
    if not sources:
        raise SystemExit(f"Neither run.log nor console-ramoops-0 found in {log_dir}")
    return "+".join(sources), lines


def main():
    base = pathlib.Path(__file__).resolve().parent.parent / "private" / "phone-logs"
    target = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else find_latest_log_dir(base)
    if target.is_file():
        log_dir = target.parent
    else:
        log_dir = target

    source, lines = load_lines(log_dir)
    print(f"=== Log Directory: {log_dir.name} ===")
    for name in ("run.log", "console-ramoops-0", "dmesg-ramoops-0", "pstore.tar.gz"):
        p = log_dir / name
        if p.exists():
            print(f"  {name}: {p.stat().st_size:,} bytes")
    print(f"Active sources: {source} ({len(lines):,} lines)\n")

    for title, pattern in SECTIONS:
        matches = [line for line in lines if pattern.search(line)]
        print(f"--- {title} ({len(matches)} lines) ---")
        if matches:
            # Show up to last 40 lines for periodic telemetry so latest snapshot is visible
            shown = matches[-40:] if len(matches) > 40 else matches
            if len(matches) > 40:
                print(f"  ... ({len(matches) - 40} earlier lines omitted, showing latest 40) ...")
            for m in shown:
                print(" ", m)
        else:
            print("  (none)")
        print()


if __name__ == "__main__":
    main()
