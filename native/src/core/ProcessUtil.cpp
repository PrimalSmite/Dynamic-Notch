#include "ProcessUtil.hpp"

#include <cstdlib>
#include <fcntl.h>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>

namespace dn::proc {

bool commandExists(const std::string& name) {
    if (name.empty()) return false;
    if (name.find('/') != std::string::npos) {
        return access(name.c_str(), X_OK) == 0;
    }
    const char* pathEnv = std::getenv("PATH");
    if (!pathEnv) return false;
    std::istringstream ss(pathEnv);
    std::string dir;
    while (std::getline(ss, dir, ':')) {
        if (dir.empty()) dir = ".";
        std::string full = dir + "/" + name;
        if (access(full.c_str(), X_OK) == 0) return true;
    }
    return false;
}

void spawnDetached(const std::vector<std::string>& argv) {
    if (argv.empty()) return;
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        pid_t pid2 = fork();
        if (pid2 == 0) {
            int devnull = open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                dup2(devnull, STDIN_FILENO);
                dup2(devnull, STDOUT_FILENO);
                dup2(devnull, STDERR_FILENO);
                close(devnull);
            }
            std::vector<char*> cargs;
            cargs.reserve(argv.size() + 1);
            for (const auto& s : argv) {
                cargs.push_back(const_cast<char*>(s.c_str()));
            }
            cargs.push_back(nullptr);
            execvp(cargs[0], cargs.data());
            _exit(127);
        }
        _exit(0);
    } else if (pid > 0) {
        int st = 0;
        waitpid(pid, &st, 0);
    }
}

void spawnDetachedSh(const std::string& script, const std::vector<std::string>& args) {
    std::vector<std::string> argv = {"sh", "-c", script, "sh"};
    for (const auto& a : args) argv.push_back(a);
    spawnDetached(argv);
}

void openDetached(const std::string& pathOrUrl) {
    if (pathOrUrl.empty()) return;
    spawnDetached({"xdg-open", pathOrUrl});
}

} // namespace dn::proc
