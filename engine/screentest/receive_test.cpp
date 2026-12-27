// Checks screen_protocol.h, which the app and the library inside Windows share. Run it on a phone:
//   clang++ --target=aarch64-linux-android30 -static-libstdc++ -Iapp/src/main/cpp engine/screentest/receive_test.cpp
// A program that ends while a message to it is still unread: the other side must see the end, and soon.
#include <errno.h>
#include <stdio.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
#include "screen_protocol.h"
int main() {
    signal(SIGALRM, [](int) { static const char t[] = "receive never returned\nresult=failed\n"; write(1, t, sizeof t - 1); _exit(1); });
    int pair[2]; if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) return 2;
    screen::Message m{}; bool sent = screen::send(pair[0], m, -1);
    close(pair[1]);  // with the message still in it
    alarm(3); int fd = -1; bool got = screen::receive(pair[0], &m, &fd);
    printf("sent %d, received %d, errno %d\nresult=%s\n", sent, got, errno, got ? "failed" : "ok"); return got; }
