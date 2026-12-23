/*
    Copyright (C) 1995-2011, The AROS Development Team. All rights reserved.

    Desc: Pattern matching and parsing functionality
*/

#include <exec/memory.h>
#include <proto/exec.h>
#include <proto/utility.h>
#include <proto/dos.h>
#include <dos/dosextens.h>
#include <dos/dosasl.h>
#include <graphics/utf8text.h>

#include "dos_intern.h"

/*
  AxRT: text is UTF-8, and a character is a complete UTF-8 sequence or one
  byte that belongs to none. A compiled pattern keeps every byte of a
  character beyond ASCII clear of the tokens P_ANY to P_REPEND (0x80-0x8a),
  so the scans below still find tokens byte by byte: a sequence keeps its
  lead byte and sets bit 6 in the others, and any other byte follows
  PC_LOW or PC_HIGH, with bit 6 set.
*/
#define PC_LOW  0xc0 /* A byte 0x80-0xbf follows */
#define PC_HIGH 0xc1 /* A byte 0xc0-0xff follows */

#define CHARLEN(s) UTF8Char((const char *)(s), 4)

/* Stores the character at text in the compiled pattern at *dest, below
   limit. Returns the bytes of text it takes, 0 when the pattern is full. */
static ULONG put_patchar(CONST_STRPTR text, STRPTR *dest, CONST_STRPTR limit,
                         BOOL useCase, struct DosLibrary *DOSBase)
{
    UBYTE c = text[0];
    ULONG n = UTF8Sequence((const char *)text, 4), i;
    STRPTR d = *dest;

    if (limit - d < (n ? n : 2))
        return 0;
    if (n == 1)
        *d++ = useCase ? c : ToUpper(c);
    else if (n)
    {
        *d++ = c;
        for (i = 1; i < n; i++)
            *d++ = text[i] | 0x40;
    }
    else
    {
        *d++ = c < 0xc0 ? PC_LOW : PC_HIGH;
        *d++ = c | 0x40;
        n = 1;
    }
    *dest = d;
    return n;
}

/* Copies the character at pat, in a compiled pattern, to ch as a string.
   Returns the bytes it takes in the pattern. */
static ULONG get_patchar(CONST_STRPTR pat, UBYTE ch[5])
{
    UBYTE c = pat[0];
    ULONG n, i;

    if (c == PC_LOW || c == PC_HIGH)
    {
        ch[0] = c == PC_LOW ? pat[1] & ~0x40 : pat[1];
        ch[1] = 0;
        return 2;
    }
    n = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
    ch[0] = c;
    for (i = 1; i < n; i++)
        ch[i] = pat[i] & ~0x40;
    ch[n] = 0;
    return n;
}

/* <0, 0 or >0 as character a sorts before, with or after the character at
   str. Without useCase two single bytes compare in upper case, as AmigaDOS
   compares them, and other characters as Strnicmp() folds them. */
static LONG charcmp(CONST_STRPTR a, CONST_STRPTR str, BOOL useCase,
                    struct DosLibrary *DOSBase)
{
    ULONG na = CHARLEN(a), ns = CHARLEN(str), i;

    if (!useCase && na == 1 && ns == 1)
        return (LONG)ToUpper(a[0]) - (LONG)ToUpper(str[0]);
    if (!useCase)
        return Strnicmp(a, str, na);
    for (i = 0; i < na && i < ns; i++)
        if (a[i] != str[i])
            return (LONG)a[i] - (LONG)str[i];
    return (LONG)na - (LONG)ns;
}

/* Whether the character at str is in the class at *pat, which ends at the
   closing P_CLASS. Leaves *pat after it. */
static BOOL inclass(CONST_STRPTR *pat, CONST_STRPTR str, BOOL useCase,
                    struct DosLibrary *DOSBase)
{
    CONST_STRPTR p = *pat;
    UBYTE a[5], b[5];
    BOOL in = FALSE;

    while (*str && !in && *p != P_CLASS)
    {
        p += get_patchar(p, a);
        if (*p != '-')
            in = charcmp(a, str, useCase, DOSBase) == 0;
        else if (*++p == P_CLASS)
            in = charcmp(a, str, useCase, DOSBase) <= 0;
        else
        {
            /* The end of a range is the next item as well */
            get_patchar(p, b);
            in = charcmp(a, str, useCase, DOSBase) <= 0 &&
                 charcmp(b, str, useCase, DOSBase) >= 0;
        }
    }
    while (*p++ != P_CLASS)
        ;
    *pat = p;
    return in;
}

/*
  A simple method for pattern matching with multiple wildcards:
  I use markers that consist of both a pointer into the string
  and one into the pattern. The marker simply follows the string
  and everytime it hits a wildcard it's split into two new markers
  (one to assume that the wildcard match has ended and one to assume
  that it continues). If a marker doesn't fit any longer it's
  removed and if all of them are gone the pattern mismatches.
  OTOH if any of the markers reaches the end of both the string
  and the pattern simultaneously the pattern matches the string.
*/

