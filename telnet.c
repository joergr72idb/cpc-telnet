/* CPC TELNET - a telnet client for the Amstrad/Schneider CPC with the M4 board.
 *
 * Made for the Berlin Blues BBS (answer "2=SCHNEIDER CPC"), but talks to any telnet server:
 * 40x25 text in MODE 1 or 80x25 in MODE 2 (asked at the start), plain ASCII, the common ANSI cursor/clear sequences, and telnet option
 * negotiation (the server may echo and suppress go-ahead, everything else is refused).
 *
 * Keys: RETURN sends CR LF, DEL sends BS, cursor keys send ANSI ESC [ A-D, ESC hangs up,
 * COPY or CLR starts/stops writing the session to a text file (disc or M4 SD card, via the
 * firmware). CLR too because emulators often put COPY on a PC key they use for the joystick.
 */
#include <stdio.h>
#include <string.h>
#include "cpc.h"
#include "m4.h"

#ifndef SERVER_HOST
#define SERVER_HOST "127.0.0.1"
#endif
#ifndef SERVER_PORT
#define SERVER_PORT 6502
#endif
#ifndef SCREEN_COLS
#define SCREEN_COLS 40
#endif
#define ROWS    25

/* telnet */
#define IAC     255
#define DONT    254
#define DO      253
#define WONT    252
#define WILL    251
#define SB      250
#define SE      240
#define OPT_ECHO 1
#define OPT_SGA  3

/* CPC keys (KM READ CHAR) */
#define K_ESC   0xFC
#define K_DEL   0x7F
#define K_UP    0xF0
#define K_DOWN  0xF1
#define K_LEFT  0xF2
#define K_RIGHT 0xF3
#define K_COPY  0xE0
#define K_CLR   0x10

#define CAP_DEFAULT "SESSION.TXT"

static char host[40] = SERVER_HOST;
static unsigned int port = SERVER_PORT;
static unsigned char cols = SCREEN_COLS;    /* 40 = MODE 1, 80 = MODE 2 */
static unsigned char ip[4];
static unsigned char sock;
static unsigned char buf[256];

/* memory layout, filled in by init_roms() */
static unsigned int stack_lo, stack_hi;     /* the program's stack: stack_lo .. stack_hi - 1 */
static unsigned char run_start;             /* 1 = RUN"TELNET": the ROMs were set up here */
static unsigned int rom_lo0;                /* what the ROMs were offered: rom_lo0 .. &ABFF */
static unsigned int rom_lo, rom_hi;         /* what was left after they took their memory */

/* ---- firmware ---------------------------------------------------------------------- */

static void out(unsigned char c) __naked __z88dk_fastcall
{
    (void)c;
    __asm
        ld      a, l
        jp      0xBB5A              ; TXT OUTPUT: control codes are obeyed
    __endasm;
}

/* KM READ CHAR: a key from the buffer, or 0 if none (does not wait) */
static unsigned char read_key(void) __naked
{
    __asm
        call    0xBB09
        jr      c, got
        xor     a
got:    ld      l, a
        ret
    __endasm;
}

/* RUN"TELNET" resets the firmware, and the background ROMs (AMSDOS, the M4) are not set up again:
   the CAS jumpblock is the cassette's then (&BC8C = RST 1, &CF) and a capture file would go to
   tape. Then KL ROM WALK starts them; they get the memory from the end of the program to &ABFF,
   like after a reset into BASIC. Not below &4000: the firmware reads there with the lower ROM
   switched in. The end of the program is the end of its stack (crt0's _STACK area, the last
   one): a ROM may take its workspace from the bottom as well as from the top (firmware manual,
   &BCCB KL ROM WALK: "may reserve memory by adjusting DE and HL"). Version 1.0 offered the
   memory from the start of the stack (s__HEAP): a ROM that takes memory from the bottom then
   overwrote the stack - broken connections, a garbled screen, resets (seen on a CPC 6128 with
   other ROMs than ours, 2026-12-22).
   After LOAD + CALL from BASIC the jumpblock is AMSDOS's (RST 3, &DF) and nothing is done. */
