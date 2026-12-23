/*
 Copyright (C) 1995-2017, The AROS Development Team. All rights reserved.

 Desc: Filesystem that accesses an underlying host OS filesystem.
 */

/*********************************************************************************************/

#define DEBUG 0
#define DCHDIR(x)
#define DCMD(x)
#define DDEL(x)
#define DERROR(x)
#define DEXAM(x)
#define DFNAME(x)
#define DFSIZE(x)
#define DLINK(x)
#define DLOCK(x)
#define DMOUNT(x)
#define DOPEN(x)
#define DSAME(x)
#define DSEEK(x)

#include <aros/debug.h>
#include <aros/symbolsets.h>
#include <exec/memory.h>
#include <devices/input.h>
#include <devices/inputevent.h>
#include <libraries/expansion.h>
#include <proto/exec.h>
#include <utility/tagitem.h>
#include <dos/exall.h>
#include <dos/dosasl.h>
#include <proto/arossupport.h>
#include <proto/dos.h>
#include <proto/expansion.h>

#include <dos/hostnames.h>

#include "emul_intern.h"

#include <limits.h>
#include <string.h>
#include <stddef.h>

#ifdef AROS_FAST_BSTR

#define bstrcpy strcpy

#else

#define bstrcpy(d, s) \
    d = (d + 3) & ~3; \
    strcpy(d + 1, s); \
    d[0] = strlen(s);

#endif

/*********************************************************************************************/

static void SendEvent(struct emulbase *emulbase, LONG event)
{
    struct IOStdReq *InputRequest;
    struct MsgPort *InputPort;
    struct InputEvent *ie;

    D(bug("[emul] SendEvent\n"));
    if ((InputPort = (struct MsgPort*)CreateMsgPort())) {
        
        if ((InputRequest = (struct IOStdReq*)CreateIORequest(InputPort, sizeof(struct IOStdReq)))) {
          
          if (!OpenDevice("input.device", 0, (struct IORequest*)InputRequest, 0)) {
                
                if ((ie = AllocVec(sizeof(struct InputEvent), MEMF_PUBLIC|MEMF_CLEAR))) {
                  ie->ie_Class = event;
                  InputRequest->io_Command = IND_WRITEEVENT;
                  InputRequest->io_Data = ie;
                  InputRequest->io_Length = sizeof(struct InputEvent);
                  
                  DoIO((struct IORequest*)InputRequest);
                  
                  FreeVec(ie);
                }
                CloseDevice((struct IORequest*)InputRequest);
          }
          DeleteIORequest ((APTR)InputRequest);
        }
        DeleteMsgPort (InputPort);
    }
}

/*********************************************************************************************/

/* Allocate a buffer, in which the filename is appended to the pathname. */
static LONG makefilename(struct emulbase *emulbase, char **dest, char **part, struct filehandle *fh, const char *filename)
{
    LONG ret = 0;
    int len, flen, dirlen;
    char *c;

    DFNAME(bug("[emul] makefilename(): directory \"%s\", file \"%s\")\n", fh->hostname, filename));

    /*
     * dos.library will give us whatever the user typed. It won't strip away device prefix.
     * Here we have to do it ourselves.
     * AxRT: Lock() and Open() give the name after the volume, the other
     * calls the whole name. The first ':' ends the volume (as
     * GetDeviceProc() reads it) when no '/' comes before it, since the name
     * of a volume has none; any other ':' belongs to a name of the host.
     */
    c = strchr(filename, ':');
    if (c && !memchr(filename, '/', c - filename))
        filename = c + 1;

    ret = validate(filename);
    if (ret)
        return ret;
  
    dirlen = strlen(fh->hostname);
    flen = strlen(filename);
    len = flen + dirlen + 2;

    *dest = AllocVecPooled(emulbase->mempool, len);
    if ((*dest))
    {
        CopyMem(fh->hostname, *dest, dirlen);
        c = *dest + dirlen;
        if (flen)
        {
            /* The host root already supplies the slash. Keep the full
               PATH_MAX available for an absolute Linux pathname. */
            if (dirlen == 1 && fh->hostname[0] == '/' && filename[0] != '/')
            {
                CopyMem(filename, c, flen);
                c += flen;
            }
            else
                c = append(c, filename);
        }
        *c = 0;

        c = *dest + (fh->name - fh->hostname);
        DFNAME(bug("[emul] Shrinking filename: \"%s\"\n", c));
        if (!shrink(c))
        {
            FreeVecPooled(emulbase->mempool, *dest);
            *dest = NULL;
            ret = ERROR_OBJECT_NOT_FOUND;
        } else {
            /* AxRT: U+F03A of the AROS name is ':' of the host name */
            HostNameFromAmiga(c);
            /* AxRT: names cut in a FileInfoBlock back to their length (from
               the start of the AROS part: shrink() may have taken names of
               the directory away) */
            IPTR off = c - *dest;
            char *longer = DoLongNames(emulbase, *dest, off);

            if (longer)
            {
                FreeVecPooled(emulbase->mempool, *dest);
                *dest = longer;
                c = *dest + off;
            }

            DFNAME(bug("[emul] resulting host filename: \"%s\"\n", *dest));
            if (part) {
                *part = c;
                DFNAME(bug("[emul] resulting AROS filename: \"%s\"\n", c));
            }
        }
    } else
        ret = ERROR_NO_FREE_STORE;
    return ret;
}

/*********************************************************************************************/

/* Free a filehandle */
static void free_lock(struct emulbase *emulbase, struct filehandle *current)
{
    DLOCK(bug("[emul] Lock type = %lu\n", current->type));
    DoClose(emulbase, current);

    DLOCK(bug("[emul] Freeing name: \"%s\"\n", current->hostname));
    FreeVecPooled(emulbase->mempool, current->hostname);

    DLOCK(bug("[emul] Freeing filehandle\n"));
    FreeMem(current, sizeof(struct filehandle));

    DLOCK(bug("[emul] Done\n"));
}

/*********************************************************************************************/

static LONG open_(struct emulbase *emulbase, struct filehandle *fhv, struct filehandle **handle, const char *name, LONG access, LONG mode, LONG protect, BOOL AllowDir)
{
    LONG ret = 0;
    struct filehandle *fh;

    DOPEN(bug("[emul] open_(\"%s\", 0x%lx), directories allowed: %lu\n", name, mode, AllowDir));
  
    fh = (struct filehandle *)AllocMem(sizeof(struct filehandle), MEMF_PUBLIC|MEMF_CLEAR);
    if (fh)
    {
        fh->dl = (*handle)->dl;

        /* If no filename is given and the file-descriptor is one of the
         standard filehandles (stdin, stdout, stderr) ... */
        if((!name[0]) && ((*handle)->type & FHD_STDIO))
        {
            /* ... then just reopen that standard filehandle. */
            fh->type       = FHD_FILE|FHD_STDIO;
            fh->fd         = (*handle)->fd;
            fh->name       = NULL;
            fh->hostname   = NULL;
            fh->volumename = NULL;
            *handle = fh;

            return 0;
        }

        fh->volumename=(*handle)->volumename;

        ret = makefilename(emulbase, &fh->hostname, &fh->name, *handle, name);
        if (!ret)
        {
            /* If the name is empty, this is an alias of the root
             * volume's handle.
             */
            if (fh->name[0] == 0) {
                FreeVecPooled(emulbase->mempool, fh->hostname);
                FreeMem(fh, sizeof(*fh));
                if (!AllowDir) {
                    *handle = 0;
                    return ERROR_OBJECT_WRONG_TYPE;
                }
                *handle = fhv;
                return 0;
            }

            ret = DoOpen(emulbase, fh, access, mode, protect, AllowDir);
            if (!ret)
            {
                *handle = fh;
                return 0;
            }

            DOPEN(bug("[emul] Freeing pathname\n"));
            FreeVecPooled(emulbase->mempool, fh->hostname);
        }
        DOPEN(bug("[emul] Freeing filehandle\n"));
        FreeMem(fh, sizeof(struct filehandle));
    } else
        ret = ERROR_NO_FREE_STORE;
    DOPEN(bug("[emul] open_() returns %lu\n", ret));
    return ret;
}


/*********************************************************************************************/

