// JavaScript limité (moteur QuickJS) : une partie du DOM, les événements et les minuteries,
// avec un plafond de mémoire et de durée pour ne jamais bloquer la console.
#pragma once
#include "document.hpp"
#include <atomic>

class Script {
public:
    explicit Script(Document& d);
    ~Script();
    // Exécute les scripts de la page dans l'ordre, puis DOMContentLoaded, load
    // et les minuteries courtes. code : (élément <script>, source).
    void load(const std::vector<std::pair<Node*, std::string>>& code, const std::atomic<bool>* cancel);
    // Envoie un événement à l'élément. Faux : la page annule l'action par défaut.
    bool event(const Node* n, const char* type);
    bool clickable(const Node* n);
    void eval(const std::string& code);  // liens « javascript: »
    void tick();                         // minuteries arrivées à échéance

    bool takeDirty();               // la page a changé : à remettre en forme
    std::string takeNavigation();  // adresse demandée par la page
    std::string takeMessage();     // dernier alert()
    int errors() const;
    std::string lastError() const;

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};
