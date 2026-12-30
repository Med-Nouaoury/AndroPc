// Tests app/src/main/cpp/screen_door.h on Linux or Android: door_test [folder]. Says result=ok, or what went wrong.
#include "../../app/src/main/cpp/screen_door.h"

#include <atomic>
#include <cstdio>

static std::string path;

/** A program that says one word and waits for an answer. Gives 0, or the error of connecting. */
static int visit(bool keep = false) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::strcpy(address.sun_path, path.c_str());
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address))) {
        int error = errno;
        close(fd);
        return error;
    }
    char word = 'a';
    bool answered = send(fd, &word, 1, 0) == 1 && recv(fd, &word, 1, 0) == 1 && word == 'b';
    if (keep && answered) return -fd;
    close(fd);
    return answered ? 0 : -1000;
}

static bool check(const char* what, bool good) {
    printf("%s: %s\n", what, good ? "ok" : "FAILED");
    return good;
}

int main(int count, char** words) {
    path = std::string(count > 1 ? words[1] : "/tmp") + "/screen-door-test";
    std::atomic<int> visits{0};
    screen::Door door([&](int fd) {
        visits++;
        std::thread([fd] {
            char word;
            while (recv(fd, &word, 1, 0) == 1) send(fd, "b", 1, 0);
            close(fd);
        }).detach();
    });
    bool good = check("opens", door.open(path) && visit() == 0);
    good &= check("stays the same", door.open(path) && door.open(path) && visit() == 0);
    int kept = -visit(true);
    unlink(path.c_str());
    good &= check("without its file nobody gets in", visit() == ENOENT);
    good &= check("opens again", door.open(path) && visit() == 0);
    char word = 'a';
    good &= check("who was inside stays", send(kept, &word, 1, 0) == 1 && recv(kept, &word, 1, 0) == 1 && word == 'b');
    unlink(path.c_str());
    FILE* other = fopen(path.c_str(), "w");  // something else with this name
    if (other) fclose(other);
    good &= check("replaces a wrong file", door.open(path) && visit() == 0);
    for (int i = 0; i < 100; i++) {
        unlink(path.c_str());
        good &= door.open(path) && visit() == 0;
    }
    good &= check("a hundred times", good && visits == 105);
    printf("result=%s\n", good ? "ok" : "FAILED");
    return good ? 0 : 1;
}
