#ifndef __EMUL_INTERN_H
#define __EMUL_INTERN_H
/*
    Copyright © 1995-2011, The AROS Development Team. All rights reserved.
    $Id$

    Desc: Internal header-file for emulation-handler.
    Lang: english
*/

#include <exec/libraries.h>
#include <exec/types.h>
#include <dos/dosextens.h>
#include <dos/exall.h>

#include <emul_host.h>

#include <sys/types.h>

/* Internal form of our handle */
struct filehandle
{
    char * hostname;		/* full host pathname (includes volume root prefix) */
    char * name;		/* full AROS name including pathname		    */
    int    type;		/* type flags, see below		       	    */
    char * volumename;		/* volume name					    */
    void * fd;			/* Object itself				    */
    struct DosList *dl;		/* Volume node					    */
    unsigned int locks;         /* Number of open locks				    */
#ifdef AXRT_INOTIFY
    void * notify;              /* Volume handle: change notification state	    */
#endif
    struct PlatformHandle ph;	/* Platform-specific data			    */
};

/* type flags */
#define FHD_FILE      0x01
#define FHD_DIRECTORY 0x02
#define FHD_STDIO     0x80

struct emulbase
{
    struct Node		      eb_Node;
    APTR		      eb_stdin;
    APTR		      eb_stdout;
    APTR		      eb_stderr;
    APTR		      mempool;
    APTR		      ReadIRQ;
    APTR		      HostLibBase;
    APTR		      KernelBase;
    struct Emul_PlatformData  pdata;	/* Platform-specific portion */
};

#define HostLibBase emulbase->HostLibBase
#define KernelBase  emulbase->KernelBase

AROS_PROCP(EmulHandlerMain);

#ifdef AXRT_INOTIFY
/* Host change notification (inotify), emul_host_unix.c. Plain C types only:
   the AROS and host sides see different headers. */
#define EMUL_NOTIFY_BATCH 32
struct emul_nevent
{
    int  wd;            /* watch descriptor */
    int  dir;           /* the event concerns the watched object itself */
    char name[256];     /* entry name inside a watched directory, or "" */
};
int  EmulNotify_Init(void);
int  EmulNotify_AddWatch(int fd, const char *hostpath);
int  EmulNotify_AddParentWatch(int fd, const char *hostpath);
void EmulNotify_RmWatch(int fd, int wd);
int  EmulNotify_Read(int fd, struct emul_nevent *events, int max);
void EmulNotify_Close(int fd);
int  EmulNotify_IsDir(const char *hostpath);
#endif

/* File name manipulation functions (filenames.c) */
BOOL shrink(char *filename);
ULONG validate(const char *filename);
char *append(char *c, const char *filename);
long startpos(char *name, long i);
void copyname(char *result, char *name, long i);
char *nextpart(char *sp);

extern const ULONG sizes[];

/*
 * Host OS file manipulation functions.
 * Please do not use size_t, off_t, etc, here. They can be different between AROS
 * and host OS, which will cause weird problems, which are hard to detect if you
 * don't know about them. A nice example is Darwin, where off_t is 64-bit wide even
 * on 32-bit machines. On AROS size off_t is 32-bit wide.
 */
LONG DoOpen(struct emulbase *emulbase, struct filehandle *fh, LONG access, LONG mode, LONG protect, BOOL AllowDir);
void DoClose(struct emulbase *emulbase, struct filehandle *fh);
LONG DoRewindDir(struct emulbase *emulbase, struct filehandle *fh);
LONG DoRead(struct emulbase *emulbase, struct filehandle *fh, APTR buff, ULONG len, SIPTR *err);
LONG DoWrite(struct emulbase *emulbase, struct filehandle *fh, CONST_APTR buff, ULONG len, SIPTR *err);
SIPTR DoSeek(struct emulbase *emulbase, struct filehandle *fh, SIPTR Offset, ULONG Mode, SIPTR *err);
LONG DoMkDir(struct emulbase *emulbase, struct filehandle *fh, ULONG protect);
LONG DoDelete(struct emulbase *emulbase, char *name);
LONG DoChMod(struct emulbase *emulbase, char *filename, ULONG prot);
#ifdef AXRT_XATTR
LONG DoSetComment(struct emulbase *emulbase, char *filename, const char *comment);
#endif
#ifdef AXRT_FIB_SIZE64
/* Full size of the handle's object (0 if it cannot be read) */
UQUAD DoEntrySize64(struct emulbase *emulbase, struct filehandle *fh, struct FileInfoBlock *fib);
/* fib_Size and the full size in fib_Reserved */
void SetFibSize64(struct FileInfoBlock *fib, UQUAD size);
#endif
LONG DoHardLink(struct emulbase *emulbase, char *fn, char *oldfile);
LONG DoSymLink(struct emulbase *emulbase, char *dest, char *src);
LONG DoRename(struct emulbase *emulbase, char *filename, char *newfilename);
int DoReadLink(struct emulbase *emulbase, char *filename, char *buffer, ULONG size, LONG *err);
LONG DoSetDate(struct emulbase *emulbase, char *fullname, struct DateStamp *date);
SIPTR DoSetSize(struct emulbase *emulbase, struct filehandle *fh, SIPTR offset, ULONG mode, SIPTR *err);
LONG DoStatFS(struct emulbase *emulbase, char *path, struct InfoData *id);

LONG DoExamineEntry(struct emulbase *emulbase, struct filehandle *fh, char *EntryName,
		   struct ExAllData *ead, ULONG size, ULONG type);
LONG DoExamineNext(struct emulbase *emulbase,  struct filehandle *fh, struct FileInfoBlock *FIB);
LONG DoExamineAll(struct emulbase *emulbase, struct filehandle *fh, struct ExAllData *ead,
                  struct ExAllControl *eac, ULONG size, ULONG type, struct DosLibrary *DOSBase);

char *GetHomeDir(struct emulbase *emulbase, char *user);
/* AxRT: the components of a host path, from offset from on, that a program
   took cut from a FileInfoBlock (107 characters) as the longer names on the
   host; NULL when nothing changes, else a new path (mempool) */
char *DoLongNames(struct emulbase *emulbase, char *path, int from);
#ifdef AXRT_RAM_DISK
BOOL GetRamDir(struct emulbase *emulbase, char *dir, ULONG len);
#endif
ULONG GetCurrentDir(struct emulbase *emulbase, char *path, ULONG len);
BOOL CheckDir(struct emulbase *emulbase, char *name);

#endif /* __EMUL_INTERN_H */
