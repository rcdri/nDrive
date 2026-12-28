/* nDrive - "Document Received" exactly as for a TI link transfer.
 *
 * When the TI link (NavNet) has received a document, one routine of the OS
 * sends a message to the event task, which records the folder and document and
 * shows the familiar dialog (Folder / Document, Open / Go To / OK) from its own
 * event loop. nDrive finds that routine by its code signature and sends the same
 * message for files that arrived through the drive. Two more places in the
 * OS's code tell where it keeps what it has open. (All three were read on a
 * CX II-T. Should the sender not be found on another CX II, nDrive calls the
 * routine that shows the dialog itself.)
 *
 * Copyright (C) 2026 Rodrigo. GNU GPL v3 or later.
 */
#include "notify.h"

#include <string.h>

#include "usbbg.h"
#include "usbhook.h"

/* What the TI link does when it has changed something: WHAT is 2 for a document
   received, 4 for one deleted, 6 for a folder created, 7 for one removed; STATUS 1
   is done. PATH begins in My Documents.
   push {r4-r8,lr}; sub sp,#32; mov r4,r0; mov r7,r1; mov r8,r2; mov r6,r3; bl;
   cmp r0,#5; beq; add sp,#32; pop {r4-r8,pc}; ldr r0,[pc,#236]; bl;
   subs r5,r0,#0; beq; strb r4,[r5]; strh r7,[r5,#2] */
typedef void (*SendFn)(unsigned what, int status, const char *path, const char *more, unsigned, void *);
static SendFn send_fn;
static const uint32_t send_sig[] = {
    0xe92d41f0u, 0xe24dd020u, 0xe1a04000u, 0xe1a07001u, 0xe1a08002u, 0xe1a06003u, 0xeb000000u,
    0xe3500005u, 0x0a000001u, 0xe28dd020u, 0xe8bd81f0u, 0xe59f00ecu, 0xeb000000u, 0xe2505000u,
    0x0a00001eu, 0xe5c54000u, 0xe1c570b2u
};

/* How many menus, dialogs and lists are open. The routine that ends one:
   push {r4-r6,lr}; ldr r4,[pc,#76]; mov r6,r0; ldr r3,[r4]; mov r5,r1; cmp r3,#0;
   beq; mov r1,r5; mov r0,r6; bl; ldr r2,[r4]; sub r1,r2,#1; str r1,[r4]; pop */
static const volatile uint32_t *open_windows;
static const uint32_t close_sig[] = {
    0xe92d4070u, 0xe59f404cu, 0xe1a06000u, 0xe5943000u, 0xe1a05001u, 0xe3530000u, 0x0a000006u,
    0xe1a01005u, 0xe1a00006u, 0xeb000000u, 0xe5942000u, 0xe2421001u, 0xe5841000u, 0xe8bd8070u
};

/* The user's side of the OS: at 1764 what is shown, and there at 16 the file
   browser, at 28 which view it is (0 home, 1 document, 2 Scratchpad, 3 page sorter,
   4 browser). The routine that tells the browser of a change:
   push {r4-r6,lr}; mov r5,r0; ldr r0,[pc,#92]; sub sp,#56; ldr r3,[r0];
   ldr r3,[r3,#1764]; ldr r4,[r3,#16]; cmp r4,#0; beq; ldrsb r1,[r3,#28]; cmp r1,#4 */
static uint8_t *const volatile *shown;
static const uint32_t shown_sig[] = {
    0xe92d4070u, 0xe1a05000u, 0xe59f005cu, 0xe24dd038u, 0xe5903000u, 0xe59336e4u, 0xe5934010u,
    0xe3540000u, 0x0a000002u, 0xe1d311dcu, 0xe3510004u
};

/* The other way: the routine that gets that message. It is called from an event
   callback, and returns when the dialog is closed.
   push {r4,lr}; subs r4,r0,#0; popeq; ldrsh r3,[r4,#2]; cmp r3,#0; blt; bl;
   cmp r0,#0; popne; mov r0,r4; bl; mov r0,r4; bl; ldrsh r0,[r4,#2]; cmp r0,#1 */
