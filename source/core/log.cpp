#include "log.hpp"
#include "sync.hpp"
#include <chrono>
#include <cstdio>

namespace {
Mutex gLock;
std::string gPath;
int gLines = 0;
std::chrono::steady_clock::time_point gStart;
}

void logOpen(const std::string& path) {
    gPath = path;
    gLines = 0;
    gStart = std::chrono::steady_clock::now();
    if (FILE* f = fopen(path.c_str(), "w")) fclose(f);
}

void logLine(const std::string& line) {
    if (gPath.empty()) return;
    gLock.lock();
    if (gLines++ < 600) {
        // Fichier refermé à chaque ligne : le journal survit à un plantage.
        if (FILE* f = fopen(gPath.c_str(), "a")) {
            double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - gStart).count();
            fprintf(f, "%8.1f  %.300s\n", s, line.c_str());
            fclose(f);
        }
    }
    gLock.unlock();
}
