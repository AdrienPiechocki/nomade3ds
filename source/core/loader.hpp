// Chargement d'une page dans un fil séparé : HTML, puis CSS, puis images.
#pragma once
#include "document.hpp"
#include "sync.hpp"
#include <atomic>

struct LoadRequest {
    std::string url;
    bool post = false;
    std::string postData;
    std::string internalHtml;  // pour les pages about:
    LayoutOptions layout;
    bool scripts = false;
};

class Loader {
public:
    Loader(LoadRequest req, const FontMetrics& fm);
    ~Loader();  // annule puis attend le fil
    void cancel() { cancel_ = true; }
    bool done() const { return done_; }
    size_t bytes() const { return progress_; }
    // La page, une seule fois, dès que le HTML et le CSS sont prêts.
    std::shared_ptr<Document> takeDocument();
    // Images décodées depuis le dernier appel.
    std::vector<std::pair<int, std::shared_ptr<Image>>> takeImages();

private:
    void run();
    std::shared_ptr<Document> build();
    LoadRequest req_;
    const FontMetrics& fm_;
    std::atomic<bool> cancel_{false}, done_{false};
    std::atomic<size_t> progress_{0};
    Mutex mutex_;
    std::shared_ptr<Document> ready_;
    std::vector<std::pair<int, std::shared_ptr<Image>>> images_;
    Worker worker_;
};
