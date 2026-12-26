#pragma once
#include <cstdint>
#include <string>

namespace text {
uint32_t nextCodepoint(const std::string& s, size_t& i);
// Pour une police limitée : retire les caractères invisibles (liants, césure) et remplace
// les espaces et traits d'union spéciaux par les ordinaires.
std::string displayable(const std::string& s);
// Équivalent en caractères courants d'un signe absent de la police ("" : aucun).
const char* substitute(uint32_t codepoint);
void appendUtf8(std::string& out, uint32_t cp);
std::string lower(std::string s);
std::string trim(const std::string& s);
bool startsWith(const std::string& s, const char* prefix);
std::string decodeEntities(const std::string& s);
// Convertit vers UTF-8 (les jeux latins sont les seuls convertis).
std::string toUtf8(const std::string& body, const std::string& charset);
std::string escapeHtml(const std::string& s);
}
