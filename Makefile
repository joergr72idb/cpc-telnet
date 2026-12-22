# CPC TELNET - telnet client for the Amstrad/Schneider CPC with the M4 board, C with SDCC.
# Uses the CPC development kit (../development-kit-cpc-and-m4: SDCC, lib/cpc, lib/m4, iDSK,
# CPCSyntaxError); `make DEV=/path/to/kit` for another place.
#
#   make                          TELNET.BIN + telnet.dsk, default server 127.0.0.1:6502
#   make SERVER=192.168.1.10      the default for a real CPC (the server's LAN address; any other
#                                 host or port can be typed at the start)
#   make COLUMNS=80               80 columns (MODE 2) as the default instead of 40 (also asked)
#   make special                  TELNETSE.BIN + telnetse.dsk: the special edition - at the start
#                                 a screen with the memory the ROMs took, the ROMs 0-15 and the
#                                 M4 firmware; after a call how much stack was used
#   make sd                       copy TELNET.BIN onto the kit's emulated M4 SD card
#   make run                      the emulator in a window (then: RUN"TELNET")
#   make shot KEYS='...'          headless run with typed keys, screenshot in build/shot.png
#
# On the CPC: RUN"TELNET"

DEV     ?= $(abspath ../development-kit-cpc-and-m4)
# SDCC: Homebrew's on macOS, the one on PATH (apt) on Linux - as in the kit
SDCC    := $(if $(filter Darwin,$(shell uname -s)),$(shell brew --prefix sdcc 2>/dev/null)/bin/sdcc,$(shell command -v sdcc 2>/dev/null))
SDASZ80 := $(dir $(SDCC))sdasz80
IDSK    := $(DEV)/opt/idsk/iDSK
CPCSE   := $(DEV)/opt/cpcse

SERVER  ?= 127.0.0.1
PORT    ?= 6502
COLUMNS ?= 40

CFLAGS  := -mz80 --opt-code-size -I $(DEV)/lib/cpc -I $(DEV)/lib/m4 \
           -DSERVER_HOST='"$(SERVER)"' -DSERVER_PORT=$(PORT) \
           -DSCREEN_COLS=$(COLUMNS)
LDFLAGS := -mz80 --no-std-crt0 --code-loc 0x4010 --data-loc 0
OBJ     := build

# headless test: frames before KEYS start, then KEYS (cpcse --keys: key names, r<N> = N frames)
FRAMES  ?= 300
KEYS    ?= Enter,r20,Enter,r1500

.PHONY: all special sd run shot clean

all: TELNET.BIN telnet.dsk

# the default server is compiled in: when it changes, delete what depends on it
SERVER_ID := $(SERVER) $(PORT) $(COLUMNS)
ifneq ($(shell cat $(OBJ)/server.txt 2>/dev/null),$(SERVER_ID))
$(shell mkdir -p $(OBJ) && echo "$(SERVER_ID)" > $(OBJ)/server.txt && rm -f $(OBJ)/telnet.rel TELNET.BIN telnet.dsk $(OBJ)/se/telnet.rel TELNETSE.BIN telnetse.dsk)
endif

$(OBJ)/crt0.rel: $(DEV)/lib/cpc/crt0.s | $(OBJ)
	$(SDASZ80) -o $@ $<

$(OBJ)/cpc.rel: $(DEV)/lib/cpc/cpc.c | $(OBJ)
	$(SDCC) $(CFLAGS) -c -o $@ $<

$(OBJ)/m4.rel: $(DEV)/lib/m4/m4.c | $(OBJ)
	$(SDCC) $(CFLAGS) -c -o $@ $<

$(OBJ)/telnet.rel: telnet.c $(OBJ)/server.txt | $(OBJ)
	$(SDCC) $(CFLAGS) -c -o $@ $<

# crt0 first: its JP at &4000 is the entry
TELNET.BIN: $(OBJ)/crt0.rel $(OBJ)/telnet.rel $(OBJ)/cpc.rel $(OBJ)/m4.rel
	$(SDCC) $(LDFLAGS) -o $(OBJ)/telnet.ihx $^
	python3 -I $(DEV)/tools/cpcbin.py $(OBJ)/telnet.ihx $@

telnet.dsk: TELNET.BIN
	rm -f $@
	$(IDSK) $@ -n > /dev/null
	$(IDSK) $@ -i TELNET.BIN > /dev/null

# the special edition: the same source with SPECIAL defined
special: TELNETSE.BIN telnetse.dsk

$(OBJ)/se/telnet.rel: telnet.c $(OBJ)/server.txt
	mkdir -p $(OBJ)/se
	$(SDCC) $(CFLAGS) -DSPECIAL -c -o $@ $<

TELNETSE.BIN: $(OBJ)/crt0.rel $(OBJ)/se/telnet.rel $(OBJ)/cpc.rel $(OBJ)/m4.rel
	$(SDCC) $(LDFLAGS) -o $(OBJ)/se/telnetse.ihx $^
	python3 -I $(DEV)/tools/cpcbin.py $(OBJ)/se/telnetse.ihx $@

telnetse.dsk: TELNETSE.BIN
	rm -f $@
	$(IDSK) $@ -n > /dev/null
	$(IDSK) $@ -i TELNETSE.BIN > /dev/null

sd: TELNET.BIN
	mkdir -p $(DEV)/m4sd
	cp TELNET.BIN $(DEV)/m4sd/

# the kit's emulator settings (M4 on, SD card = the kit's m4sd/) - CPCSE_HOME keeps them in the kit
run: sd
	$(MAKE) -C $(DEV) build/cpcse-home/cpcse.ini
	cd $(CPCSE) && CPCSE_HOME=$(DEV)/build/cpcse-home ./cpcse --roms $(CPCSE)/roms

# headless (the shot mode finds its ROMs only in the current folder, hence the cd)
shot: sd | $(OBJ)
	cd $(CPCSE) && CPCSE_HOME=$(DEV)/build/cpcse-home ./cpcse --shot $(CURDIR)/$(OBJ)/shot.bmp \
	  --model cpc6128 --m4 $(DEV)/m4sd --type 'RUN"TELNET"\n' --frames $(FRAMES) --keys '$(KEYS)' \
	  > $(CURDIR)/$(OBJ)/shot.log 2>&1
	$(if $(filter Darwin,$(shell uname -s)),sips -s format png $(OBJ)/shot.bmp --out $(OBJ)/shot.png > /dev/null,python3 -I $(DEV)/tools/bmp2png.py $(OBJ)/shot.bmp $(OBJ)/shot.png)
	@echo "screenshot: $(OBJ)/shot.png"

$(OBJ):
	mkdir -p $@

clean:
	rm -rf $(OBJ) TELNET.BIN telnet.dsk TELNETSE.BIN telnetse.dsk
