// JavaScript limité (moteur QuickJS) : une partie du DOM, les événements et les minuteries,
// avec un plafond de mémoire et de durée pour ne jamais bloquer la console.
#pragma once
#include "document.hpp"
#include <atomic>
#include <functional>

// Réponse à un fetch() de la page.
struct Fetched { int status = 0; std::string url, type, body; };
// Faux : refusé ou impossible.
using Fetcher = std::function<bool(const std::string& url, Fetched& out)>;

// Durées maximales en millisecondes (chargement, action, minuterie) : raccourcies par les tests.
void scriptTimeLimits(int load, int event, int tick);

class Script {
public:
    explicit Script(Document& d);
    ~Script();
    // Exécute les scripts de la page dans l'ordre, puis DOMContentLoaded, load
    // et les minuteries courtes. code : (élément <script>, source).
    // fetcher : sert les fetch() pendant le chargement seulement.
    void load(const std::vector<std::pair<Node*, std::string>>& code, const std::atomic<bool>* cancel,
              const Fetcher& fetcher = Fetcher());
    // Envoie un événement à l'élément. Faux : la page annule l'action par défaut.
    bool event(const Node* n, const char* type);
    // 0 : ne réagit pas ; 1 : écouteur global seulement ; 2 : bouton ou écouteur proche.
    int clickable(const Node* n);
    // Toucher : appui puis clic. Faux : la page annule l'action par défaut.
    bool tap(const Node* n, float x = 0, float y = 0);  // x, y : dans la fenêtre
    // Vrai si la page suit un doigt qui glisse depuis cet élément (curseur, sélecteur).
    bool draggable(const Node* n);
    void pointer(const Node* n, const char* type, float x, float y);  // pointerdown, move, up
    void eval(const std::string& code);  // liens « javascript: »
    void tick();                         // minuteries arrivées à échéance

    bool takeDirty();               // la page a changé : à remettre en forme
    // Dessins SVG modifiés à l'intérieur seulement : à retracer sans remettre en page.
    std::vector<const Node*> takeDirtyDrawings();
    // Simples changements de texte (compteurs, horloges) : {élément, avant, après}.
    struct TextChange { const Node* node; std::string before, after; };
    std::vector<TextChange> takeTextChanges();
    void setScroll(float y);        // position que voit la page (scrollY)
    float takeScroll();             // défilement demandé par la page, ou -1
    std::string takeNavigation();  // adresse demandée par la page
    std::string takeMessage();     // dernier alert()
    int errors() const;
    std::string lastError() const;

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};