static LONG create_dir(struct emulbase *emulbase, struct filehandle **handle,
                       const char *filename, ULONG protect)
{
  LONG ret = 0;
  struct filehandle *fh;
  
  fh = (struct filehandle *)AllocMem(sizeof(struct filehandle), MEMF_PUBLIC|MEMF_CLEAR);
  if (fh)
  {
        fh->volumename = (*handle)->volumename;
        fh->dl         = (*handle)->dl;
        
        ret = makefilename(emulbase, &fh->hostname, &fh->name, *handle, filename);
        if (!ret)
        {
            ret = DoMkDir(emulbase, fh, protect);
            if (!ret)
            {
                *handle = fh;
                return 0;
            }
        }
        free_lock(emulbase, fh);
  } else
        ret = ERROR_NO_FREE_STORE;
  
  return ret;
}

/*********************************************************************************************/

static LONG delete_object(struct emulbase *emulbase, struct filehandle* fh, const char *file)
{
    LONG ret = 0;
    char *filename = NULL;

    DDEL(bug("[emul] Deleting object %s in handle 0x%p (%s)\n", file, fh, fh->hostname));

    ret = makefilename(emulbase, &filename, NULL, fh, file);
    if (!ret)
    {
        ret = DoDelete(emulbase, filename);
        FreeVecPooled(emulbase->mempool, filename);
    }

    return ret;
}

/*********************************************************************************************/

static LONG set_protect(struct emulbase *emulbase, struct filehandle* fh,
                        const char *file, ULONG aprot)
{
    LONG ret = 0;
    char *filename = NULL;

    if ((ret = makefilename(emulbase, &filename, NULL, fh, file)))
        return ret;

    ret = DoChMod(emulbase, filename, aprot);

    FreeVecPooled(emulbase->mempool, filename);
    return ret;
}

#ifdef AXRT_XATTR
static LONG set_comment(struct emulbase *emulbase, struct filehandle* fh,
                        const char *file, const char *comment)
{
    LONG ret = 0;
    char *filename = NULL;

    if ((ret = makefilename(emulbase, &filename, NULL, fh, file)))
        return ret;

    ret = DoSetComment(emulbase, filename, comment);

    FreeVecPooled(emulbase->mempool, filename);
    return ret;
}
#endif

/*********************************************************************************************/

const ULONG sizes[] = {
    0,
    offsetof(struct ExAllData,ed_Type),
    offsetof(struct ExAllData,ed_Size),
    offsetof(struct ExAllData,ed_Prot),
    offsetof(struct ExAllData,ed_Days),
    offsetof(struct ExAllData,ed_Comment),
    offsetof(struct ExAllData,ed_OwnerUID),
    sizeof(struct ExAllData)
};

static SIPTR examine(struct emulbase *emulbase, struct filehandle *fh,
             struct FileInfoBlock *fib)
{
    /* AxRT: room for a whole host name (up to 255 bytes, each ':' of it
       U+F03A); the FileInfoBlock gets its first 107 bytes */
    UBYTE buff[sizeof(struct ExAllData) +
               255 * HOSTNAME_COLON_SIZE + 1 +
               sizeof(fib->fib_Comment) + 1];
    struct ExAllData *ead = (APTR)&buff[0];
    SIPTR err;

    err = DoExamineEntry(emulbase, fh, NULL, ead, sizeof(buff), ED_OWNER);
    if (err)
        return err;

    memset(fib, 0, sizeof(*fib));

    if (ead->ed_Name) {
        size_t len = strlen(ead->ed_Name);
        if (len > sizeof(fib->fib_FileName) - 1)
            len = sizeof(fib->fib_FileName) - 1;
        fib->fib_FileName[0] = (UBYTE)len;
        CopyMem(ead->ed_Name, &fib->fib_FileName[1], len);
    }

    if (ead->ed_Comment) {
        fib->fib_Comment[0] = strlen(ead->ed_Comment) + 1;
        if (fib->fib_Comment[0] > sizeof(fib->fib_Comment)-1)
            fib->fib_Comment[0] = sizeof(fib->fib_Comment)-1;
        CopyMem(ead->ed_Comment, &fib->fib_Comment[1], fib->fib_Comment[0]);
    }

    fib->fib_DiskKey = 0;
    fib->fib_DirEntryType = ead->ed_Type;
    fib->fib_Protection = ead->ed_Prot;
    fib->fib_EntryType = ead->ed_Type;
#ifdef AXRT_FIB_SIZE64
    {
        UQUAD size = DoEntrySize64(emulbase, fh, fib);

        SetFibSize64(fib, size);
        fib->fib_NumBlocks = (size + 512 - 1) / 512 > 0x7FFFFFFF ? 0x7FFFFFFF : (size + 512 - 1) / 512;
    }
#else
    fib->fib_Size = ead->ed_Size;
    fib->fib_NumBlocks = (ead->ed_Size + 512 - 1) / 512;
#endif
    fib->fib_Date.ds_Days = ead->ed_Days;
    fib->fib_Date.ds_Minute = ead->ed_Mins;
    fib->fib_Date.ds_Tick = ead->ed_Ticks;
    fib->fib_OwnerUID = ead->ed_OwnerUID;
    fib->fib_OwnerGID = ead->ed_OwnerGID;
    
    return 0;
}

/*********************************************************************************************/

static LONG create_hardlink(struct emulbase *emulbase, struct filehandle *handle, const char *name, struct filehandle *oldfile)
{
    LONG error;
    char *fn;

    DLINK(bug("[emul] Creating hardlink %s to file %s\n", name, oldfile->hostname));
    error = makefilename(emulbase, &fn, NULL, handle, name);
    if (!error)
    {
        DLINK(bug("[emul] Host name of the link: %s\n", fn));
        error = DoHardLink(emulbase, fn, oldfile->hostname);
        FreeVecPooled(emulbase->mempool, fn);
    }

    return error;
}

/*********************************************************************************************/

/*
 * Link targets on the volume of fh: "<volume>:path" is the host directory
 * of the volume followed by path, so that the host can follow a link an
 * AROS program made, and AROS programs can follow a link with an absolute
 * host target. The host directory of the volume is the part of a handle's
 * host name before its AROS name (fh->name).
 */
static int volume_root_len(struct filehandle *fh)
{
    int len = fh->name - fh->hostname;

    /* without the trailing slash, except for the host root itself */
    if (len > 1 && fh->hostname[len - 1] == '/')
        len--;
    return len;
}

/* Is the first len characters of name the volume name vol (ASCII case)? */
static BOOL same_volume(const char *vol, const char *name, int len)
{
    int i;

    if (!vol || (int)strlen(vol) != len)
        return FALSE;
    for (i = 0; i < len; i++)
    {
        char a = name[i], b = vol[i];

        if (a >= 'A' && a <= 'Z')
            a += 'a' - 'A';
        if (b >= 'A' && b <= 'Z')
            b += 'a' - 'A';
        if (a != b)
            return FALSE;
    }
    return TRUE;
}

static BOOL is_volume(struct filehandle *fh, const char *name, int len)
{
    return same_volume(fh->volumename, name, len);
}

/* The root volume on the host's "/" (VOLNAME in new_volume()) */
#define ROOT_VOLUME "ROOT"

static LONG host_link_target(struct emulbase *emulbase, struct filehandle *fh,
                             const char *ref, char **result)
{
    const char *colon = strchr(ref, ':');
    int prefix = volume_root_len(fh);
    char *suffix;
    BOOL translate = FALSE;

    if (colon && fh->hostname[0] == '/' && prefix > 0)
    {
        if (is_volume(fh, ref, colon - ref))
            translate = TRUE;
        else if (same_volume(ROOT_VOLUME, ref, colon - ref))
        {
            prefix = 1;
            translate = TRUE;
        }
    }

    if (!translate)
    {
        *result = AllocVecPooled(emulbase->mempool, strlen(ref) + 1);
        if (!*result)
            return ERROR_NO_FREE_STORE;
        strcpy(*result, ref);
        /* A relative target is a path of the host; a path on another volume
           stays as AROS programs read it (read_softlink()) */
        if (!colon)
            HostNameFromAmiga(*result);
        return 0;
    }

    if (fh->hostname[prefix - 1] == '/')
        prefix--;
    *result = AllocVecPooled(emulbase->mempool, prefix + strlen(colon + 1) + 2);
    if (!*result)
        return ERROR_NO_FREE_STORE;

    CopyMem(fh->hostname, *result, prefix);
    suffix = *result + prefix;
    suffix[0] = '/';
    strcpy(suffix + 1, colon + 1);

    /* Apply AmigaDOS parent steps only within the volume. */
    if (!shrink(suffix))
    {
        FreeVecPooled(emulbase->mempool, *result);
        *result = NULL;
        return ERROR_OBJECT_NOT_FOUND;
    }
    if (!*suffix)
        strcpy(suffix, "/");
    /* The path within the volume is a path of the host */
    HostNameFromAmiga(suffix);
    return 0;
}

