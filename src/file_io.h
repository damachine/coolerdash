/* SPDX-License-Identifier: MIT */
#ifndef COOLERDASH_FILE_IO_H
#define COOLERDASH_FILE_IO_H

#include <errno.h>
#include <stddef.h>
#include <unistd.h>

static inline int write_all(int fd, const char *data, size_t length)
{
    size_t offset = 0;
    while (offset < length)
    {
        ssize_t written = write(fd, data + offset, length - offset);
        if (written < 0)
        {
            if (errno == EINTR)
                continue;
            return 0;
        }
        if (written == 0)
            return 0;
        offset += (size_t)written;
    }
    return 1;
}

#endif
