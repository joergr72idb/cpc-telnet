# CPC TELNET

> **Made with AI:** most of this project was built together with Claude, Anthropic's AI assistant:
> much of the code, the documentation and the texts. The idea, the testing and the decisions about
> what goes in are mine. If you'd rather not spend your time on AI-assisted work, that's completely
> fine - thanks for stopping by!

A telnet client for the **Amstrad/Schneider CPC** with the **M4 board** (WiFi), written in C with
SDCC. Made to call the [Berlin Blues BBS](https://github.com/joergr72idb/atari-fujinet-berlin-blues-bbs) (an Atari XL
mailbox on port 6502), but it talks to any telnet server.

<img src="docs/images/cpc-login.png" width="49%" alt="CPC TELNET: the Berlin Blues BBS login screen on a Schneider CPC">
<img src="docs/images/cpc-menu.png" width="49%" alt="CPC TELNET: the Berlin Blues BBS main menu after a guest login">

<img src="docs/images/cpc-menu-80.png" width="49%" alt="CPC TELNET in 80 columns: the Berlin Blues BBS main menu, called as a PC">

*Calling the Berlin Blues BBS (its test instance) in the CPCSyntaxError emulator: login screen
and main menu after a guest login in 40 columns, and the main menu in 80 columns (called as PC/Mac).*

**On real hardware** (2026-12-06): a Schneider CPC 6128 with an M4 board (firmware 2.0.8), calling
the BBS's test instance in the LAN - connected, then the login screen:

<img src="docs/images/cpc6128-real-connect.jpg" width="49%" alt="CPC TELNET on a real Schneider CPC 6128: connected to the Berlin Blues BBS">
<img src="docs/images/cpc6128-real-login.jpg" width="49%" alt="CPC TELNET on a real Schneider CPC 6128: the Berlin Blues BBS login screen">

- 40 or 80 x 25 characters (MODE 1 or MODE 2, asked at the start), plain ASCII
- the common ANSI sequences: clear screen/line, cursor position and movement (colours are ignored)
- telnet option negotiation: the server may echo and suppress go-ahead, everything else is refused
- host name (via the M4's DNS) or IP address, and the port, are typed at the start
- the session can be written to a text file on the M4's SD card or a disc (COPY or CLR)

## Use

```
RUN"TELNET"
```

| | |
|---|---|
| Host, Port, Columns | RETURN keeps the value in `[ ]` (the defaults are compiled in, see below); Columns: 40 or 80 |
| RETURN | sends CR LF |
| DEL | sends backspace |
| cursor keys | send ANSI `ESC [ A`-`D` |
| ESC | hangs up |
| COPY or CLR | starts/stops writing the session to a file (see below) |

After the call: RETURN calls again, ESC quits.

**Writing the session to a file:** press COPY (or CLR), type a file name or RETURN for
`SESSION.TXT`. `[Capturing to ...]` confirms it; COPY/CLR again closes the file, and so does the end
of the call. The file goes where AMSDOS writes - the current drive, i.e. the M4's SD card when the
program was started from there (an existing file becomes `.BAK`). It holds the text as it appeared:
one line per line from the server with CR LF, deleted characters removed, no control codes.

**Berlin Blues BBS:** after "BITTE <RETURN> DRUECKEN" press RETURN, then **2** (= SCHNEIDER CPC)
in 40 columns, or **1** (= PC/MAC) in 80 columns - the BBS then sends 80-character lines.
Guests press RETURN at "Username".

## Build

Needs the CPC development kit
([development-kit-cpc-and-m4](https://github.com/joergr72idb/development-kit-cpc-and-m4)) next to
this folder, with its setup script run (`tools/setup-macos.sh` or `tools/setup-linux.sh`).
Another place: `make DEV=/path/to/kit`.

```sh
make                          # TELNET.BIN + telnet.dsk, default server 127.0.0.1:6502
make SERVER=192.168.1.10      # for a real CPC: the BBS computer's LAN address as default
make SERVER=bbs.example.org PORT=23
make COLUMNS=80               # 80 columns as the default answer
```

`127.0.0.1` is only right in the emulator (it reaches the computer the emulator runs on). On a real
CPC type the BBS computer's address at the start, or build it in with `SERVER=`.

**Real CPC:** copy `TELNET.BIN` onto the M4's SD card (or the web interface of the M4), or write
`telnet.dsk` to a disc. Then `RUN"TELNET"`.

**Special edition** (`make special`: `TELNETSE.BIN` + `telnetse.dsk`, then `RUN"TELNETSE"`): the
same client with a screen at the start that shows what is on the CPC - the memory the background
ROMs took (from the bottom and from the top), the ROMs 0-15 with their names and versions, and the
M4 firmware - and, after each call, how much of the 1K stack was used. For finding out why the
client misbehaves on one CPC and not on another: a photo of that screen says a lot.

**Fixed in 1.1 (2026-12-22):** started with `RUN"TELNET"`, version 1.0 let the background ROMs take
memory where its own stack was. A ROM that takes its workspace from the bottom of the free memory
(most take it from the top, like AMSDOS and the M4) then overwrote the stack: the connection
broke, the screen showed garbage, sometimes the CPC reset. Seen on a CPC 6128 with other ROMs;
reproduced in the emulator with a test ROM that takes 1280 bytes from the bottom (1.0 resets at
once, 1.1 calls normally).

## Emulator

The kit's CPCSyntaxError emulates the M4, including the network (through the computer it runs on).

```sh
make run                      # window; then RUN"TELNET"
make shot KEYS='Enter,r20,Enter,r1500'   # headless, screenshot in build/shot.png
```

`make shot` types `RUN"TELNET"`, waits `FRAMES` (300) frames, then taps `KEYS`: key names
(`Enter`, `Digit2`, `KeyA`, `Backspace`, `Escape`, ...) and `r<N>` = wait N frames.
The example above accepts host and port and shows what the server sends.

In the emulator COPY is the left Alt key - but only with "Arrow keys as joystick" switched off (it
is on by default, and then Alt, Ctrl and the cursor keys go to the joystick). CLR is the Delete
(Entf) key and always works. Capture files land in the kit's `m4sd/` folder.

## Tested (2026-11-15, emulator only)

CPCSyntaxError 0.16.0 on Ubuntu 26.04 against the Berlin Blues BBS test instance: login screen,
guest login, menus, help texts, DEL, logoff (the client notices the hang-up), writing the session
to a file (default and own name, stopped by hand and by the hang-up, after `RUN"TELNET"` and after
`LOAD` + `CALL &4000`), 80 columns called as PC/Mac (with the BBS's telnet negotiation and echo).
Telnet negotiation, ANSI sequences, tabs and line wrapping (40 and 80 columns, also on the last
line) against a local test server.

**Real hardware (2026-12-06):** a Schneider CPC 6128 with an M4 board (firmware 2.0.8) against the
BBS's test instance in the LAN, 40 columns: connect and login screen. It needs the development kit
from 8c12d10 on: older kits counted the real M4's answer to the connect command as a failure.

## Licence

MIT, see [LICENSE](LICENSE).
