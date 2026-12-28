/* nDrive - OS "Document Received" notification. Copyright (C) 2026 Rodrigo. GPL v3+. */
#ifndef NDRIVE_NOTIFY_H
#define NDRIVE_NOTIFY_H

#include <stdbool.h>
#include <stdint.h>

/* Locate the OS routine (any context; scans OS code). */
bool notify_init(void);
/* Is nothing of the OS's open on top of what the user works with: no menu, no
   dialog, no list, no name that he types in the file browser? If a view is taken
   away under one of them, or a box is put on top, the OS crashes when it is
   closed. (Memory only: for any context.) */
bool notify_os_free(void);
/* With every event: where the stack is (any address in the frame of the callback). */
void notify_stack(uintptr_t sp);
/* Is the OS's file browser what the user sees, and may it be made anew? Not while
   it has a file in its clipboard: when the user has cut one, it is nowhere else
   until he pastes it, and leaving the browser empties the clipboard. (True if
   that cannot be told.) */
bool notify_browser_to_refresh(void);
/* Have the OS show the TI link "Document Received" dialog for a calculator path
   such as "/documents/Examples/x.tns", over whatever the user works with. The
   OS does that itself when it reads its next events (or it is shown now, and
   closed on return: see notify.c). OS event task only. */
bool notify_received(const char *path);

/* The OS routine that builds the archive of its log files; NULL if not found.
   Call with a 64-byte buffer holding "/documents/NspireLogs.zip": the buffer
   then holds the path of the archive. */
typedef void (*NotifyLogsFn)(char *path);
NotifyLogsFn notify_logs_fn(void);

#endif