/*
 * INPUTS
 *
 *   pat      --  Pattern string (as returned by ParsePatternXXXX())
 *   str      --  The string to match against the pattern 'pat'
 *   case     --  Determines if the case is important or not
 *   DOSBase  --  dos.library base
 *
 */


BOOL patternMatch(CONST_STRPTR pat, CONST_STRPTR str, BOOL useCase,
                  struct DosLibrary *DOSBase)
{
    CONST_STRPTR  s;
    BOOL    match = FALSE;

    struct markerarray   ma;
    struct markerarray  *macur = &ma;
    struct markerarray  *cur2;

    LONG   macnt = 0;
    LONG   cnt2;

    ULONG  level;
    UBYTE  c, t, ch[5];

    LONG error;

#undef  ERROR
#define ERROR(a) { error = (a); goto end; }

    ma.next = ma.prev = NULL;

    while(TRUE)
    {
        switch(*pat)
        {
        case P_REPBEG: /* _#(_a), _#a_ or _#[_a] */
            PUSH(0, ++pat, str);
            level = 1;

            while(TRUE)
            {
                c = *pat++;

                if(c == P_REPBEG)
                {
                    level++;
                }
                else if(c == P_REPEND)
                {
                    if(!--level)
                    {
                        break;
                    }
                }
            }
            break;
            
        case P_REPEND: /* #(a_)_ */
            level = 1;

            while(TRUE)
            {
                c = *--pat;

                if(c == P_REPEND)
                {
                    level++;
                }
                else if(c == P_REPBEG)
                {
                    if(!--level)
                    {
                        break;
                    }
                }
            }
            break;
            
        case P_NOT: /* _~(_a) */
            s = ++pat;
            level = 1;

            while(TRUE)
            {
                c = *s++;

                if(c == P_NOT)
                {
                    level++;
                }
                else if(c == P_NOTEND)
                {
                    if(!--level)
                    {
                        break;
                    }
                }
            }

            PUSH(1, s, str);
            break;

        case P_NOTEND: /* ~(a_)_ */
            cnt2 = macnt;
            cur2 = macur;

            do
            {
                cnt2--;

                if(cnt2 < 0)
                {
                    cnt2 = 127;
                    cur2 = cur2->prev;
                }
            }while(!cur2->marker[cnt2].type);

            if(!*str)
            {
                macnt = cnt2;
                macur=cur2;
            }
            else if(str + CHARLEN(str) > cur2->marker[cnt2].str)
            {
                    cur2->marker[cnt2].str = str + CHARLEN(str);
            }
            
            POP(t, pat, str);

            if(t && *str)
            {
                PUSH(1, pat, str + CHARLEN(str));
            }

            break;

        case P_ORSTART: /* ( */
            s = ++pat;
            level = 1;

            while(TRUE)
            {
                c = *s++;

                if(c == P_ORSTART)
                {
                    level++;
                }
                else if(c == P_ORNEXT)
                {
                    if(level == 1)
                    {
                        PUSH(0, s, str);
                    }
                }
                else if(c == P_OREND)
                {
                    if(!--level)
                    {
                        break;
                    }
                }
            }
            
            break;
            
        case P_ORNEXT: /* | */
            pat++;
            level = 1;

            while(TRUE)
            {
                c = *pat++;

                if(c == P_ORSTART)
                {
                    level++;
                }
                else if(c == P_OREND)
                {
                    if(!--level)
                    {
                        break;
                    }
                }
            }
            
            break;
            
        case P_OREND: /* ) */
            pat++;
            break;

        case P_SINGLE: /* ? */
            pat++;

            if(*str)
            {
                str += CHARLEN(str);
            }
            else
            {
                POP(t, pat, str);
                
                if(t && *str)
                {
                    PUSH(1, pat, str + CHARLEN(str));
                }
            }

            break;

        case P_CLASS: /* [ */
            pat++;

            if(inclass(&pat, str, useCase, DOSBase))
            {
                str += CHARLEN(str);
            }
            else
            {
                POP(t, pat, str);

                if(t && *str)
                {
                    PUSH(1, pat, str + CHARLEN(str));
                }
            }

            break;

        case P_NOTCLASS: /* [~ */
            pat++;

            if(*str && !inclass(&pat, str, useCase, DOSBase))
            {
                str += CHARLEN(str);
            }
            else
            {
                POP(t, pat, str);

                if(t && *str)
                {
                    PUSH(1, pat, str + CHARLEN(str));
                }
            }

            break;

        case P_ANY: /* #? */
            /* This often used pattern has extra treatment to be faster */
            if(*str)
            {
                PUSH(0, pat, str + CHARLEN(str));
            }

            pat++;
            break;

        case 0:
            if(!*str)
            {
                match = TRUE;
                ERROR(0);
            }
            else
            {
                POP(t, pat, str);

                if(t && *str)
                {
                    PUSH(1, pat, str + CHARLEN(str));
                }
            }
            break;

        default:
            pat += get_patchar(pat, ch);

            if(*str && !charcmp(ch, str, useCase, DOSBase))
            {
                str += CHARLEN(str);
            }
            else
            {
                POP(t, pat, str);

                if(t && *str)
                {
                    PUSH(1, pat, str + CHARLEN(str));
                }
            }

            break;

        } /* switch(*pat) */
    } /* while(TRUE) */