static void init_roms(void) __naked
{
    __asm
        ld      hl, #s__STACK
        ld      (_stack_lo), hl
        ld      de, #l__STACK
        add     hl, de
        ld      (_stack_hi), hl     ; the first byte after the stack = the end of the program
        ld      a, (0xBC8C)
        cp      #0xCF
        ret     nz
        ld      a, #1
        ld      (_run_start), a
        push    ix
        ex      de, hl              ; DE: the lowest address the ROMs may take
        ld      (_rom_lo0), de
        ld      hl, #0xABFF         ; HL: the highest
        call    0xBCCB              ; KL ROM WALK
        ld      (_rom_lo), de
        ld      (_rom_hi), hl
        pop     ix
        ret
    __endasm;
}

#ifdef SPECIAL
/* ---- special edition: what is on this CPC ------------------------------------------ */

static unsigned char sel_b, sel_c;

static void rom_select(unsigned char rom) __naked __z88dk_fastcall
{
    (void)rom;
    __asm
        ld      c, l
        call    0xB90F              ; KL ROM SELECT: upper ROM c at &C000
        ld      a, b
        ld      (_sel_b), a
        ld      a, c
        ld      (_sel_c), a
        ret
    __endasm;
}

static void rom_restore(void) __naked
{
    __asm
        ld      a, (_sel_b)
        ld      b, a
        ld      a, (_sel_c)
        ld      c, a
        jp      0xB90C              ; KL ROM RESTORE
    __endasm;
}

/* the upper ROMs 0-15: type (&C000), version (&C001-&C003), first name in the name table */
static void list_roms(void)
{
    static const char *const kind[3] = { "fg ", "bg ", "ext" };
    char name[13];
    unsigned char r, t, mark, ver, mod, i, c;
    const unsigned char *n;

    printf("ROM type name         version\n");
    for (r = 0; r < 16; ++r) {
        rom_select(r);
        t = *(volatile unsigned char *)0xC000;
        mark = *(volatile unsigned char *)0xC001;
        ver = *(volatile unsigned char *)0xC002;
        mod = *(volatile unsigned char *)0xC003;
        n = (const unsigned char *)(*(volatile unsigned char *)0xC004
                                    | (*(volatile unsigned char *)0xC005 << 8));
        name[0] = 0;
        if (t <= 2 && n >= (const unsigned char *)0xC000) {
            for (i = 0; i < 12; ++i) {
                c = n[i];
                name[i] = c & 0x7F;
                if (c & 0x80 || !c) {
                    if (!c)
                        name[i] = 0;
                    ++i;
                    break;
                }
            }
            name[i] = 0;
        }
        rom_restore();
        /* a slot without a ROM shows BASIC (type &80) or nothing (&FF) */
        if (r == 0 || t <= 2)
            printf("%2u  %s  %-12s %u.%u.%u\n", r, t <= 2 ? kind[t] : "   ",
                   t <= 2 ? name : (t == 0x80 ? "BASIC" : "?"), mark, ver, mod);
    }
}

/* the part of the stack below the caller is filled with &A5; stack_used() counts what is gone */
static void paint_stack(void)
{
    unsigned char here;
    unsigned char *p = (unsigned char *)stack_lo + 2;   /* crt0_sp comes first */

    while (p < &here - 64)
        *p++ = 0xA5;
}

static unsigned int stack_used(void)
{
    const unsigned char *p = (const unsigned char *)stack_lo + 2;

    while (p < (const unsigned char *)stack_hi && *p == 0xA5)
        ++p;
    return stack_hi - (unsigned int)p;
}

static void diagnostics(void)
{
    char v[40];

    printf("Program &4000-&%04X, stack &%04X-&%04X\n", stack_lo - 1, stack_lo, stack_hi - 1);
    if (run_start) {
        printf("Started with RUN: ROMs set up here.\n");
        printf("Offered to the ROMs: &%04X-&ABFF\n", rom_lo0);
        printf("Left after them:     &%04X-&%04X\n", rom_lo, rom_hi);
        printf("Taken from the bottom: %u bytes\n", rom_lo - rom_lo0);
        printf("Taken from the top:    %u bytes\n", 0xABFF - rom_hi);
        if (rom_lo != rom_lo0)
            printf("A ROM took memory from the bottom:\nin TELNET 1.0 that was the stack!\n");
    } else
        printf("Started with CALL: BASIC had set up\nthe ROMs.\n");
    printf("\n");
    list_roms();
    m4_version(v, sizeof v);
    printf("\nM4 firmware: %s\n", v);
}
#endif

