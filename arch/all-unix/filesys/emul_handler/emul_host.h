#ifndef RESOURCES_EMUL_HOST_H
#define RESOURCES_EMUL_HOST_H

#include <exec/libraries.h>
#include <hidd/unixio.h>
#include <oop/oop.h>

struct LibCInterface;

/* Host change notification for ACTION_ADD_NOTIFY (AxRT, Linux inotify). Defined
   here because both the common handler code and this directory include it. */
#define AXRT_INOTIFY

/* File comments and the protection bits a Unix mode cannot hold are kept in
   extended attributes (AxRT) */
#define AXRT_XATTR

/* Files over 2 GiB: fib_Size holds at most 0x7FFFFFFF, and the private
   fib_Reserved carries the full size: a ULONG FIB_SIZE64_MAGIC followed by
   the UQUAD size (both in host byte order) */
#define AXRT_FIB_SIZE64
#define FIB_SIZE64_MAGIC 0x53363421

/* RAM: as the volume "RAM Disk" on the host directory the runtime start-up
   passes in AXRT_RAM_MOUNT (AxRT, rt_startup.c) */
#define AXRT_RAM_DISK

struct PlatformHandle
{
    ULONG dirpos;       /* Directory search position for Android */
    long  dirpos_first; /* Pointing to first dir entry for use by seekdir */
    int   write_later;  /* AxRT: file opened read-only for MODE_OLDFILE, opened
                           for writing at its first write (DoWrite(), DoSetSize()) */
};

struct Emul_PlatformData
{
    OOP_Object		 *unixio;	  /* UnixIO object	     */
    struct LibCInterface *SysIFace;	  /* Libc interface	     */
    struct Library	 *em_OOPBase;	  /* Library bases	     */
    struct UnixIOBase	 *em_UnixIOBase;
    struct Library 	 *em_UtilityBase;
};

/* Remove this later in the ABIv1 development cycle */
#define OOPBase     (emulbase->pdata.em_OOPBase)
#define UtilityBase (emulbase->pdata.em_UtilityBase)

#endif /* RESOURCES_EMUL_HOST_H */