typedef void (*ShowFn)(uint8_t *msg);
static ShowFn show_fn;
static uint8_t msg[0x400] __attribute__((aligned(8)));
static char doc[256];
static const uint32_t show_sig[] = {
    0xe92d4010u, 0xe2504000u, 0x08bd8010u, 0xe1d430f2u, 0xe3530000u, 0xba00000fu,
    0xeb000000u, 0xe3500000u, 0x18bd8010u, 0xe1a00004u, 0xeb000000u, 0xe1a00004u,
    0xeb000000u, 0xe1d400f2u, 0xe3500001u
};

/* The OS routine behind "NspireLogs.zip": when the TI link asks for
   /documents/NspireLogs.zip (an empty placeholder), the OS calls it with the
   path buffer; it writes the archive of its log files and puts the archive's
   real path in the buffer (50 bytes).
   push {r4,lr}; mov r4,r0; sub sp,#8; mov r0,#2; bl; bl; mov r1,#0; mov r2,r1;
   ldr r0,[pc,#112]; bl; bl; cmp r0,#0; bne */
static const uint32_t logs_sig[] = {
    0xe92d4010u, 0xe1a04000u, 0xe24dd008u, 0xe3a00002u, 0xeb000000u, 0xeb000000u,
    0xe3a01000u, 0xe1a02001u, 0xe59f0070u, 0xeb000000u, 0xeb000000u, 0xe3500000u, 0x1a000013u
};

/* The clipboard: a list with its length at 4 and its entries at 20 (contents, size,
   kind). A file or folder that the user cuts in the browser is in there and
   nowhere else until it is pasted, and the browser throws it away when it is left.
   push {r3,lr}; ldr r3,[pc,#28]; mov r1,#1; ldr r0,[r3]; mov r2,r1; mov r3,#12;
   ldr ip,[pc,#12]; mov lr,pc; ldr pc,[ip,#16]; pop {r3,pc} */
static const uint32_t *const volatile *clipboard;
static const uint32_t clip_sig[] = {
    0xe92d4008u, 0xe59f301cu, 0xe3a01001u, 0xe5930000u, 0xe1a02001u, 0xe3a0300cu, 0xe59fc00cu,
    0xe1a0e00fu, 0xe59cf010u, 0xe8bd8008u
};

typedef struct {
    const uint32_t *sig;
    unsigned words;
    const uint32_t *found;              /* the one place in the OS's code that matches, else NULL */
    bool ambiguous;                     /* several: do not guess */
} Place;
#define PLACE(sig) {sig, sizeof(sig) / sizeof((sig)[0]), NULL, false}
enum { SEND, SHOW, CLOSE, SHOWN, CLIP, LOGS, PLACES };
static Place places[PLACES] = {PLACE(send_sig), PLACE(show_sig), PLACE(close_sig), PLACE(shown_sig), PLACE(clip_sig), PLACE(logs_sig)};

/* Words of ARM code are compared, but for the targets of "bl" instructions. */
static bool matches(const volatile uint32_t *p, const Place *w) {
    for (unsigned k = 1; k < w->words; ++k) {
        uint32_t mask = (w->sig[k] >> 24) == 0xeb ? 0xff000000u : 0xffffffffu;
        if ((p[k] & mask) != w->sig[k]) return false;
    }
    return true;
}

/* All of them in one go: it is 12 MB of code, half a second. */
static void find_places(void) {
    static bool done;
    if (done) return;
    done = true;
    /* OS code is mapped from 0x10000000; it ends well before 0x10c00000. */
    for (const volatile uint32_t *p = (const volatile uint32_t *)0x10000000u;
         p < (const volatile uint32_t *)0x10c00000u; ++p) {
        if (!((uintptr_t)p & 0xfff) && (!mem_page_mapped((uintptr_t)p) || !mem_page_mapped((uintptr_t)p + 4096))) {
            p += 1023;                      /* skip the page */
            continue;
        }
        uint32_t first = *p;
        if (first >> 16 != 0xe92du) continue;               /* each begins with a push */
        for (Place *w = places; w < places + PLACES; ++w) {
            if (first != w->sig[0] || !matches(p, w)) continue;
            if (w->found) w->ambiguous = true;
            w->found = (const uint32_t *)(uintptr_t)p;
        }
    }
    for (Place *w = places; w < places + PLACES; ++w) if (w->ambiguous) w->found = NULL;
}