static void set_mode(unsigned char mode) __naked __z88dk_fastcall
{
    (void)mode;
    __asm
        push    hl
        call    0xBB48              ; KM DISARM BREAK: ESC is a normal key (&FC)
        pop     hl
        ld      a, l
        call    0xBC0E              ; SCR SET MODE: 1 = 40, 2 = 80 columns; clears the screen
        call    0xBB7B              ; TXT CUR ENABLE
        jp      0xBB81              ; TXT CUR ON
    __endasm;
}

static void setup_screen(void)
{
    set_mode(cols == 80 ? 2 : 1);
}

/* TXT GET CURSOR: column in the high byte, row in the low byte, both from 1 */
static unsigned int get_cursor(void) __naked
{
    __asm
        call    0xBB78
        ex      de, hl              ; both SDCC calling conventions: DE and HL
        ld      h, d
        ld      l, e
        ret
    __endasm;
}

static void cursor_off(void) __naked
{
    __asm
        jp      0xBB7E              ; TXT CUR DISABLE
    __endasm;
}

static void cursor_on(void) __naked
{
    __asm
        jp      0xBB7B              ; TXT CUR ENABLE
    __endasm;
}

/* TXT SET CURSOR (column high, row low) */
static void set_cursor(unsigned int colrow) __naked __z88dk_fastcall
{
    (void)colrow;
    __asm
        jp      0xBB75
    __endasm;
}

static void locate(unsigned char col, unsigned char row)
{
    if (col < 1) col = 1;
    if (col > cols) col = cols;
    if (row < 1) row = 1;
    if (row > ROWS) row = ROWS;
    set_cursor((col << 8) | row);
}

/* ---- input line (host, port) --------------------------------------------------------- */

static void read_line(char *s, unsigned char max)
{
    unsigned char n = 0, k;

    for (;;) {
        k = cpc_getkey();
        if (k == 13)
            break;
        if (k == K_DEL) {
            if (n) {
                --n;
                cpc_print("\010 \010");
            }
        } else if (k >= 32 && k < 127 && n + 1 < max) {
            s[n++] = k;
            putchar(k);
        }
    }
    s[n] = 0;
    putchar('\n');
}

/* "a.b.c.d" -> ip; 0 = ok */
static unsigned char parse_ip(const char *s)
{
    unsigned char i;
    unsigned int v;

    for (i = 0; i < 4; ++i) {
        if (*s < '0' || *s > '9')
            return 1;
        v = 0;
        while (*s >= '0' && *s <= '9') {
            v = v * 10 + (*s++ - '0');
            if (v > 255)
                return 1;
        }
        ip[i] = v;
        if (i < 3 && *s++ != '.')
            return 1;
    }
    return *s != 0;
}

static unsigned char wrap;          /* a character went into the last column: wrap before the next one */

/* ---- capture to a file -------------------------------------------------------------- */

/* The session goes into an ASCII file through the firmware (CAS OUT OPEN/CHAR/CLOSE), so it lands
   wherever AMSDOS writes: the M4's SD card, or a disc. As seen on screen: one line per server line
   (CR LF), backspaced characters removed, no telnet or ANSI codes. */

static unsigned char cas_buf[2048];     /* AMSDOS's 2K file buffer */
static char cap_name[13] = CAP_DEFAULT;
static unsigned char cap_name_len;
static unsigned char capturing;
static unsigned char cap_line[255];     /* the current line, written at its end */
static unsigned char cap_len;
static unsigned int cap_lines;

/* 1 = ok. The firmware calls may change IX, which SDCC keeps its frame in. */
static unsigned char cas_out_open(void) __naked
{
    __asm
        push    ix
        ld      hl, #_cap_name
        ld      a, (_cap_name_len)
        ld      b, a
        ld      de, #_cas_buf
        call    0xBC8C              ; CAS OUT OPEN: carry = ok
        pop     ix
        ld      a, #0
        jr      nc, open_done
        inc     a
open_done:
        ld      l, a
        ret
    __endasm;
}

