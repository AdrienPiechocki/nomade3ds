// Tests du moteur (sans interface) : « make -C tests ».
#include "../source/core/document.hpp"
#include "../source/core/script.hpp"
#include "../source/core/text.hpp"
#include "../source/core/url.hpp"
#include <cassert>
#include <cstdio>
#include <random>

struct Fixed : FontMetrics {
    float width(const std::string& s, float size, bool, bool) const override {
        float n = 0;
        for (size_t i = 0; i < s.size(); n++) text::nextCodepoint(s, i);
        return n * size * 0.5f;
    }
} fm;

static std::unique_ptr<Document> render(const std::string& html, const std::string& css = "") {
    std::unique_ptr<Document> d(new Document);
    d->url = "http://exemple.fr/a/b.html";
    d->dom = parseHtml(html);
    d->css.add(css, 400);
    d->collect();
    d->layout(LayoutOptions(), fm);
    return d;
}
// Page avec ses scripts exécutés, comme au chargement.
static std::unique_ptr<Document> runScripts(const std::string& html, const std::string& css = "") {
    std::unique_ptr<Document> d(new Document);
    d->url = "http://exemple.fr/a/b.html";
    d->dom = parseHtml(html, true);
    d->css.add(css, 400);
    d->collect();
    std::vector<std::pair<Node*, std::string>> code;
    std::vector<Node*> todo{d->dom.get()};
    while (!todo.empty()) {
        Node* n = todo.back();
        todo.pop_back();
        if (n->tag == "script") code.emplace_back(n, n->textContent());
        for (size_t i = n->children.size(); i--;) todo.push_back(n->children[i].get());
    }
    d->script = std::make_shared<Script>(*d);
    d->script->load(code, nullptr);
    if (d->script->takeDirty()) d->refresh();
    d->layout(LayoutOptions(), fm);
    return d;
}
static const Node* find(const Node* n, const std::string& id) {
    if (n->get("id") == id) return n;
    for (const auto& c : n->children)
        if (const Node* f = find(c.get(), id)) return f;
    return nullptr;
}
static std::string words(const Document& d) {
    std::string s;
    for (const Item& i : d.items) if (i.type == ItemType::Text) s += i.text + " ";
    return s;
}