 end:
    
    macur = ma.next;
    
    while(macur != NULL)
    {
        struct markerarray *next = macur->next;
        
        FreeMem(macur, sizeof(struct markerarray));
        macur = next;
    }
    
    SetIoErr(error);
    
    return match;
}


LONG patternParse(CONST_STRPTR Source, STRPTR Dest, LONG DestLength,
    BOOL useCase, struct DosLibrary *DOSBase)
{
    STRPTR  stack;
    STRPTR  end;
    UBYTE   a;
    ULONG   n;
    LONG    iswild = 0;

#undef ERROR
#define ERROR(a) { SetIoErr(a); return -1; }
    stack = end = Dest + DestLength;
#define PUT(a) { if(Dest >= stack) ERROR(ERROR_BUFFER_OVERFLOW); *Dest++ = (a); }
#define PUTCHAR(s) { if(!(n = put_patchar((s), &Dest, stack, useCase, DOSBase))) ERROR(ERROR_BUFFER_OVERFLOW); }
    
    if(!*Source)
    {
        PUT(0);
        return 0;
    }
    
    while(*Source)
    {
        switch(*Source++)
        {
        case '#':
            iswild = 1;
            
            switch(*Source)
            {
            case '?':
                Source++;
                PUT(P_ANY);
                break;

            case ')':
            case '\0':
                ERROR(ERROR_BAD_TEMPLATE);
                break;

            default:
                PUT(P_REPBEG);
                *--stack = P_REPEND;
                continue;
            }

            break;

        case '~':
            switch(*Source)
            {
            case '\0':
                a = Source[-1];
                PUT(useCase ? a : ToUpper(a));
                break;
                
            case ')':
                ERROR(ERROR_BAD_TEMPLATE);
                break;

            default:
                iswild = 1;
                PUT(P_NOT);
                *--stack = P_NOTEND;
                continue;
            }

            break;

        case '?':
            iswild = 1;
            PUT(P_SINGLE);
            continue;

        case '(':
            PUT(P_ORSTART);
            *--stack = P_OREND;
            continue;

        case '|':
            iswild = 1;

            if(stack == end)
            {
                ERROR(ERROR_BAD_TEMPLATE);
            }
            
            while(!(*stack == P_OREND || stack == end))
            {
                PUT(*stack++);
            }
            
            PUT(P_ORNEXT);
            continue;

        case ')':
            while(!(stack == end || *stack == P_OREND))
            {
                PUT(*stack++);
            }
            
            if(stack == end)
            {
                ERROR(ERROR_BAD_TEMPLATE);
            }
            else
            {
                PUT(*stack++);
            }
            
            break;
            
        case '[':
            iswild = 1;

            if(*Source == '~')
            {
                Source++;
                PUT(P_NOTCLASS);
            }
            else
            {
                PUT(P_CLASS);
            }
            
            do
            {
                if(*Source == '\'')
                {
                    Source++;
                }

                if(!*Source)
                {
                    ERROR(ERROR_BAD_TEMPLATE);
                }

                PUTCHAR(Source);
                Source += n;
            } while(*Source != ']');

            Source++;
            PUT(P_CLASS);
            break;

        case '*':
            if (DOSBase->dl_Root->rn_Flags & RNF_WILDSTAR)
            {
                iswild = 1;
                PUT(P_ANY);
            }
            else
            {
                PUT('*');
            }
            
            break;

        case '%':
            continue;

        case '\'':
            switch(*Source)
            {
            case '#':
            case '*':
            case '?':
            case '(':
            case '|':
            case ')':
            case '~':
            case '[':
            case ']':
            case '%':
            case '\'':
                Source++;
            default:
                break;
            }

            /* Fall through */
        default:
            PUTCHAR(Source - 1);
            Source += n - 1;
            break;
        }

        while(stack != end && *stack != P_OREND)
        {
            PUT(*stack++);
        }
    }

    if(stack != end)
    {
        ERROR(ERROR_BAD_TEMPLATE);
    }
    
    PUT(0);

    return iswild;
}