static unsigned char cas_out_char(unsigned char c) __naked __z88dk_fastcall
{
    (void)c;
    __asm
        push    ix
        ld      a, l
        call    0xBC95              ; CAS OUT CHAR: carry = ok
        pop     ix
        ld      a, #0
        jr      nc, char_done
        inc     a
char_done:
        ld      l, a
        ret
    __endasm;
}

static unsigned char cas_out_close(void) __naked
{
    __asm
        push    ix
        call    0xBC8F              ; CAS OUT CLOSE: carry = ok
        pop     ix
        ld      a, #0
        jr      nc, close_done
        inc     a
close_done:
        ld      l, a
        ret
    __endasm;
}

/* own line on screen for local messages */
static void local_line(void)
{
    wrap = 0;
    if ((get_cursor() >> 8) != 1)
        putchar('\n');
}

static void cap_flush(unsigned char newline)
{
    unsigned char i, ok = 1;

    for (i = 0; i < cap_len && ok; ++i)
        ok = cas_out_char(cap_line[i]);
    if (newline && ok) {
        ok = cas_out_char(13) && cas_out_char(10);
        ++cap_lines;
    }
    cap_len = 0;
    if (!ok) {
        capturing = 0;
        cas_out_close();
        local_line();
        printf("[Capture: write error - %s closed]\n", cap_name);
    }
}

static void cap_char(unsigned char c)
{
    if (!capturing)
        return;
    if (c == 10) {
        cap_flush(1);
    } else if (c == 8) {
        if (cap_len)
            --cap_len;
    } else if (c == 9) {
        do
            cap_char(' ');
        while (cap_len & 7);
    } else if (c >= 32 && c < 127) {
        if (cap_len == sizeof cap_line)
            cap_flush(0);
        cap_line[cap_len++] = c;
    }                               /* CR and the rest: not written */
}

static void cap_start(void)
{
    char s[13];
    unsigned char i;

    local_line();
    printf("[Capture to file [%s]: ", cap_name);
    read_line(s, sizeof s);
    if (s[0]) {
        for (i = 0; s[i]; ++i)
            cap_name[i] = (s[i] >= 'a' && s[i] <= 'z') ? s[i] - 32 : s[i];
        cap_name[i] = 0;
    }
    cap_name_len = strlen(cap_name);
    cap_len = 0;
    cap_lines = 0;
    if (cas_out_open()) {
        capturing = 1;
        printf("[Capturing to %s - COPY/CLR stops]\n", cap_name);
    } else {
        printf("[Cannot open %s]\n", cap_name);
    }
}

static void cap_stop(void)
{
    if (cap_len)
        cap_flush(1);
    if (!capturing)                 /* a write error closed it already */
        return;
    capturing = 0;
    local_line();
    if (cas_out_close())
        printf("[Capture closed: %s, %u lines]\n", cap_name, cap_lines);
    else
        printf("[Capture: error closing %s]\n", cap_name);
}

/* ---- terminal ---------------------------------------------------------------------- */

enum { S_TEXT, S_ESC, S_CSI, S_IAC, S_OPT, S_SB, S_SB_IAC };

static unsigned char state = S_TEXT;
static unsigned char iac_cmd;
static unsigned char par[4], npar;

static void send(const void *p, unsigned int n)
{
    m4_send(sock, p, n);
}

static void negotiate(unsigned char cmd, unsigned char opt)
{
    unsigned char r[3];

    r[0] = IAC;
    if (cmd == WILL)                /* the server offers: only echo and SGA are welcome */
        r[1] = (opt == OPT_ECHO || opt == OPT_SGA) ? DO : DONT;
    else if (cmd == DO)             /* the server asks us: we do no options */
        r[1] = WONT;
    else
        return;                     /* WONT/DONT: nothing to answer */
    r[2] = opt;
    send(r, 3);
}