/* On the host, repeated separators name the same directory. In AmigaDOS
   two consecutive slashes mean a step to the parent directory. */
static int collapse_host_slashes(char *path)
{
    char *src = path, *dst = path;

    while (*src)
    {
        if (*src != '/' || dst == path || dst[-1] != '/')
            *dst++ = *src;
        src++;
    }
    *dst = 0;
    return dst - path;
}

static LONG create_softlink(struct emulbase * emulbase,
                            struct filehandle *handle, const char *name, const char *ref)
{
    LONG error;
    char *dest;

    DLINK(bug("[emul] Creating softlink %s to file %s\n", name, ref));
    DLINK(bug("[emul] Handle 0x%p, pathname %s\n", handle, handle->hostname));
    error = makefilename(emulbase, &dest, NULL, handle, name);
    if (!error)
    {
        char *src;

        error = host_link_target(emulbase, handle, ref, &src);
        if (!error)
        {
            DLINK(bug("[emul] Link host name: %s\n", dest));
            error = DoSymLink(emulbase, src, dest);
            DLINK(bug("[emul] Error: %d\n", error));

            FreeVecPooled(emulbase->mempool, src);
        }

        FreeVecPooled(emulbase->mempool, dest);
    }

    return error;
}

/*********************************************************************************************/

static LONG rename_object(struct emulbase * emulbase, struct filehandle *fh,
                          const char *file, struct filehandle *fh2, const char *newname)
{
  LONG ret = 0L;
  
  char *filename = NULL , *newfilename = NULL;
 
  /* FIXME: fh2 is unused! */
  ret = makefilename(emulbase, &filename, NULL, fh, file);
  if (!ret)
  {
        ret = makefilename(emulbase, &newfilename, NULL, fh, newname);
        if (!ret)
        {
            ret = DoRename(emulbase, filename, newfilename);
            FreeVecPooled(emulbase->mempool, newfilename);
        }
        FreeVecPooled(emulbase->mempool, filename);
  }
  
  return ret;
}

/*********************************************************************************************/

static LONG read_softlink(struct emulbase *emulbase, struct filehandle *fh, CONST_STRPTR link,
                          STRPTR buffer, SIPTR *size, struct DosLibrary *DOSBase)
{
    char *ln;
    LONG ret = 0;
    char *filename = NULL;
    long l = strlen(link) + 1;

    DLINK(bug("read_softlink: link %s len %d\n", link, l));

    /* don't mess with link itself */
    ln = AllocVecPooled(emulbase->mempool, l);

    if (!ln)
        return ERROR_NO_FREE_STORE;

    CopyMem(link, ln, l);

    ret = makefilename(emulbase, &filename, NULL, fh, ln);
    if (!ret)
    {
        int targetlen = DoReadLink(emulbase, filename, buffer, *size, &ret);
        DLINK(bug("read_softlink: targetlen %d\n", targetlen));

        FreeVecPooled(emulbase->mempool, filename);

        if (targetlen < 0)
            *size = targetlen;
        else
        {
            int rootlen = volume_root_len(fh);

            buffer[targetlen] = '\0';
            if (buffer[0] == '/')
                targetlen = collapse_host_slashes(buffer);
            DLINK(bug("read_softlink: buffer after DoReadLink %s\n", buffer));

            const char *vol = NULL, *rest = NULL, *colon = strchr((char *)buffer, ':');

            /* An absolute host target under the host directory of the volume
               ("/" for the root volume): "<volume>:" and the rest of it.
               Another absolute target of a volume on a host directory of its
               own (RAM Disk:) is on the root volume: "ROOT:" and the path. */
            if (buffer[0] == '/' && fh->volumename && rootlen > 0 && fh->hostname[0] == '/')
            {
                if (rootlen == 1 || (!strncmp(buffer, fh->hostname, rootlen) &&
                                     (buffer[rootlen] == '/' || !buffer[rootlen])))
                {
                    vol = fh->volumename;
                    rest = buffer + (rootlen == 1 ? 0 : rootlen);
                }
                else
                {
                    vol = ROOT_VOLUME;
                    rest = buffer;
                }
            }
            if (vol)
            {
                int len;

                while (*rest == '/')
                    rest++;
                len = strlen(vol) + 1 + HostNameAmigaLength(rest);
                if (len >= *size)
                    *size = -2;
                else
                {
                    char *target = AllocVecPooled(emulbase->mempool, len + 1);

                    if (target)
                    {
                        strcpy(target, vol);
                        strcat(target, ":");
                        HostNameToAmiga(target + strlen(target), len + 1 - strlen(target), rest);
                        strcpy(buffer, target);
                        *size = len;
                        FreeVecPooled(emulbase->mempool, target);
                    }
                    else
                        ret = ERROR_NO_FREE_STORE;
                }
            }
            /* A relative path of the host, its ':' as in names; "<volume>:path"
               (no '/' before the ':') is a link to another volume that an AROS
               program made (host_link_target()) */
            else if (!colon || memchr(buffer, '/', colon - (char *)buffer))
            {
                STRPTR source = FilePart(ln);
                int amigalen = HostNameAmigaLength(buffer);

                /* strip file part of link */
                *source = '\0';
                if (strlen(ln) + amigalen >= *size)
                {
                    DLINK(bug("read_softlink: buffer too small %d>=%u\n", strlen(ln) + amigalen, *size));
                    /* Buffer was too small */
                    *size = -2;
                }
                else
                {
                    /* copy buffer to create resolved link path in it */
                    char* target = AllocVecPooled(emulbase->mempool, amigalen + 1);
                    if (target)
                    {
                        HostNameToAmiga(target, amigalen + 1, buffer);
                        if (shrink(target))
                        {
                            strcpy(buffer, ln);
                            strcat(buffer, target);
                            *size = strlen(buffer);
                        }

                        FreeVecPooled(emulbase->mempool, target);
                    }
                    else
                        ret = ERROR_NO_FREE_STORE;
                }
            }
            else
            {
                *size = targetlen >= *size ? -2 : strlen(buffer);
            }
        }
    }

    DLINK(if (!ret) bug("read_softlink: buffer %s\n", buffer));
    FreeVecPooled(emulbase->mempool, ln);

    return ret;
}

/*********************************************************************************************/

static SIPTR parent_dir(struct emulbase *emulbase,
                                struct filehandle *fhv,
                                struct filehandle **fhp)
{
    SIPTR err;

    DCHDIR(bug("[emul] Original directory: \"%s\"\n", (*fhp)->name));
    err = open_(emulbase, fhv, fhp, "/", ACCESS_READ, MODE_OLDFILE, 0, TRUE);
    DCHDIR(bug("[emul] Parent directory: \"%s\"\n", err ? NULL : (*fhp)->name));

    return err;
}

/*********************************************************************************************/

static LONG set_date(struct emulbase *emulbase, struct filehandle *fh,
                     const char *FileName, struct DateStamp *date)
{
    char *fullname;
    LONG ret;

    ret = makefilename(emulbase, &fullname, NULL, fh, FileName);
    if (!ret)
    {
        ret = DoSetDate(emulbase, fullname, date);

        FreeVecPooled(emulbase->mempool, fullname);
    }
    return ret;
}

static LONG disk_info(struct emulbase *emulbase, struct filehandle *fh, struct InfoData *id)
{
    LONG Res2 = DoStatFS(emulbase, fh->hostname, id);

    if (!Res2)
    {
        /* Fill in host-independent part */
        id->id_UnitNumber = 0;
        id->id_DiskType   = ID_DOS_DISK; /* Well, not really true... */
        id->id_VolumeNode = MKBADDR(fh->dl);
        id->id_InUse      = TRUE; /* Perhaps we should count locks? */
    }

    return Res2;
}

/*********************************************************************************************/

#define VOLNAME     "ROOT"
#define VOLNAME_LEN 4

static struct filehandle *new_volume(struct emulbase *emulbase, const char *path, struct MsgPort *mp, struct DosLibrary *DOSBase)
{
    struct filehandle *fhv;
    struct DosList *doslist;
    char *unixpath;
    const char *vol;
    int vol_len = 0;
    char *sp;

