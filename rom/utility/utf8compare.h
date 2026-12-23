#ifndef UTILITY_UTF8COMPARE_H
#define UTILITY_UTF8COMPARE_H

#include <exec/types.h>

/* Compares UTF-8 text without case, at most length bytes of string1 when
   length is above 0, all of it when it is below. <0, 0 or >0. */
LONG utf8_compare(CONST_STRPTR string1, CONST_STRPTR string2, LONG length);

#endif
