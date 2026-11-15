# CLAUDE.md - CPC TELNET

Telnet client for the CPC + M4 (`telnet.c`), built with `../development-kit-cpc-and-m4` (read its
CLAUDE.md: crt0 first, `--code-loc 0x4010`, `RUN"X"` resets the firmware, CPCSE_HOME, ...).

- **Never connect to the live Berlin Blues BBS (port 6502) for tests.** Use its test instance:
  `cd ../blues-bbs && tools/emu.sh build/test/bbs.xex 900` (port 6503, own SD card), afterwards
  `tools/inst.sh test stop`. Its CLAUDE.md has the rules. Only one caller at a time.
- Testing: `make shot KEYS='Enter,r20,Digit6,Digit5,Digit0,Digit3,Enter,r1500,Enter,r800,Digit2,r2000,Enter,r2500'`
  = port 6503, RETURN, "2" (CPC), guest login -> main menu in `build/shot.png`. The headless emulator
  runs ~2x real time, so `r<N>` waits must cover the BBS's real-time delays.
- For screen details without the BBS: a small Python server on a spare port that sends fixed bytes
  (record the BBS's bytes with a Python socket client on 6503, replay them).
- **Line wrap:** the firmware moves a cursor that is past column 40 to the next line as soon as it
  draws the cursor (after every TXT OUTPUT while the cursor is on) - CR LF after a full line gave an
  empty line, and on the last line it scrolled at once. `put()` writes column 40 with the cursor off
  and sets it back to column 40 with TXT SET CURSOR; the next printable character wraps (VT100 style).
  Control code 31 alone does not help (the cursor is redrawn first).
- The BBS sends CPC callers ASCII with CR LF, `ESC[2J ESC[H` for clear screen, `\b \b` for
  backspace and echoes the keys itself (no local echo). No telnet options for CPC callers.
- `KM DISARM BREAK` makes ESC a normal key (&FC); cursor keys are &F0-&F3, DEL &7F.
- Emulator `--help` starts the emulator without CPCSE_HOME and writes ini files into the kit's
  `opt/cpcse` - don't, or delete them afterwards.