    /*
     * MakeDosNode() creates zero-length fssm_Device instead of BNULL pointer when ParamPkt[1] is zero.
     * CHECKME: is this correct, or MakeDosNode() needs to be fixed?
     */
    if (path && path[0])
    {
        DMOUNT(bug("[emul] Mounting volume %s\n", path));

        /*
         * Volume name and Unix path are encoded into DEVICE entry of
         * MountList like this: <volumename>:<unixpath>
         */
        vol = path;
        do
        {
            if (*path == 0)
                return NULL;

            vol_len++;
        } while (*path++ != ':');
        DMOUNT(bug("[emul] Host path: %s, volume name length %u\n", path, vol_len));

        sp = strchr(path, '~');
        if (sp)
        {
            unixpath = GetHomeDir(emulbase, sp + 1);
            if (!unixpath)
                return NULL;
        } else {
            unixpath = AllocVecPooled(emulbase->mempool, strlen(path)+1);
            if (!unixpath)
                return NULL;

            CopyMem(path, unixpath, strlen(path)+1);
        }
    }
    else
    {
        ULONG res;

        DMOUNT(bug("[emul] Mounting root volume\n"));

        unixpath = AllocVecPooled(emulbase->mempool, PATH_MAX);
        if (!unixpath)
            return NULL;

        strncpy(unixpath, "/", PATH_MAX);
        res = TRUE;

        DMOUNT(bug("[emul] GetCurrentDir() returned %d\n", res));
        if(!res)
        {
            FreeVec(unixpath);

            return NULL;
        }
        D(bug("[emul] startup directory %s\n", unixpath));

        vol = VOLNAME;
        vol_len = VOLNAME_LEN + 1;
    }

    DMOUNT(bug("[emul] Resolved host path: %s\n", unixpath));

    if (CheckDir(emulbase, unixpath))
    {
        FreeVecPooled(emulbase->mempool, unixpath);
        return NULL;
    }

    fhv = AllocMem(sizeof(struct filehandle) + vol_len, MEMF_PUBLIC|MEMF_CLEAR);
    DMOUNT(bug("[emul] Volume file handle: 0x%p\n", fhv));
    if (fhv)
    {
        char *volname = (char *)fhv + sizeof(struct filehandle);

        CopyMem(vol, volname, vol_len - 1);
        volname[vol_len - 1] = 0;

        fhv->hostname   = unixpath;
        fhv->name       = unixpath + strlen(unixpath);
        fhv->type       = FHD_DIRECTORY;
        fhv->volumename = volname;
        if (!DoOpen(emulbase, fhv, ACCESS_READ, MODE_OLDFILE, 0, TRUE)) {
            DMOUNT(bug("[emul] Making volume node %s\n", volname));

            doslist = MakeDosEntry(volname, DLT_VOLUME);
            DMOUNT(bug("[emul] Volume node 0x%p\n", doslist));
            if (doslist)
            {
                fhv->dl = doslist;
                doslist->dol_Task = mp;
                AddDosEntry(doslist);

                SendEvent(emulbase, IECLASS_DISKINSERTED);

                DMOUNT(bug("[emul] Mounting done\n"));
                return fhv;
            }
            DMOUNT(bug("[emul] DOS Volume add failed, freeing volume node\n"));
        }

        DMOUNT(bug("[emul] Failed, freeing volume node\n"));
        FreeVecPooled(emulbase->mempool, unixpath);
        FreeMem(fhv, sizeof(struct filehandle) + vol_len);
    }

    DMOUNT(bug("[emul] Mounting failed\n"));
    return NULL;
}

#ifdef AXRT_INOTIFY
/*
 * ACTION_ADD_NOTIFY on top of Linux inotify (AxRT). A reader task waits for
 * host events and queues them; the handler process turns them into the
 * NotifyRequest's message or signal. A request on a directory fires for any
 * change inside it, and for its own deletion or move, which its parent
 * directory reports; a request on a file watches the parent directory and
 * fires for that name. NRF_WAIT_REPLY sends one message at a time and
 * remembers a change that arrives meanwhile.
 */
#include <dos/notify.h>

#define EMUL_NQUEUE 256

struct emul_nwatch
{
    struct MinNode node;
    int wd;
    struct MinList reqs;
    int parents;                    /* directory requests it is the parent of */
};

struct emul_nreq
{
    struct MinNode node;            /* in watch->reqs */
    struct NotifyRequest *nr;
    struct emul_nwatch *watch;
    char *filename;                 /* NULL: the directory itself */
    struct emul_nwatch *parent;     /* a directory: the watch of its parent */
    char *dirname;                  /* a directory: its name in the parent */
    BOOL pending;
};

struct emul_nmsg
{
    struct NotifyMessage msg;
    struct MinNode node;            /* in notify->outstanding */
    struct emul_nreq *req;          /* NULL once the request is gone */
};

struct emul_notify
{
    int fd;
    struct MinList watches;
    struct MinList outstanding;
    struct MsgPort *replyport;
    struct Task *handler;
    BYTE sigbit;
    struct SignalSemaphore lock;    /* reader state and event queue */
    BOOL running;
    BOOL quit;
    struct emul_nevent queue[EMUL_NQUEUE];
    int count;
    BOOL overflow;
};

static void notify_reader(struct emul_notify *en)
{
    struct emul_nevent ev[EMUL_NOTIFY_BATCH];
    int n, i;

    ObtainSemaphore(&en->lock);
    while (!en->quit)
    {
        ReleaseSemaphore(&en->lock);
        n = EmulNotify_Read(en->fd, ev, EMUL_NOTIFY_BATCH);
        ObtainSemaphore(&en->lock);
        if (n < 0)
            break;
        if (n == 0)
            continue;

        for (i = 0; i < n; i++)
        {
            /* IN_Q_OVERFLOW has no watch descriptor. Refresh all watches. */
            if (ev[i].wd >= 0 && en->count < EMUL_NQUEUE)
                en->queue[en->count++] = ev[i];
            else
                en->overflow = TRUE;
        }
        Signal(en->handler, 1UL << en->sigbit);
    }

    /* Cleanup can free en and its signal once we release the lock. */
    en->running = FALSE;
    Signal(en->handler, 1UL << en->sigbit);
    ReleaseSemaphore(&en->lock);
}

static struct emul_notify *notify_init(void)
{
    struct emul_notify *en;

    if (!(en = AllocVec(sizeof(*en), MEMF_PUBLIC | MEMF_CLEAR)))
        return NULL;

    NEWLIST((struct List *)&en->watches);
    NEWLIST((struct List *)&en->outstanding);
    InitSemaphore(&en->lock);
    en->handler = FindTask(NULL);
    en->sigbit = -1;

    if ((en->fd = EmulNotify_Init()) >= 0 &&
        (en->replyport = CreateMsgPort()) &&
        (en->sigbit = AllocSignal(-1)) != -1)
    {
        en->running = TRUE;
        if (NewCreateTask(TASKTAG_PC, notify_reader,
                          TASKTAG_NAME, "emul-handler notify",
                          TASKTAG_ARG1, en, TAG_DONE))
            return en;
    }

    if (en->sigbit != -1)
        FreeSignal(en->sigbit);
    if (en->replyport)
        DeleteMsgPort(en->replyport);
    if (en->fd >= 0)
        EmulNotify_Close(en->fd);
    FreeVec(en);
    return NULL;
}

static void notify_send(struct emul_notify *en, struct emul_nreq *req)
{
    struct NotifyRequest *nr = req->nr;
    struct emul_nmsg *m;

    if (nr->nr_Flags & NRF_SEND_SIGNAL)
    {
        Signal(nr->nr_stuff.nr_Signal.nr_Task, 1UL << nr->nr_stuff.nr_Signal.nr_SignalNum);
        return;
    }

    if (!(nr->nr_Flags & NRF_SEND_MESSAGE))
        return;

    if ((nr->nr_Flags & NRF_WAIT_REPLY) && nr->nr_MsgCount > 0)
    {
        req->pending = TRUE;
        return;
    }

    if (!(m = AllocVec(sizeof(*m), MEMF_PUBLIC | MEMF_CLEAR)))
        return;

    m->msg.nm_ExecMessage.mn_ReplyPort = en->replyport;
    m->msg.nm_ExecMessage.mn_Length = sizeof(struct NotifyMessage);
    m->msg.nm_Class = NOTIFY_CLASS;
    m->msg.nm_Code = NOTIFY_CODE;
    m->msg.nm_NReq = nr;
    m->req = req;
    AddTail((struct List *)&en->outstanding, (struct Node *)&m->node);
    nr->nr_MsgCount++;
    PutMsg(nr->nr_stuff.nr_Msg.nr_Port, &m->msg.nm_ExecMessage);
}