/* Printable character. After the last column (40 or 80) the cursor is outside the window, and the
   firmware moves it to the next line as soon as it draws the cursor (after every output while it
   is on) - so CR LF after a full line gave an empty line, and on the last line the screen scrolled
   at once. Instead (like a VT100): the last column is written with the cursor off, the cursor goes
   back to that column, and only the next printable character wraps. */
static void put(unsigned char c)
{
    unsigned int cur;

    if (wrap) {
        wrap = 0;
        out(13);
        out(10);
    }
    cur = get_cursor();
    if ((cur >> 8) != cols) {
        out(c);
        return;
    }
    cursor_off();
    out(c);
    set_cursor(cur);
    cursor_on();
    wrap = 1;
}

static void csi(unsigned char final)
{
    unsigned int cur = get_cursor();
    unsigned char col = cur >> 8, row = cur & 0xFF;
    unsigned char n = par[0] ? par[0] : 1;

    switch (final) {
    case 'H':                       /* cursor to row;col */
    case 'f':
        locate(npar > 1 && par[1] ? par[1] : 1, par[0] ? par[0] : 1);
        break;
    case 'A': locate(col, row > n ? row - n : 1); break;
    case 'B': locate(col, row + n); break;
    case 'C': locate(col + n, row); break;
    case 'D': locate(col > n ? col - n : 1, row); break;
    case 'J':
        if (par[0] == 2) {          /* whole screen; the cursor stays where it is */
            if (cap_len)
                cap_flush(1);       /* the file keeps what was on screen */
            out(12);
            locate(col, row);
        } else if (par[0] == 1) {
            out(19);                /* start of the window to the cursor */
        } else {
            out(20);                /* cursor to the end of the window */
        }
        break;
    case 'K':
        if (par[0] == 1)
            out(17);                /* start of the line to the cursor */
        else if (par[0] == 2) {
            out(17);
            out(18);
        } else
            out(18);                /* cursor to the end of the line */
        break;
    default:                        /* colours (m) and everything else: ignored */
        break;
    }
}

static void tab(void)
{
    unsigned char col = get_cursor() >> 8;

    locate(((col - 1) / 8 + 1) * 8 + 1, get_cursor() & 0xFF);
}

static void show(unsigned char c)
{
    switch (state) {
    case S_TEXT:
        if (c != IAC && c != 27 && (c < 32 || c >= 127))
            wrap = 0;               /* any control code ends a pending wrap */
        if (c != IAC && c != 27)
            cap_char(c);
        if (c == IAC)
            state = S_IAC;
        else if (c == 27)
            state = S_ESC;
        else if (c >= 32 && c < 127)
            put(c);
        else if (c == 13 || c == 10 || c == 8 || c == 7)
            out(c);                 /* CR, LF, backspace, bell: same meaning on the CPC */
        else if (c == 12)
            out(12);                /* form feed: clear screen */
        else if (c == 9)
            tab();
        /* other control codes would take CPC parameter bytes - dropped */
        break;
    case S_ESC:
        if (c == '[') {
            memset(par, 0, sizeof par);
            npar = 0;
            state = S_CSI;
        } else
            state = S_TEXT;         /* ESC + one byte: ignored */
        break;
    case S_CSI:
        if (c >= '0' && c <= '9') {
            if (npar == 0)
                npar = 1;
            if (npar <= sizeof par)
                par[npar - 1] = par[npar - 1] * 10 + (c - '0');
        } else if (c == ';') {
            if (npar == 0)
                npar = 1;
            ++npar;
        } else if (c >= 0x40 && c <= 0x7E) {
            wrap = 0;
            csi(c);
            state = S_TEXT;
        } else if (c < 0x20 || c > 0x3F)
            state = S_TEXT;         /* not a CSI sequence after all */
        break;
    case S_IAC:
        if (c == IAC) {             /* a literal 255: not ASCII, dropped */
            state = S_TEXT;
        } else if (c >= WILL) {
            iac_cmd = c;
            state = S_OPT;
        } else if (c == SB) {
            state = S_SB;
        } else
            state = S_TEXT;         /* NOP, GA, ...: ignored */
        break;
    case S_OPT:
        negotiate(iac_cmd, c);
        state = S_TEXT;
        break;
    case S_SB:
        if (c == IAC)
            state = S_SB_IAC;
        break;
    case S_SB_IAC:
        state = c == SE ? S_TEXT : S_SB;
        break;
    }
}

