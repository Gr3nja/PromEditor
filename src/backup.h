#pragma once
#include <windows.h>

#define BACKUP_MS 5000 /* how often unsaved tabs are copied */

typedef struct
{
    wchar_t path[MAX_PATH]; /* empty = untitled */
    int bom, eol, caret;
    int changed; /* the file on disk is not the one that was being edited */
    const char *text;
    size_t len;
} Backup;

/* returns 1 once the content is in a tab */
typedef int (*BackupRestore)(const Backup *b);

void Backup_Init(HINSTANCE inst);
int Backup_Sync(void);                      /* make the copies match the tabs; 0 if a write failed */
void Backup_Recover(BackupRestore restore); /* copies left by instances that did not quit */
void Backup_Shutdown(void);                 /* normal exit: nothing is left to recover */