/* What the "ldr rX, [pc, #n]" at word I of that place loads. */
static uintptr_t literal(const uint32_t *code, unsigned i) {
    return code ? code[i + 2 + (code[i] & 0xfff) / 4] : 0;
}

bool notify_init(void) {
    find_places();
    send_fn = (SendFn)(uintptr_t)places[SEND].found;
    if (!send_fn) show_fn = (ShowFn)(uintptr_t)places[SHOW].found;
    open_windows = (const volatile uint32_t *)literal(places[CLOSE].found, 1);
    shown = (uint8_t *const volatile *)literal(places[SHOWN].found, 2);
    clipboard = (const uint32_t *const volatile *)literal(places[CLIP].found, 1);
    return send_fn || show_fn;
}

/* the file browser, if that is what the user sees */
static const uint8_t *browser(void) {
    const uint8_t *app = shown ? *shown : NULL;
    const uint8_t *view = app ? *(const uint8_t *const *)(app + 1764) : NULL;
    return view && view[28] == 4 ? *(const uint8_t *const *)(view + 16) : NULL;
}

/* At 892 the browser has 1 while the user types a name in its list (Rename, New
   Folder): that would be over when the list is made anew. */
static bool typing_a_name(void) {
    const uint8_t *b = browser();
    return b && *(const volatile uint32_t *)(b + 892) == 1;
}

static const void *in_ram(uintptr_t p) { return p >= 0x10000000u && p < 0x14000000u && !(p & 1) ? (const void *)p : NULL; }

/* Has the user cut or copied something in the browser? (This may be asked while
   the list is just being changed, so whatever is in it has to do.) */
static bool file_in_clipboard(void) {
    static const char kind[] = "docbrowser/";
    const uint32_t *list = clipboard ? in_ram((uintptr_t)*clipboard & ~3u) : NULL;
    const uint32_t *first = list && list[1] ? in_ram(list[5] & ~3u) : NULL;
    const uint16_t *name = first ? in_ram(first[2]) : NULL;
    for (unsigned i = 0; name && kind[i]; ++i) if (name[i] != (uint8_t)kind[i]) name = NULL;
    return name != NULL;
}

/* The OS's main loop asks for events always from the same depth of the stack. A
   dialog, a list in one, or a wait (while a folder that has just been renamed is
   moved, say) has a loop of its own, 1 KB and more further down: whoever has
   called it goes on with the view that is there, and crashes when that has been
   taken away meanwhile. */
static uintptr_t main_loop;
static volatile bool deeper;
static volatile uint32_t deeper_since;
void notify_stack(uintptr_t sp) {
    if (sp > main_loop || main_loop - sp > 0x10000u) main_loop = sp;
    bool now = main_loop - sp > 512u;
    if (now && !deeper) deeper_since = usb_millis();
    deeper = now;
}

/* (After ten minutes in such a loop with nothing open messages are shown again:
   no wait of the OS's lasts that long.) */
bool notify_os_free(void) {
    return (!open_windows || !*open_windows) && !typing_a_name() &&
           (!deeper || usb_millis() - deeper_since > 600000u);
}

bool notify_browser_to_refresh(void) {
    return (!shown || browser()) && !deeper && !file_in_clipboard();
}

NotifyLogsFn notify_logs_fn(void) {
    find_places();
    return (NotifyLogsFn)(uintptr_t)places[LOGS].found;
}

bool notify_received(const char *path) {
    if (!strncmp(path, "/documents/", 11)) path += 11;
    if (strlen(path) > 254) return false;
    if (send_fn) {
        send_fn(2, 1, path, NULL, 0, NULL);
        return true;
    }
    if (!show_fn) return false;
    const char *slash = strrchr(path, '/');
    size_t n = slash ? (size_t)(slash - path) : 0;
    memset(msg, 0, sizeof(msg));
    msg[0] = 2;                                 /* document received */
    *(int16_t *)(msg + 2) = 1;                  /* completed */
    memcpy(msg + 0x208, path, n);
    strcpy(doc, slash ? slash + 1 : path);
    *(char **)(msg + 0x308) = doc;
    show_fn(msg);
    return true;
}