static void session(void)
{
    static const char cr_lf[2] = { 13, 10 };
    static const char bs = 8;
    static const char arrow[4] = { 'A', 'B', 'D', 'C' };     /* K_UP, K_DOWN, K_LEFT, K_RIGHT */
    char esc[3];
    unsigned char k;
    int r, i;

    state = S_TEXT;
    wrap = 0;
    for (;;) {
        r = m4_recv(sock, buf, sizeof buf);
        if (r < 0)
            break;
        for (i = 0; i < r; ++i)
            show(buf[i]);

        k = read_key();
        if (!k)
            continue;
        if (k == K_ESC)
            break;
        if (k == K_COPY || k == K_CLR) {
            if (capturing)
                cap_stop();
            else
                cap_start();
        } else if (k == 13)
            send(cr_lf, 2);
        else if (k == K_DEL)
            send(&bs, 1);
        else if (k >= K_UP && k <= K_RIGHT) {
            esc[0] = 27;
            esc[1] = '[';
            esc[2] = arrow[k - K_UP];
            send(esc, 3);
        } else if (k < 128) {
            send(&k, 1);
        }
    }
    if (capturing)
        cap_stop();
}

/* ---- main -------------------------------------------------------------------------- */

static unsigned char ask_server(void)
{
    char s[40];
    unsigned int p;
    unsigned char i;

    printf("Host [%s]: ", host);
    read_line(s, sizeof s);
    if (s[0])
        strcpy(host, s);
    printf("Port [%u]: ", port);
    read_line(s, 6);
    if (s[0]) {
        p = 0;
        for (i = 0; s[i] >= '0' && s[i] <= '9'; ++i)
            p = p * 10 + (s[i] - '0');
        if (p)
            port = p;
    }
    printf("Columns (40/80) [%u]: ", cols);
    read_line(s, 3);
    if (strcmp(s, "40") == 0 || strcmp(s, "80") == 0) {
        p = s[0] == '8' ? 80 : 40;
        if (p != cols) {
            cols = p;
            setup_screen();         /* the new mode clears the screen */
        }
    }

    if (parse_ip(host) != 0) {
        printf("Looking up %s...\n", host);
        if (m4_dns(host, ip) != 0) {
            printf("Unknown host.\n\n");
            return 1;
        }
    }
    printf("Calling %u.%u.%u.%u:%u...\n", ip[0], ip[1], ip[2], ip[3], port);
    sock = m4_socket();
    if (sock == M4_ERROR) {
        printf("No free socket.\n\n");
        return 1;
    }
    if (m4_connect(sock, ip, port) != 0) {
        m4_close(sock);
        printf("No connection.\n\n");
        return 1;
    }
    printf("Connected - ESC hangs up.\n\n");
    return 0;
}

int main(void)
{
    unsigned char k;

    init_roms();
#ifdef SPECIAL
    paint_stack();
#endif
    setup_screen();
#ifdef SPECIAL
    printf("CPC TELNET 1.1 - special edition\n\n");
#else
    printf("CPC TELNET for the M4 board\n");
    printf("RETURN keeps the value in [ ].\n\n");
#endif
    if (m4_init() != 0) {
        printf("No M4 board found.\n\nPress a key.");
        cpc_getkey();
        return 0;
    }
#ifdef SPECIAL
    diagnostics();
    printf("\nPhoto of this screen, please - then\npress a key.");
    cpc_getkey();
    setup_screen();
    printf("CPC TELNET 1.1 - special edition\n");
    printf("RETURN keeps the value in [ ].\n\n");
#endif

    for (;;) {
        if (ask_server() != 0)
            continue;
        session();
        m4_close(sock);
        printf("\n\nConnection closed.\n");
#ifdef SPECIAL
        printf("Stack used: %u of %u bytes\n", stack_used(), stack_hi - stack_lo - 2);
#endif
        printf("RETURN: call again, ESC: quit ");
        do
            k = cpc_getkey();
        while (k != 13 && k != K_ESC);
        if (k == K_ESC)
            return 0;
        setup_screen();
    }
}