int main() {
    {   // Un dessin modifié de l'intérieur se retrace sans remettre la page en page.
        auto d = runScripts("<svg id=s width=100 height=50 viewBox='0 0 100 50'><g id=c></g><rect width=10 height=10 /></svg>"
                      "<button id=b onclick=\"document.getElementById('c').innerHTML='<circle r=5 cx=20 cy=20 />';"
                      "document.getElementById('s').setAttribute('aria-valuenow','2')\">ok</button>", "");
        const Node* b = find(d->dom.get(), "b");
        assert(d->script->event(b, "click"));
        assert(!d->script->takeDirty());
        std::vector<const Node*> drawings = d->script->takeDirtyDrawings();
        assert(drawings.size() == 1 && drawings[0] == find(d->dom.get(), "s"));
        assert(d->redraw(*drawings[0]));
        assert(std::string(text::substitute(0x2212)) == "-");
    }

    scriptTimeLimits(3000, 1500, 400);
    const std::string b = "http://exemple.fr/a/b.html?x=1#h";
    assert(url::resolve(b, "c.html") == "http://exemple.fr/a/c.html");
    assert(url::resolve(b, "../c") == "http://exemple.fr/c");
    assert(url::resolve(b, "/d?e=1") == "http://exemple.fr/d?e=1");
    assert(url::resolve(b, "//autre.fr/z") == "http://autre.fr/z");
    assert(url::resolve(b, "?q=2") == "http://exemple.fr/a/b.html?q=2");
    assert(url::resolve(b, "#bas") == "http://exemple.fr/a/b.html?x=1#bas");
    assert(url::resolve("https://exemple.fr", "x") == "https://exemple.fr/x");
    assert(url::fromInput("exemple.fr", "S?q=") == "https://exemple.fr");
    assert(url::fromInput("chats noirs", "S?q=") == "S?q=chats+noirs");
    assert(url::fromInput("3ds", "S?q=") == "S?q=3ds");
    assert(!url::isLoadable("javascript:alert(1)"));
    assert(!url::isLoadable("file:///etc/passwd"));

    assert(text::decodeEntities("a&amp;b &eacute; &#233; &#x41; &#150; &zzz;") == "a&b é é A – &zzz;");
    assert(text::toUtf8("\xe9\x80", "windows-1252") == "é€");

    assert(words(*render("<p>un<p>deux<ul><li>trois<li>quatre</ul>")) == "un deux • trois • quatre ");
    assert(words(*render("<script>x</script><style>p{}</style><div hidden>non</div><noscript>oui</noscript>")) == "oui ");
    assert(words(*render("<p class='a b'>non</p><p id=z>oui</p>", ".a.b{display:none}")) == "oui ");
    assert(words(*render("<div><p>non</p></div><p>oui</p>", "div > p{display:none}")) == "oui ");
    assert(words(*render("<p>oui</p>", "@media (min-width:800px){p{display:none}}")) == "oui ");
    assert(words(*render("<p class='lg:x'>non</p><p>oui</p>", "@layer u{.lg\\:x{display:none}}")) == "oui ");
    assert(words(*render("<p>oui</p>", "@media (width >= 64rem){p{display:none}}")) == "oui ");
    assert(words(*render("<p class=m>oui</p>", ".m{display:none} p.m{display:block}")) == "oui ");
    assert(words(*render("<p class=m id=i>non</p>", ".m{display:none!important} #i{display:block}")) == "");
    assert(words(*render("<script>non</script>", "script{display:block}")) == "");
    assert(words(*render("<button type=button>non</button><p>oui</p>")) == "oui ");
    // Mise en page : positions des boîtes.
    auto at = [](const Document& d, const char* w) {
        for (const Item& i : d.items) if (i.type == ItemType::Text && i.text == w) return i;
        assert(!"mot absent");
        return Item();
    };
    auto row = render("<div id=f><p>a</p><p>b</p></div>", "#f{display:flex;justify-content:space-between}");
    assert(at(*row, "a").y == at(*row, "b").y && at(*row, "b").x > 350);
    auto fl = render("<div class=s>s</div><p>texte</p>", ".s{float:left;width:100px}");
    assert(at(*fl, "texte").x >= 87 && at(*fl, "texte").y < 20);
    auto gr = render("<div id=g><i>a</i><i>b</i><i>c</i></div>", "#g{display:grid;grid-template-columns:1fr 1fr}");
    assert(at(*gr, "a").y == at(*gr, "b").y && at(*gr, "c").y > at(*gr, "a").y);
    auto va = render("<p style='text-transform:uppercase'>ab</p><div>cd</div>",
                     ":root{--m:calc(10px * 2)} div{margin-left:var(--m)}");
    assert(at(*va, "AB").x == 4 && at(*va, "cd").x == 4 + 17.5f);
    auto ib = render("<p>x<br><span>un</span> <span>deux</span></p>", "span{display:inline-block;padding:4px}");
    assert(at(*ib, "un").y == at(*ib, "deux").y && at(*ib, "un").y > at(*ib, "x").y);
    auto co = render("<p class=a>a</p>", ".a{width:var(--x);--x:var(--x);margin:calc(1px/0) -999px}");
    assert(at(*co, "a").x == 4);
    assert(words(*render("<p>oui</p>", "@media (620px <= width < 1036px){p{display:none}}")) == "oui ");
    assert(words(*render("<p>non</p>", "@media (300px <= width < 620px){p{display:none}}")) == "");
    Color col = 0;
    assert(parseColor("hsl(0, 0%, 100%)", col) && col == 0xffffffff);
    assert(parseColor("hsl(120deg 100% 25% / 50%)", col) && col == 0x0080007f);
    assert(parseColor("hsl(240, 100%, 50%)", col) && col == 0x0000ffff);
    assert(render("<a href='javascript:x()'>a</a>")->links.empty());
    assert(render("<a href='c'>a</a>")->links[0] == "http://exemple.fr/a/c");
    auto f = render("<form action=/s method=POST><input name=q value=v><button>Go</button></form>");
    assert(f->forms[0].post && f->forms[0].action == "http://exemple.fr/s" && f->controls.size() == 2);
    // Texte blanc sans fond connu : la couleur est ignorée pour rester lisible.
    assert(render("<p style='color:#fff'>a</p>")->items[0].color == 0);
    {
        // Un fond presque transparent ne fait pas passer le texte en sombre sur une page sombre.
        auto d = render("<body style='background:#121212;color:#e8e8e8'><div style='display:flex;background:rgba(166,215,255,0.06)'>"
                        "<p style='color:#c6ccd2'>mot</p></div></body>");
        uint32_t color = 0;
        for (const Item& it : d->items) if (it.type == ItemType::Text && it.text == "mot") color = it.color;
        assert(color == 0xc6ccd2ff);
    }
    auto wide = render(std::string(5000, 'x'));
    for (const Item& i : wide->items) assert(i.x >= 0 && i.x + i.w <= 400);

    // Entrées hostiles : ni plantage ni débordement (ASan/UBSan).
    std::string deep;
    for (int i = 0; i < 100000; i++) deep += "<div><table><tr><td>";
    render(deep + "x");
    const char* bits[] = {"<", ">", "/", "div", "table", "tr", "td", " ", "=", "\"", "'", "a", "href", "&", "#", ";",
                          "{", "}", ":", "@media", "(", ")", "style", "script", "li", "p", "select", "option", "form",
                          "input", "img", "src", "float:left;", "display:flex;", "display:grid;", "display:inline-block;",
                          "grid-template-columns:", "repeat(", "grid-column:span ", "margin:", "padding:", "calc(", "var(--a)",
                          "--a:", "border:1px solid;", "width:", "flex:1;", "position:absolute;", "-", "%", "px", "em", ".a", "class=a ", "!--", "-->", "display", "none", "width", "\xc3", "\xff", "\n", "9999999"};
    std::mt19937 rng(1);
    for (int n = 0; n < 4000; n++) {
        std::string h, c;
        for (int k = rng() % 200; k > 0; k--) h += bits[rng() % (sizeof bits / sizeof *bits)];
        for (int k = rng() % 80; k > 0; k--) c += bits[rng() % (sizeof bits / sizeof *bits)];
        render(h, c);
    }
    auto shows = [](const std::string& html, const std::string& expected) {
        auto d = runScripts(html);
        std::string got = words(*d);
        if (got != expected)
            fprintf(stderr, "attendu '%s', obtenu '%s' (%s)\n", expected.c_str(), got.c_str(), d->script->lastError().c_str());
        assert(got == expected);
    };
    shows("<p id=a>non</p><script>document.getElementById('a').textContent = 'oui';</script>", "oui ");
    shows("<script>document.write('<p>ecrit</p>')</script><p>apres</p>", "ecrit apres ");
    shows("<noscript>sans</noscript><ul id=l></ul><script>for (const x of [1,2]) { const li = document.createElement('li');"
          "li.textContent = `n${x}`; document.querySelector('#l').appendChild(li); }</script>", "• n1 • n2 ");
    shows("<div class='b x'>a</div><p>b</p><script>const e = document.querySelector('body > div.x');"
          "e.style.display = 'none'; e.nextElementSibling.classList.add('k');"
          "document.querySelector('p.k').innerHTML += '<b>c</b>';</script>", "b c ");
    shows("<p id=a></p><script>window.addEventListener('load', () => setTimeout(() => a_(), 10));"
          "function a_() { document.body.querySelector('[id=a]').append('tard'); }</script>", "tard ");
    shows("<p>reste</p><script>while (true) {}</script>", "reste ");
    shows("<p>reste</p><script>const t = []; while (true) t.push(new Array(1000).fill('x'.repeat(100) + t.length));</script>", "reste ");
    shows("<p>reste</p><script>function f() { f(); } f();</script><script>)(</script>", "reste ");
    shows("<p>reste</p><script>let d = document.body; for (let i = 0; i < 1000; i++) d = d.appendChild(document.createElement('div'));"
          "document.body.innerHTML = document.body.innerHTML; const p = document.querySelector('p'); p.appendChild(document.body);</script>", "reste ");

    shows("<p id=a></p><script>const u = new URL('c?x=1&y=a+b#h', location.href);"
          "a_ = document.getElementById('a'); a_.textContent = u.pathname + ' ' + u.searchParams.get('y');</script>", "/a/c a b ");
    shows("<p id=a></p><form id=f><input name=q value=z></form><svg><text id=t>g</text></svg><script>"
          "const d = new Date(2026, 11, 26, 12); a_ = document.getElementById('a');"
          "a_.textContent = (1234.5).toLocaleString('fr-FR') + ' ' + new Intl.DateTimeFormat('fr-CA').format(d) + ' ' +"
          "document.getElementById('f').elements.q.value + document.querySelector('#t').textContent;</script>", "1\xe2\x80\xaf" "234,5 2026-12-26 zg ");
    assert(words(*render("<p>non</p><p>x</p>", "@container c (max-width: 520px) { p { display: none } }")) == "");
    assert(words(*render("<p>oui</p>", "@container (min-width: 900px) { p { display: none } }")) == "oui ");
    assert(text::displayable("€\u2060/\u2060L 12\u202f€ a\u00adb") == "€/L 12 € ab");
    {
        std::string code = "<pre>  int x = 1;\n" + std::string(40, 'a') + " " + std::string(200, 'b') + "</pre>";
        auto d = render(code.c_str(), "");
        assert(d->contentWidth == LayoutOptions().width);
        std::string all;
        for (const Item& it : d->items)
            if (it.type == ItemType::Text) { assert(it.x + it.w <= d->contentWidth); all += it.text; }
        assert(all == "  int x = 1;" + std::string(40, 'a') + " " + std::string(200, 'b'));
    }
    {
        auto d = render("<p data-t='jour'>a</p><p data-t='nuit' lang=fr-CA>b</p>",
                        "p[data-t=\"jour\"]{color:#ff0000} p[lang|=fr][data-t^=nu]{color:#00ff00}");
        std::vector<uint32_t> colors;
        for (const Item& it : d->items)
            if (it.type == ItemType::Text) colors.push_back(it.color);
        assert(colors.size() == 2 && colors[0] == 0xff0000ff && colors[1] == 0x00ff00ff);
    }
    {
        auto d = render("<svg viewBox='0 0 100 50' width=100><rect x=0 y=0 width=50 height=50 class=r />"
                        "<text x=50 y=20 text-anchor=middle>mot</text><defs><path d='M0 0H9'/></defs></svg>",
                        ":root{--c: color-mix(in srgb, #ff0000 50%, #0000ff)} .r{fill:var(--c)}");
        const Item* pic = nullptr;
        for (const Item& i : d->items)
            if (i.type == ItemType::Image) pic = &i;
        assert(pic && pic->drawing && pic->w == 100 && pic->h == 50);
        const Image& img = *pic->drawing;
        const uint8_t* px = &img.rgba[(10 * 100 + 10) * 4];
        assert(px[0] == 127 && px[1] == 0 && px[2] == 127 && px[3] == 255 && img.rgba[(10 * 100 + 90) * 4 + 3] == 0);
        assert(img.labels.size() == 1 && img.labels[0].text == "mot" && img.labels[0].x == 50 && img.labels[0].anchor == 1);
        const std::shared_ptr<Image> before = pic->drawing;
        d->layout(LayoutOptions(), fm);
        for (const Item& i : d->items)
            if (i.type == ItemType::Image) assert(i.drawing == before);
        // Un élément qui disparaît rend la mémoire de son dessin.
        Node* body = d->dom->children[0]->children.back().get();
        body->children.clear();
        d->refresh();
        d->layout(LayoutOptions(), fm);
        assert(d->drawings.empty() && d->drawingBytes == 0);
    }
    {
        auto d = runScripts("<div id=menu hidden>contenu</div><div id=b>voir plus</div><a id=l href=/x>lien</a>"
                            "<input id=i value=un><input type=checkbox id=c><script>"
                            "const $ = i => document.getElementById(i);"
                            "$('b').addEventListener('click', () => { $('menu').hidden = false; });"
                            "$('l').onclick = e => { e.preventDefault(); $('i').value += ' deux'; };</script>");
        Script& js = *d->script;
        assert(js.clickable(find(d->dom.get(), "b")) && !js.clickable(find(d->dom.get(), "menu")));
        assert(words(*d).find("contenu") == std::string::npos);
        assert(js.event(find(d->dom.get(), "b"), "click") && js.takeDirty());
        d->controls[1].checked = true;
        d->refresh();
        d->layout(LayoutOptions(), fm);
        assert(words(*d).find("contenu") != std::string::npos && d->controls[1].checked);
        assert(!js.event(find(d->dom.get(), "l"), "click"));
        assert(d->controls[0].value == "un deux" && js.errors() == 0);
        js.eval("location.href = 'c.html'; alert('salut')");
        assert(js.takeNavigation() == "http://exemple.fr/a/c.html" && js.takeMessage() == "salut");
    }

    puts("Tests du moteur : OK");
}
