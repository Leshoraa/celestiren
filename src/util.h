/* See the licenses/ directory for copyright and license details. */
#ifndef PROGRESSIVE_UTIL_H
#define PROGRESSIVE_UTIL_H

#include <stddef.h>

void die(const char *fmt, ...);
void *ecalloc(size_t nmemb, size_t size);
int fd_set_nonblock(int fd);

#endif