static void notify_replies(struct emul_notify *en)
{
    struct Message *msg;

    while ((msg = GetMsg(en->replyport)))
    {
        struct emul_nmsg *m = (struct emul_nmsg *)msg;
        struct emul_nreq *req = m->req;

        Remove((struct Node *)&m->node);
        if (req)
        {
            req->nr->nr_MsgCount--;
            if (req->pending && req->nr->nr_MsgCount == 0)
            {
                req->pending = FALSE;
                notify_send(en, req);
            }
        }
        FreeVec(m);
    }
}

static void notify_events(struct emul_notify *en)
{
    struct emul_nevent ev[EMUL_NQUEUE];
    struct emul_nwatch *w;
    struct emul_nreq *req;
    int n, i;
    BOOL overflow;

    ObtainSemaphore(&en->lock);
    n = en->count;
    CopyMem(en->queue, ev, n * sizeof(struct emul_nevent));
    en->count = 0;
    overflow = en->overflow;
    en->overflow = FALSE;
    ReleaseSemaphore(&en->lock);

    ForeachNode(&en->watches, w)
    {
        ForeachNode(&w->reqs, req)
        {
            BOOL hit = overflow;

            for (i = 0; i < n && !hit; i++)
            {
                if (ev[i].wd == w->wd &&
                    (!req->filename || (!ev[i].dir && !strcmp(ev[i].name, req->filename))))
                    hit = TRUE;

                /* The directory itself deleted or moved away */
                else if (req->parent && ev[i].wd == req->parent->wd && !ev[i].dir &&
                         !strcmp(ev[i].name, req->dirname))
                    hit = TRUE;
            }
            if (hit)
                notify_send(en, req);
        }
    }
}

/* The watch of an inotify descriptor, a new one if there is none yet:
   inotify returns the same descriptor for the same directory */
static struct emul_nwatch *notify_watch(struct emul_notify *en, int wd)
{
    struct emul_nwatch *w;

    ForeachNode(&en->watches, w)
        if (w->wd == wd)
            return w;
    if (!(w = AllocVec(sizeof(*w), MEMF_PUBLIC | MEMF_CLEAR)))
    {
        EmulNotify_RmWatch(en->fd, wd);
        return NULL;
    }
    w->wd = wd;
    NEWLIST((struct List *)&w->reqs);
    AddTail((struct List *)&en->watches, (struct Node *)&w->node);
    return w;
}

/* A watch no request uses, also not as a parent, goes */
static void notify_watch_release(struct emul_notify *en, struct emul_nwatch *w)
{
    if (!IsListEmpty((struct List *)&w->reqs) || w->parents)
        return;
    EmulNotify_RmWatch(en->fd, w->wd);
    Remove((struct Node *)&w->node);
    FreeVec(w);
}

/* A directory also watches its parent, which hears the deletion of a
   directory a process still has open at once (no parent: nothing) */
static void notify_add_parent(struct emul_notify *en, struct emul_nreq *req, const char *host)
{
    const char *slash = strrchr(host, '/');
    char *parent;
    int wd, len;

    if (!slash || !slash[1] || !(req->dirname = AllocVec(strlen(slash + 1) + 1, MEMF_ANY)))
        return;
    strcpy(req->dirname, slash + 1);
    len = (slash == host) ? 1 : slash - host;
    if ((parent = AllocVec(len + 1, MEMF_ANY)))
    {
        CopyMem(host, parent, len);
        parent[len] = 0;
        if ((wd = EmulNotify_AddParentWatch(en->fd, parent)) >= 0 && (req->parent = notify_watch(en, wd)))
            req->parent->parents++;
        FreeVec(parent);
    }
    if (!req->parent)
    {
        FreeVec(req->dirname);
        req->dirname = NULL;
    }
}

static LONG notify_add(struct filehandle *fhv, struct NotifyRequest *nr, SIPTR *err)
{
    struct emul_notify *en = fhv->notify;
    struct emul_nwatch *w;
    struct emul_nreq *req;
    char *full = (char *)nr->nr_FullName, *rel, *host, *slash;
    int wd, len;

    if (!en || !full)
    {
        *err = ERROR_ACTION_NOT_KNOWN;
        return DOSFALSE;
    }

    /* "VOLUME:path" relative to this volume's host directory */
    rel = strchr(full, ':');
    rel = rel ? rel + 1 : full;
    len = strlen(fhv->hostname) + 1 + strlen(rel) + 1;
    if (!(host = AllocVec(len, MEMF_ANY)) ||
        !(req = AllocVec(sizeof(*req), MEMF_PUBLIC | MEMF_CLEAR)))
    {
        FreeVec(host);
        *err = ERROR_NO_FREE_STORE;
        return DOSFALSE;
    }
    strcpy(host, fhv->hostname);
    if (*rel)
    {
        if (host[strlen(host) - 1] != '/')
            strcat(host, "/");
        HostNameFromAmiga(strcat(host, rel) + strlen(fhv->hostname));
    }
    while (strlen(host) > 1 && host[strlen(host) - 1] == '/')
        host[strlen(host) - 1] = 0;

    /* A file (or a name that does not exist yet): watch its directory */
    if (!EmulNotify_IsDir(host) && (slash = strrchr(host, '/')))
    {
        req->filename = AllocVec(strlen(slash + 1) + 1, MEMF_ANY);
        if (req->filename)
            strcpy(req->filename, slash + 1);
        if (slash == host)
            slash[1] = 0;
        else
            *slash = 0;
    }

    if ((wd = EmulNotify_AddWatch(en->fd, host)) < 0 || !(w = notify_watch(en, wd)))
    {
        FreeVec(host);
        FreeVec(req->filename);
        FreeVec(req);
        *err = (wd < 0) ? ERROR_OBJECT_NOT_FOUND : ERROR_NO_FREE_STORE;
        return DOSFALSE;
    }

    req->nr = nr;
    req->watch = w;
    AddTail((struct List *)&w->reqs, (struct Node *)&req->node);
    if (!req->filename)
        notify_add_parent(en, req, host);
    FreeVec(host);

    if (nr->nr_Flags & NRF_NOTIFY_INITIAL)
        notify_send(en, req);

    *err = 0;
    return DOSTRUE;
}

static void notify_remove(struct filehandle *fhv, struct NotifyRequest *nr)
{
    struct emul_notify *en = fhv->notify;
    struct emul_nwatch *w, *parent;
    struct emul_nreq *req;
    struct emul_nmsg *m;

    if (!en)
        return;

    ForeachNode(&en->watches, w)
    {
        ForeachNode(&w->reqs, req)
        {
            if (req->nr != nr)
                continue;

            /* Messages still out are replied by EndNotify() */
            ForeachNode(&en->outstanding, m)
            {
                struct emul_nmsg *real = (struct emul_nmsg *)((UBYTE *)m - offsetof(struct emul_nmsg, node));
                if (real->req == req)
                    real->req = NULL;
            }

            Remove((struct Node *)&req->node);
            parent = req->parent;
            if (parent)
                parent->parents--;
            FreeVec(req->filename);
            FreeVec(req->dirname);
            FreeVec(req);

            /* (a directory linked into itself is its own parent) */
            notify_watch_release(en, w);
            if (parent && parent != w)
                notify_watch_release(en, parent);
            return;
        }
    }
}

static void notify_cleanup(struct emul_notify *en)
{
    if (!en)
        return;

    ObtainSemaphore(&en->lock);
    en->quit = TRUE;
    while (en->running)
    {
        ReleaseSemaphore(&en->lock);
        Wait(1UL << en->sigbit);
        ObtainSemaphore(&en->lock);
    }
    ReleaseSemaphore(&en->lock);

    notify_replies(en);
    EmulNotify_Close(en->fd);
    FreeSignal(en->sigbit);
    DeleteMsgPort(en->replyport);
    FreeVec(en);
}
#endif

