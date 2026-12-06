#include "pip.h"

#include <stdarg.h>
#include <stdio.h>

void pip_log(const char *level, const char *message)
{
    fprintf(stderr, "pip[%s]: %s\n", level, message);
}

void pip_logf(const char *level, const char *format, ...)
{
    va_list arguments;

    fprintf(stderr, "pip[%s]: ", level);
    va_start(arguments, format);
    vfprintf(stderr, format, arguments);
    va_end(arguments);
    fputc('\n', stderr);
}
