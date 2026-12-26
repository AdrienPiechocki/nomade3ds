#pragma once
#include <string>

namespace url {
std::string resolve(const std::string& base, const std::string& ref);
std::string encode(const std::string& s);  // encodage de formulaire
std::string decode(const std::string& s);  // suites %XX
// Transforme la saisie de la barre d'adresse : URL, ou recherche.
std::string fromInput(const std::string& input, const std::string& searchPrefix);
std::string withoutFragment(const std::string& u);
std::string fragment(const std::string& u);
bool isLoadable(const std::string& u);
}
