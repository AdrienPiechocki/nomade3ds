// Journal de diagnostic (sdmc:/3ds/nomade3ds/log.txt sur la console).
#pragma once
#include <string>

void logOpen(const std::string& path);  // repart d'un fichier vide ; sans appel, rien n'est écrit
void logLine(const std::string& line);
