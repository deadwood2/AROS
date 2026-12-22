#ifndef DOS_HOSTNAMES_H
#define DOS_HOSTNAMES_H

/*
 * AxRT: names of the host file system in AmigaDOS paths.
 *
 * AmigaDOS reads ':' as the end of a volume name and has no escape for it,
 * but Linux names may hold ':'. The emul-handler gives every ':' of a host
 * name to AmigaDOS as U+F03A, a character of the Unicode private use area
 * (Cygwin maps the characters that Windows names cannot hold in the same
 * way), and turns U+F03A in a name it gets back into ':'. graphics.library
 * draws U+F03A as ':'. A host name that holds U+F03A itself comes back
 * with ':'.
 *
 * Code that passes paths between AmigaDOS and the host uses these helpers:
 * HostNameToAmiga() for the part of a host path after the volume,
 * HostNameFromAmiga() before a path goes to the host.
 */

#include <stddef.h>
#include <string.h>

#define HOSTNAME_COLON      0xF03A         /* the character for ':' */
#define HOSTNAME_COLON_UTF8 "\xef\x80\xba" /* its UTF-8 bytes */
#define HOSTNAME_COLON_SIZE 3

/* Is text at a U+F03A? (stops at the end of the string) */
static inline int HostNameColonAt(const char *text)
{
    return text[0] == '\xef' && text[1] == '\x80' && text[2] == '\xba';
}

/* The length of host text as AmigaDOS text, without the 0 */
static inline size_t HostNameAmigaLength(const char *host)
{
    size_t len = 0;

    for (; *host; host++)
        len += *host == ':' ? HOSTNAME_COLON_SIZE : 1;
    return len;
}

/* Host text as AmigaDOS text in out (size bytes): every ':' becomes U+F03A.
   As snprintf(): the whole length, and out holds what fits with a 0 (never
   part of a U+F03A) */
static inline size_t HostNameToAmiga(char *out, size_t size, const char *host)
{
    size_t len = 0, used = 0;
    int full = size == 0;

    for (; *host; host++)
    {
        size_t n = *host == ':' ? HOSTNAME_COLON_SIZE : 1;

        if (!full && used + n < size)
        {
            memcpy(out + used, n == 1 ? host : HOSTNAME_COLON_UTF8, n);
            used += n;
        }
        else
            full = 1;
        len += n;
    }
    if (size)
        out[used] = 0;
    return len;
}

/* AmigaDOS text as host text, in place: every U+F03A becomes ':'. The new
   length (never longer) */
static inline size_t HostNameFromAmiga(char *text)
{
    char *in = text, *out = text;

    while (*in)
    {
        if (HostNameColonAt(in))
        {
            *out++ = ':';
            in += HOSTNAME_COLON_SIZE;
        }
        else
            *out++ = *in++;
    }
    *out = 0;
    return out - text;
}

#endif /* DOS_HOSTNAMES_H */
