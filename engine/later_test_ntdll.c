/* Stands for Wine's library of the same name in later_test.c: it asks Android to read and write. */
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

ssize_t wine_read( int file, void *to, size_t size ) { return read( file, to, size ); }
ssize_t wine_pread( int file, void *to, size_t size, off_t offset ) { return pread( file, to, size, offset ); }
ssize_t wine_write( int file, const void *from, size_t size ) { return write( file, from, size ); }
ssize_t wine_pwrite( int file, const void *from, size_t size, off_t offset ) { return pwrite( file, from, size, offset ); }

ssize_t wine_receive( int socket, void *to, size_t size )
{
    struct iovec part = { to, size };
    struct msghdr message = { .msg_iov = &part, .msg_iovlen = 1 };

    return recvmsg( socket, &message, MSG_WAITALL );
}

ssize_t wine_send( int socket, const void *from, size_t size )
{
    struct iovec part = { (void *)from, size };
    struct msghdr message = { .msg_iov = &part, .msg_iovlen = 1 };

    return sendmsg( socket, &message, 0 );
}
