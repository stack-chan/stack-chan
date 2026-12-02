#include "stackchan/mod.hpp"
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

using namespace stackchan;

int main() {
    ModScope<1> scope;
    scope.close();
    bool attempted = false;
    int fd = -1;
    int closeResult = -1;
    struct File {
        int& fd;
        int& closeResult;
    } file{fd, closeResult};
    auto acquired = scope.acquire(
        [&] {
            attempted = true;
            fd = open("/dev/null", O_RDONLY);
            return fd < 0 ? Result<File*>::err(SC_IO) : Result<File*>::ok(&file);
        },
        [](void* p) {
            auto& resource = *static_cast<File*>(p);
            resource.closeResult = close(resource.fd);
        });
    if (!attempted && acquired.isErr() && acquired.error() == SC_UNAVAILABLE) {
        std::puts("Closed scope rejected acquisition before open");
        return 0;
    }
    if (fd < 0) {
        std::perror("open /dev/null");
        return 2;
    }
    if (acquired.isErr()) {
        if (closeResult != 0)
            close(fd);
        return 1;
    }
    char byte;
    errno = 0;
    auto n = read(acquired.value()->fd, &byte, 1);
    int savedErrno = errno;
    std::printf("acquire=OK close_callback=%d read=%ld errno=%d\n", closeResult, static_cast<long>(n),
                savedErrno);
    if (closeResult != 0)
        close(fd);
    return 1;
}