#define FH_FROM(x) ((struct filehandle *)(x))
#define FH_FROM_LOCK(x) \
        ({ BPTR _x = (BPTR)x; \
           APTR _fh; \
           if (_x == BNULL) { \
             _fh = fhv; \
           } else { \
             _fh = (APTR)(((struct FileLock *)BADDR(_x))->fl_Key); \
           } \
           (struct filehandle *)_fh;\
         })

static void handlePacket(struct emulbase *emulbase, struct filehandle *fhv, struct MsgPort *mp, struct DosPacket *dp, struct DosLibrary *DOSBase)
{
    SIPTR Res1 = DOSFALSE;
    SIPTR Res2 = ERROR_UNKNOWN;
    struct filehandle *fh, *fh2;
    struct FileHandle *f;
    struct FileLock *fl, *fl2;
    struct InfoData *id;
  
    DB2(bug("[emul] Got command %u\n", dp->dp_Type));

    switch(dp->dp_Type)
    {
    case ACTION_FINDINPUT:
    case ACTION_FINDOUTPUT:
    case ACTION_FINDUPDATE:
        f = BADDR(dp->dp_Arg1);
        fh2 = FH_FROM_LOCK(dp->dp_Arg2);

        DCMD(bug("[emul] %p ACTION_FIND%s: %p, %p, %b\n", fhv, (dp->dp_Type == ACTION_FINDINPUT) ? "INPUT" : ((dp->dp_Type == ACTION_FINDOUTPUT) ? "OUTPUT" : "UPDATE"), fh, fh2, dp->dp_Arg3));
        Res2 = open_(emulbase, fhv, &fh2, AROS_BSTR_ADDR(dp->dp_Arg3), ACCESS_WRITE, dp->dp_Type, 0, FALSE);

        if (Res2 == 0)
        {
            f->fh_Arg1 = (SIPTR)fh2;
            if (fh2 != fhv)
                fh2->locks++;
            Res1 = DOSTRUE;
        }
        else
            Res1 = DOSFALSE;

        break;

    case ACTION_END:
        fh = FH_FROM(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_END\n", fhv, fh));
        if (fh != fhv) {
            fh->locks--;
            if (!fh->locks)
                free_lock(emulbase, fh);
        }
        Res2 = 0;
        Res1 = DOSTRUE;
        break;

    case ACTION_READ:
        fh = FH_FROM(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_READ\n", fhv, fh));

        if (fh->type & FHD_FILE)
        {
            Res1 = DoRead(emulbase, fh, (APTR)dp->dp_Arg2, dp->dp_Arg3, &Res2);
        }
        else {
            Res1 = -1;
            Res2 = ERROR_OBJECT_WRONG_TYPE;
        }
        break;

    case ACTION_WRITE:
        fh = FH_FROM(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_WRITE\n", fhv, fh));

        if (fh->type & FHD_FILE)
        {
            Res1 = DoWrite(emulbase, fh, (APTR)dp->dp_Arg2, dp->dp_Arg3, &Res2);
        } else {
            Res1 = -1;
            Res2 = ERROR_OBJECT_WRONG_TYPE;
        }
        break;

#ifdef AXRT_FIB_SIZE64
    /* AmigaOS 4 compatible 64-bit position and size (Seek64(), SetFileSize64()) */
    case ACTION_CHANGE_FILE_POSITION64:
    case ACTION_GET_FILE_POSITION64:
        fh = FH_FROM(dp->dp_Arg1);
        if (fh->type != FHD_FILE)
        {
            Res1 = (dp->dp_Type == ACTION_GET_FILE_POSITION64) ? -1 : DOSFALSE;
            Res2 = ERROR_OBJECT_WRONG_TYPE;
        }
        else if (dp->dp_Type == ACTION_GET_FILE_POSITION64)
        {
            /* DoSeek() returns the position before the move */
            Res1 = DoSeek(emulbase, fh, 0, OFFSET_CURRENT, &Res2);
            if (Res1 != -1)
                Res2 = 0;
        }
        else
        {
            Res1 = (DoSeek(emulbase, fh, dp->dp_Arg2, dp->dp_Arg3, &Res2) == -1) ? DOSFALSE : DOSTRUE;
            if (Res1)
                Res2 = 0;
        }
        break;

    case ACTION_CHANGE_FILE_SIZE64:
        fh = FH_FROM(dp->dp_Arg1);
        if (fh->type == FHD_FILE)
            Res1 = (DoSetSize(emulbase, fh, dp->dp_Arg2, dp->dp_Arg3, &Res2) == -1) ? DOSFALSE : DOSTRUE;
        else {
            Res1 = DOSFALSE;
            Res2 = ERROR_OBJECT_WRONG_TYPE;
        }
        break;

    case ACTION_GET_FILE_SIZE64:
        fh = FH_FROM(dp->dp_Arg1);
        if (fh->type == FHD_FILE) {
            Res1 = DoEntrySize64(emulbase, fh, NULL);
            Res2 = 0;
        } else {
            Res1 = -1;
            Res2 = ERROR_OBJECT_WRONG_TYPE;
        }
        break;
#endif

    case ACTION_SEEK:
        fh = FH_FROM(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_SEEK %p, mode %ld, offset %lu\n", fhv, fh, dp->dp_Arg3, dp->dp_Arg2));

        if (fh->type == FHD_FILE)
            Res1 = DoSeek(emulbase, fh, dp->dp_Arg2, dp->dp_Arg3, &Res2);
        else {
            Res1 = DOSFALSE;
            Res2 = ERROR_OBJECT_WRONG_TYPE;
        }

        break;

    case ACTION_SET_FILE_SIZE:
        fh = FH_FROM(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_SET_FILE_SIZE: %p, mode %ld, offset %ld\n", fhv, fh, dp->dp_Arg3, dp->dp_Arg2));

        Res1 = DoSetSize(emulbase, fh, dp->dp_Arg2, dp->dp_Arg3, &Res2);
        if (Res2 != 0) {
           Res1 = -1;
        }
        break;

    case ACTION_SAME_LOCK:
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        fh2 = FH_FROM_LOCK(dp->dp_Arg2);

        DCMD(bug("[emul] %p ACTION_SAME_LOCK: %p, %p\n", fhv, fh, fh2));
        DSAME(bug("[emul] Paths: %s, %s\n", fh->hostname, fh2->hostname));

        Res2 = 0;
        /* DOSTRUE means 'Same', DOSFALSE means 'Different' */
        Res1 = strcasecmp(fh->hostname, fh2->hostname) ? DOSFALSE : DOSTRUE;

        DSAME(bug("[emul] Replying with 0x%p, %ld\n", Res1, Res2));
        break;

    case ACTION_EXAMINE_FH:
        fh = FH_FROM(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_EXAMINE_FH: %p, fib %p\n", fhv, fh, BADDR(dp->dp_Arg2)));
        Res2 = examine(emulbase, fh, (struct FileInfoBlock *)BADDR(dp->dp_Arg2));
        Res1 = (Res2 == 0) ? DOSTRUE : DOSFALSE;
        break;

    case ACTION_EXAMINE_OBJECT:
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_EXAMINE_OBJECT: %p, fib %p\n", fhv, fh, BADDR(dp->dp_Arg2)));
        Res2 = examine(emulbase, fh, (struct FileInfoBlock *)BADDR(dp->dp_Arg2));
        Res1 = (Res2 == 0) ? DOSTRUE : DOSFALSE;
        break;

    case ACTION_EXAMINE_NEXT:
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_EXAMINE_NEXT: %p, fib %p (key %d)\n", fhv, fh, BADDR(dp->dp_Arg2), ((struct FileInfoBlock *)BADDR(dp->dp_Arg2))->fib_DiskKey));
        Res2 = DoExamineNext(emulbase, (struct filehandle *)fh, (struct FileInfoBlock *)BADDR(dp->dp_Arg2));
        Res1 = (Res2 == 0) ? DOSTRUE : DOSFALSE;
        break;

    case ACTION_EXAMINE_ALL:
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_EXAMINE_ALL: %p\n", fhv, fh));
        Res2 = DoExamineAll(emulbase, fh, (APTR)dp->dp_Arg2, BADDR(dp->dp_Arg5),
                            dp->dp_Arg3, dp->dp_Arg4, DOSBase);
        Res1 = (Res2 == 0) ? DOSTRUE : DOSFALSE;
        break;
          
    case ACTION_EXAMINE_ALL_END:
        /* Just rewind */
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_EXAMINE_ALL_END: %p\n", fhv, fh));
        Res2 = DoRewindDir(emulbase, (struct filehandle *)fh);
        Res1 = (Res2 == 0) ? DOSTRUE : DOSFALSE;
        break;
          
    case ACTION_CREATE_DIR:
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_CREATE_DIR: %p, %b\n", fhv, fh, dp->dp_Arg2));

        fl = AllocMem(sizeof(*fl), MEMF_ANY | MEMF_CLEAR);
        if (!fl) {
            Res2 = ERROR_NO_FREE_STORE;
            Res1 = DOSFALSE;
            break;
        }

        Res2 = create_dir(emulbase, &fh, AROS_BSTR_ADDR(dp->dp_Arg2),
                  FIBF_GRP_EXECUTE | FIBF_GRP_READ |
                  FIBF_OTR_EXECUTE | FIBF_OTR_READ);
        Res1 = (Res2 == 0) ? DOSTRUE : DOSFALSE;
        if (Res1 != DOSTRUE) {
            FreeMem(fl, sizeof(*fl));
            break;
        }

        /* Make a lock */
        fl->fl_Link   = BNULL;
        fl->fl_Key    = (IPTR)fh;
        fl->fl_Access = ACCESS_READ;
        fl->fl_Task   = mp;
        fl->fl_Volume = MKBADDR(fh->dl);
        if (fh != fhv)
            fh->locks++;
        Res2 = 0;
        Res1 = (SIPTR)fl;
        break;
    case ACTION_LOCATE_OBJECT:
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_LOCATE_OBJECT: %p, %b\n", fhv, fh, dp->dp_Arg2));

        fl = AllocMem(sizeof(*fl), MEMF_ANY | MEMF_CLEAR);
        if (!fl) {
            Res2 = ERROR_NO_FREE_STORE;
            Res1 = DOSFALSE;
            break;
        }

        Res2 = open_(emulbase, fhv, &fh, AROS_BSTR_ADDR(dp->dp_Arg2), dp->dp_Arg3, MODE_OLDFILE, 0755, TRUE);
        if (Res2) {
            Res1 = DOSFALSE;
            FreeMem(fl, sizeof(*fl));
            break;
        }

        /* Make a lock */
        fl->fl_Link   = BNULL;
        fl->fl_Key    = (IPTR)fh;
        fl->fl_Access = dp->dp_Arg3;
        fl->fl_Task   = mp;
        fl->fl_Volume = MKBADDR(fh->dl);
        if (fh != fhv)
            fh->locks++;
        Res2 = 0;
        Res1 = (SIPTR)fl;
        break;

    case ACTION_FH_FROM_LOCK:
        f = BADDR(dp->dp_Arg1);
        fh2 = FH_FROM_LOCK(dp->dp_Arg2);
        fl = BADDR(dp->dp_Arg2);
        DCMD(bug("[emul] %p ACTION_FH_FROM_LOCK: %p, lock %p\n", fhv, fh, fh2));

        f->fh_Arg1 = (SIPTR)fh2;

        if (fl)
            FreeMem(fl, sizeof(*fl));

        Res2 = 0;
        Res1 = DOSTRUE;
        break;

    case ACTION_COPY_DIR: /* DupLock */
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        fl = BADDR(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_COPY_DIR: %p\n", fhv, fh));

        fl2 = AllocMem(sizeof(*fl2), MEMF_ANY | MEMF_CLEAR);
        if (!fl2) {
            Res2 = ERROR_NO_FREE_STORE;
            Res1 = DOSFALSE;
            break;
        }

        CopyMem(fl, fl2, sizeof(*fl2));
        if (fh != fhv)
            fh->locks++;

        Res2 = 0;
        Res1 = (SIPTR)MKBADDR(fl2);
        break;

    case ACTION_COPY_DIR_FH: /* Dup */
        fh = FH_FROM(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_COPY_DIR_FH: %p\n", fhv, fh));

        fl = AllocMem(sizeof(*fl), MEMF_ANY | MEMF_CLEAR);
        if (!fl) {
            Res2 = ERROR_NO_FREE_STORE;
            Res1 = DOSFALSE;
            break;
        }

        /* Make a lock */
        fl->fl_Link   = BNULL;
        fl->fl_Key    = (IPTR)fh;
        fl->fl_Access = ACCESS_READ;
        fl->fl_Task   = mp;
        fl->fl_Volume = MKBADDR(fh->dl);
        if (fh != fhv)
            fh->locks++;

        Res2 = 0;
        Res1 = (SIPTR)MKBADDR(fl);
        break;

    case ACTION_FREE_LOCK:
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        fl = BADDR(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_FREE_LOCK: %p\n", fhv, fh));

        FreeMem(fl, sizeof(*fl));
        if (fh != fhv) {
            fh->locks--;
            if (!fh->locks)
                free_lock(emulbase, fh);
        }

        Res2 = 0;
        Res1 = DOSTRUE;
        break;

    case ACTION_MAKE_LINK:
        fh = FH_FROM_LOCK(dp->dp_Arg1);

        Res2 = ERROR_UNKNOWN;
        if (dp->dp_Arg4 == LINK_SOFT) {
                DCMD(bug("[emul] %p ACTION_MAKE_LINK: %p, dest \"%b\", src \"%b\"\n", fhv, fh, dp->dp_Arg2, dp->dp_Arg3));
                Res2 = create_softlink(emulbase, fh, AROS_BSTR_ADDR(dp->dp_Arg2), AROS_BSTR_ADDR(dp->dp_Arg3));
        } else if (dp->dp_Arg4 == LINK_HARD) {
                fh2 = FH_FROM_LOCK(dp->dp_Arg3);
                DCMD(bug("[emul] %p ACTION_MAKE_LINK: %p, dest \"%b\", src %p\n", fhv, fh, dp->dp_Arg2, fh2));
                Res2 = create_hardlink(emulbase, fh, AROS_BSTR_ADDR(dp->dp_Arg2), fh2);
        }

        Res1 = (Res2 == 0) ? DOSTRUE : DOSFALSE;
        break;
          
    case ACTION_RENAME_OBJECT:
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        fh2 = FH_FROM_LOCK(dp->dp_Arg3);
        DCMD(bug("[emul] %p ACTION_RENAME_OBJECT: %p, \"%b\" => %p, \"%b\"\n", fhv, fh, dp->dp_Arg2, fh2, dp->dp_Arg4));
        Res2 = rename_object(emulbase, fh, AROS_BSTR_ADDR(dp->dp_Arg2), fh2, AROS_BSTR_ADDR(dp->dp_Arg4));

        Res1 = (Res2 == 0) ? DOSTRUE : DOSFALSE;
        break;
          
    case ACTION_READ_LINK:
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_READ_LINK: %p\n", fhv, fh));
        Res1 = dp->dp_Arg4;
        Res2 = read_softlink(emulbase, fh, (APTR)dp->dp_Arg2, (APTR)dp->dp_Arg3, &Res1, DOSBase);
        break;
          
    case ACTION_DELETE_OBJECT:
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_DELETE_OBJECT: %p\n", fhv, fh));
        Res2 = delete_object(emulbase, fh, AROS_BSTR_ADDR(dp->dp_Arg2));
        Res1 = (Res2 == 0) ? DOSTRUE : DOSFALSE;
        break;
          
    case ACTION_SET_PROTECT:
        /* dp_Arg1 is unused */
        fh = FH_FROM_LOCK(dp->dp_Arg2);
        DCMD(bug("[emul] %p ACTION_SET_PROTECT: %p\n", fhv, fh));
        Res2 = set_protect(emulbase, fh, AROS_BSTR_ADDR(dp->dp_Arg3), dp->dp_Arg4);
        Res1 = (Res2 == 0) ? DOSTRUE : DOSFALSE;
        break;

#ifdef AXRT_XATTR
    case ACTION_SET_COMMENT:
        /* dp_Arg1 is unused */
        fh = FH_FROM_LOCK(dp->dp_Arg2);
        DCMD(bug("[emul] %p ACTION_SET_COMMENT: %p\n", fhv, fh));
        Res2 = set_comment(emulbase, fh, AROS_BSTR_ADDR(dp->dp_Arg3), AROS_BSTR_ADDR(dp->dp_Arg4));
        Res1 = (Res2 == 0) ? DOSTRUE : DOSFALSE;
        break;
#endif
          
    case ACTION_PARENT:
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_PARENT: %p\n", fhv, fh));

        if (fh == fhv) {
            Res1 = 0;
            Res2 = 0;
            break;
        }

        fl = AllocMem(sizeof(*fl), MEMF_ANY | MEMF_CLEAR);
        if (!fl) {
            Res2 = ERROR_NO_FREE_STORE;
            Res1 = DOSFALSE;
            break;
        }

        Res2 = parent_dir(emulbase, fhv, &fh);
        if (Res2) {
            FreeMem(fl, sizeof(*fl));
            Res1 = DOSFALSE;
            break;
        }

        /* Make a lock */
        fl->fl_Link   = BNULL;
        fl->fl_Key    = (IPTR)fh;
        fl->fl_Access = ACCESS_READ;
        fl->fl_Task   = mp;
        fl->fl_Volume = MKBADDR(fh->dl);
        if (fh != fhv)
            fh->locks++;

        Res1 = (SIPTR)MKBADDR(fl);
        Res2 = 0;
        break;
          
    case ACTION_PARENT_FH:
        fh = FH_FROM(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_PARENT_FH: %p\n", fhv, fh));

        if (fh == fhv) {
            Res1 = 0;
            Res2 = 0;
            break;
        }

        fl = AllocMem(sizeof(*fl), MEMF_ANY | MEMF_CLEAR);
        if (!fl) {
            Res2 = ERROR_NO_FREE_STORE;
            Res1 = DOSFALSE;
            break;
        }

        Res2 = parent_dir(emulbase, fhv, &fh);
        if (Res2) {
            FreeMem(fl, sizeof(*fl));
            Res1 = DOSFALSE;
            break;
        }

        /* Make a lock */
        fl->fl_Link   = BNULL;
        fl->fl_Key    = (IPTR)fh;
        fl->fl_Access = ACCESS_READ;
        fl->fl_Task   = mp;
        fl->fl_Volume = MKBADDR(fh->dl);
        if (fh != fhv)
            fh->locks++;

        Res1 = (SIPTR)MKBADDR(fl);
        Res2 = 0;
        break;

    case ACTION_IS_FILESYSTEM:
        DCMD(bug("[emul] %p ACTION_IS_FILESYSTEM:\n", fhv));
        Res2 = 0;
        Res1 = DOSTRUE;
        break;
  
    case ACTION_INFO:
        fh = FH_FROM_LOCK(dp->dp_Arg1);
        id = BADDR(dp->dp_Arg2);
        DCMD(bug("[emul] %p ACTION_INFO:\n", fhv));
  
        Res2 = disk_info(emulbase, fh, id);
        Res1 = Res2 ? DOSFALSE : DOSTRUE;
        break;
  
    case ACTION_DISK_INFO:
        id = (struct InfoData *)BADDR(dp->dp_Arg1);
        DCMD(bug("[emul] %p ACTION_DISK_INFO:\n", fhv));

        Res2 = disk_info(emulbase, fhv, id);
        Res1 = Res2 ? DOSFALSE : DOSTRUE;
        break;

    case ACTION_SET_DATE:
        /* dp_Arg1 is unused */
        fh = FH_FROM_LOCK(dp->dp_Arg2);
        DCMD(bug("[emul] %p ACTION_SET_DATE: %p\n", fhv, fh));
        Res2 = set_date(emulbase, fh, AROS_BSTR_ADDR(dp->dp_Arg3), (struct DateStamp *)dp->dp_Arg4);
        Res1 = (Res2 == 0) ? DOSTRUE : DOSFALSE;
        break;

    case ACTION_SET_OWNER:
        /* pretend to have changed owner, avoids tons of error messages from e.g. tar */
        Res1 = DOSTRUE;
        break;

#ifdef AXRT_INOTIFY
    case ACTION_ADD_NOTIFY:
        Res1 = notify_add(fhv, (struct NotifyRequest *)dp->dp_Arg1, &Res2);
        break;

    case ACTION_REMOVE_NOTIFY:
        notify_remove(fhv, (struct NotifyRequest *)dp->dp_Arg1);
        Res1 = DOSTRUE;
        Res2 = 0;
        break;
#endif

/* FIXME: not supported yet
    case ACTION_SET_COMMENT:
    case ACTION_MORE_CACHE:
    case ACTION_WAIT_CHAR:
  */
    default:
        DCMD(bug("[emul] Unknown action %lu\n", dp->dp_Type));
        Res2 = ERROR_ACTION_NOT_KNOWN;
        Res1 = DOSFALSE;
        break;
    }

    /* Set error code */
    DCMD(bug("[emul] Replying with 0x%p, %ld\n", Res1, Res2));

    ReplyPkt(dp, Res1, Res2);
}

static void EmulHandler_work(struct ExecBase *SysBase)
{
    struct DosLibrary *DOSBase;
    struct DosPacket *dp;
    struct DeviceNode *dn;
    struct FileSysStartupMsg *fssm;
    STRPTR devpath = NULL;
    struct MsgPort *mp;
    struct filehandle *fhv;
    struct emulbase *emulbase;
    const STRPTR hname = "emul-handler";

    DOSBase = (APTR)OpenLibrary("dos.library", 0);
    if (!DOSBase)
        return;

    mp = &((struct Process *)FindTask(NULL))->pr_MsgPort;

    /* Wait for startup message. */
    D(bug("EMUL: Waiting for startup...\n"));
    WaitPort(mp);
    dp = (struct DosPacket *)(GetMsg(mp)->mn_Node.ln_Name);

    D(bug("EMUL: Open resource\n"));
    emulbase = OpenResource(hname);
    if (!emulbase)
    {
        D(bug("EMUL: FATAL - can't find myself\n"));
        ReplyPkt(dp, DOSFALSE, ERROR_INVALID_RESIDENT_LIBRARY);
        return;
    }

    /* emul-handler is really a .resource. This causes the problem that the startup code is not put
     * at the beginning of module, making RunHandler not being able to "start" the handler if it
     * is loaded at a later date (for example by "mount home:"). Making the module resident is
     * a workaround for this problem. The full solution would most likely mean separating most of
     * the code to real .resource and then building a thin "real handler" emul-handler on top of
     * that resource.
     */
    if (FindSegment(hname, NULL, TRUE) == BNULL)
        AddSegment(hname, CreateSegList(EmulHandlerMain), CMD_INTERNAL);


    fssm = BADDR(dp->dp_Arg2);
    if (fssm)
        devpath = AROS_BSTR_ADDR(fssm->fssm_Device);

    fhv = new_volume(emulbase, devpath, mp, DOSBase);
    if (!fhv)
    {
        D(bug("EMUL: FATAL - can't create the inital volume \"%s\"\n", devpath));
        ReplyPkt(dp, DOSFALSE, ERROR_NO_FREE_STORE);
        return;
    }

    /* Now, once we know all is well with the world,
     * we tell DOS that we're the handler for this
     * DeviceNode
     */
    dn = BADDR(dp->dp_Arg3);
    dn->dn_Task = mp;

    ReplyPkt(dp, DOSTRUE, 0);

    fhv->locks = 1;
#ifdef AXRT_INOTIFY
    {
        struct emul_notify *en = notify_init();
        struct Message *msg;

        fhv->notify = en;
        while (fhv->locks)
        {
            ULONG mask = 1UL << mp->mp_SigBit, sigs;

            if (en)
                mask |= (1UL << en->sigbit) | (1UL << en->replyport->mp_SigBit);
            sigs = Wait(mask);

            if (en)
            {
                if (sigs & (1UL << en->replyport->mp_SigBit))
                    notify_replies(en);
                if (sigs & (1UL << en->sigbit))
                    notify_events(en);
            }

            while (fhv->locks && (msg = GetMsg(mp)))
            {
                dp = (struct DosPacket *)msg->mn_Node.ln_Name;
                handlePacket(emulbase, fhv, mp, dp, DOSBase);
            }
        }
        fhv->notify = NULL;
        notify_cleanup(en);
    }
#else
    while (fhv->locks)
    {
        dp = WaitPkt();
        handlePacket(emulbase, fhv, mp, dp, DOSBase);
    }
#endif

    D(bug("EMUL: Closing volume %s\n", fhv->volumename));
    RemDosEntry(fhv->dl);
    free_lock(emulbase, fhv);
    CloseLibrary((APTR)DOSBase);
}

AROS_PROCH(EmulHandlerMain, argptr, argstr, SysBase)
{
    AROS_PROCFUNC_INIT

    EmulHandler_work(SysBase);

    return RETURN_OK;

    AROS_PROCFUNC_EXIT
}

