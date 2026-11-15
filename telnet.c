/* CPC TELNET - a telnet client for the Amstrad/Schneider CPC with the M4 board.
 *
 * Made for the Berlin Blues BBS (answer "2=SCHNEIDER CPC"), but talks to any telnet server:
 * 40x25 text in MODE 1, plain ASCII, the common ANSI cursor/clear sequences, and telnet option
 * negotiation (the server may echo and suppress go-ahead, everything else is refused).
 *
 * Keys: RETURN sends CR LF, DEL sends BS, cursor keys send ANSI ESC [ A-D, ESC hangs up.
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

#define COLS    40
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

static char host[40] = SERVER_HOST;
static unsigned int port = SERVER_PORT;
static unsigned char ip[4];
static unsigned char sock;
static unsigned char buf[256];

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

static void setup_screen(void) __naked
{
    __asm
        call    0xBB48              ; KM DISARM BREAK: ESC is a normal key (&FC)
        ld      a, #1
        call    0xBC0E              ; SCR SET MODE 1: 40 columns, clears the screen
        call    0xBB7B              ; TXT CUR ENABLE
        jp      0xBB81              ; TXT CUR ON
    __endasm;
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
    if (col > COLS) col = COLS;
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

/* ---- terminal ---------------------------------------------------------------------- */

enum { S_TEXT, S_ESC, S_CSI, S_IAC, S_OPT, S_SB, S_SB_IAC };

static unsigned char state = S_TEXT;
static unsigned char wrap;          /* a character went into column 40: wrap before the next one */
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

/* Printable character. After column 40 the cursor is outside the window, and the firmware moves
   it to the next line as soon as it draws the cursor (after every output while it is on) - so CR LF
   after a full line gave an empty line, and on the last line the screen scrolled at once.
   Instead (like a VT100): column 40 is written with the cursor off, the cursor goes back to
   column 40, and only the next printable character wraps. */
static void put(unsigned char c)
{
    unsigned int cur;

    if (wrap) {
        wrap = 0;
        out(13);
        out(10);
    }
    cur = get_cursor();
    if ((cur >> 8) != COLS) {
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
            return;
        for (i = 0; i < r; ++i)
            show(buf[i]);

        k = read_key();
        if (!k)
            continue;
        if (k == K_ESC)
            return;
        if (k == 13)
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

    setup_screen();
    printf("CPC TELNET for the M4 board\n");
    printf("RETURN keeps the value in [ ].\n\n");
    if (m4_init() != 0) {
        printf("No M4 board found.\n\nPress a key.");
        cpc_getkey();
        return 0;
    }

    for (;;) {
        if (ask_server() != 0)
            continue;
        session();
        m4_close(sock);
        printf("\n\nConnection closed.\nRETURN: call again, ESC: quit ");
        do
            k = cpc_getkey();
        while (k != 13 && k != K_ESC);
        if (k == K_ESC)
            return 0;
        setup_screen();
    }
}
