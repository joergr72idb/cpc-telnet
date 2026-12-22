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
- **Capture file:** firmware CAS OUT OPEN/CHAR/CLOSE with a 2K buffer. `RUN"TELNET"` resets the
  firmware and leaves the background ROMs uninitialised: the CAS jumpblock is then the cassette's
  (&BC8C = `CF`, RST 1; with AMSDOS it is `DF`, RST 3) and the file went to tape ("Press REC and
  PLAY"). `init_roms()` runs KL ROM WALK (end of program .. &ABFF) only in that case - not after
  LOAD + CALL, where BASIC has set them up already. Checked with `cpcse --dumpram`.
  **The end of the program is the end of the stack** (`s__STACK + l__STACK`, crt0's last area),
  not `s__HEAP` (= the start of the stack): ROMs may take memory from the bottom too (firmware
  manual p.35, &BCCB). 1.0 had `s__HEAP`; a bottom-claiming ROM wrecked the stack (crash/reset on
  a friend's CPC 6128, 2026-12-22). Test: a 16K background ROM whose init takes &500 bytes from
  DE and fills them, in the emulator with `cpcse --xrom 10=/path/BOTTOM.ROM` (slot=file).
- **Special edition** (`make special`, `-DSPECIAL`, `TELNETSE.BIN`): ROM list, memory the ROMs
  took, M4 firmware at the start; stack painted with &A5, use shown after each call (195 of
  1024 bytes for a short BBS call).
- Headless `--keys` can't press COPY: AltLeft (COPY) goes to the joystick while joystick emulation
  is on, which is the default and can't be switched off headless. Hence CLR (`Delete`) as second key.
- The BBS test instance stops after the seconds given to `tools/emu.sh` (atari800 ends, FujiNet-PC
  keeps listening on 6503) - a call then gets no answer and is hung up. Give it enough time.
- 40/80 columns: `cols` (MODE 1/2, `make COLUMNS=`), asked after the port; a new mode clears the screen.
  80 columns at the BBS = caller type 1 (PC/Mac): 80-character lines, IAC WILL ECHO/SGA.
  Key for the columns answer in `make shot`: `...,Enter,r20,Digit8,Digit0,Enter,...` after the port.
- **Typing lag (checked 2026-11-15, left as it is by the user's choice):** the BBS echoes after 75-200 ms (it polls
  every 1/8 s, `POLL_TICKS` in blues-bbs/src/net.c; same for PC callers, measured live and on the test
  instance); the client adds 10-120 ms from tap to send. Fast typing therefore echoes in bursts - not a bug.
- Real-time tests without a window: `SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy CPCSE_HOME=<own dir> cpcse
  --roms ... --api=7001` (`dummy` exits at once), driven by `cpcse-ctl --port 7001 type|key|quit`. `key` goes
  through a queue at ~160 ms per key - typing faster than that measures the queue, not the client.
