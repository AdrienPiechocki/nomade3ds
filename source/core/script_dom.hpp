// Le DOM vu par les pages, écrit en JavaScript au-dessus des primitives de script.cpp.
#pragma once

static const char kScriptPrelude[] = R"JS(
(function (g) {
'use strict';
const N = g.__dom; delete g.__dom;
const cache = new Map(), listeners = new Map(), handlers = new Map();
const wrap = id => {
  if (id < 0 || id === undefined) return null;
  let e = cache.get(id);
  if (!e) {
    const tag = N.tag(id);
    e = Object.create(tag === '' ? Text.prototype : Element.prototype);
    Object.defineProperty(e, '__id', { value: id });
    cache.set(id, e);
  }
  return e;
};
const all = ids => ids.map(wrap);
const asNode = x => (x && typeof x === 'object' && '__id' in x) ? x.__id : N.createText(String(x));
const get = (o, p) => Object.defineProperties(o, Object.fromEntries(Object.entries(p).map(
  ([k, v]) => [k, { configurable: true, enumerable: false, ...v }])));

class Target {
  addEventListener(type, fn) {
    if (!fn) return;
    const key = this.__id === undefined ? this.__key : this.__id;
    let m = listeners.get(key);
    if (!m) listeners.set(key, m = {});
    (m[type] || (m[type] = [])).push(fn);
  }
  removeEventListener(type, fn) {
    const m = listeners.get(this.__id === undefined ? this.__key : this.__id);
    if (m && m[type]) m[type] = m[type].filter(f => f !== fn);
  }
  dispatchEvent(ev) { return dispatch(this, ev); }
}

class NodeBase extends Target {
  get parentNode() { return wrap(N.parent(this.__id)); }
  get parentElement() { const p = this.parentNode; return p && p.nodeType === 1 ? p : null; }
  get childNodes() { return all(N.children(this.__id)); }
  get firstChild() { return this.childNodes[0] || null; }
  get lastChild() { const c = this.childNodes; return c[c.length - 1] || null; }
  get nextSibling() { const p = this.parentNode; if (!p) return null; const c = p.childNodes; return c[c.indexOf(this) + 1] || null; }
  get previousSibling() { const p = this.parentNode; if (!p) return null; const c = p.childNodes; return c[c.indexOf(this) - 1] || null; }
  get textContent() { return N.text(this.__id); }
  set textContent(v) { N.setText(this.__id, v === null ? '' : String(v)); }
  get ownerDocument() { return document; }
  get isConnected() { let id = this.__id; const r = N.root(); while (id >= 0) { if (id === r) return true; id = N.parent(id); } return false; }
  remove() { N.remove(this.__id); }
  contains(o) { for (; o; o = o.parentNode) if (o === this) return true; return false; }
  cloneNode(deep) { return wrap(N.clone(this.__id, !!deep)); }
}

class Text extends NodeBase {
  get nodeType() { return 3; }
  get nodeName() { return '#text'; }
  get nodeValue() { return this.textContent; }
  set nodeValue(v) { this.textContent = v; }
  get data() { return this.textContent; }
  set data(v) { this.textContent = v; }
}

const parent = Base => class extends Base {
  get children() { return this.childNodes.filter(c => c.nodeType === 1); }
  get childElementCount() { return this.children.length; }
  get firstElementChild() { return this.children[0] || null; }
  get lastElementChild() { const c = this.children; return c[c.length - 1] || null; }
  querySelector(s) { return wrap(N.query(this.__id, String(s), false)[0]); }
  querySelectorAll(s) { return all(N.query(this.__id, String(s), true)); }
  getElementsByTagName(t) { return this.querySelectorAll(t); }
  getElementsByClassName(c) { return this.querySelectorAll(String(c).trim().split(/\s+/).map(x => '.' + x).join('')); }
  appendChild(c) { N.insert(this.__id, c.__id, -1); return c; }
  insertBefore(c, ref) { N.insert(this.__id, c.__id, ref ? ref.__id : -1); return c; }
  removeChild(c) { N.remove(c.__id); return c; }
  replaceChild(c, old) { this.insertBefore(c, old); old.remove(); return old; }
  append(...a) { for (const x of a) N.insert(this.__id, asNode(x), -1); }
  prepend(...a) { const f = this.firstChild; for (const x of a) N.insert(this.__id, asNode(x), f ? f.__id : -1); }
  replaceChildren(...a) { for (const c of this.childNodes) c.remove(); this.append(...a); }
};

const camel = k => k.replace(/[A-Z]/g, c => '-' + c.toLowerCase());
const styles = e => {
  const o = {};
  for (const d of (e.getAttribute('style') || '').split(';')) {
    const i = d.indexOf(':');
    if (i > 0) o[d.slice(0, i).trim().toLowerCase()] = d.slice(i + 1).trim();
  }
  return o;
};
const writeStyle = (e, o) => e.setAttribute('style', Object.entries(o).map(([k, v]) => k + ':' + v).join(';'));
const styleOf = e => new Proxy({}, {
  get(_, k) {
    if (k === 'setProperty') return (n, v) => { const o = styles(e); if (v === '' || v === null) delete o[n]; else o[n] = String(v); writeStyle(e, o); };
    if (k === 'removeProperty') return n => { const o = styles(e); delete o[n]; writeStyle(e, o); };
    if (k === 'getPropertyValue') return n => styles(e)[n] || '';
    if (k === 'cssText') return e.getAttribute('style') || '';
    return typeof k === 'string' ? styles(e)[camel(k)] || '' : undefined;
  },
  set(_, k, v) {
    if (k === 'cssText') { e.setAttribute('style', v); return true; }
    const o = styles(e);
    if (v === '' || v === null) delete o[camel(k)]; else o[camel(k)] = String(v);
    writeStyle(e, o);
    return true;
  }
});
const classList = e => {
  const read = () => (e.getAttribute('class') || '').split(/\s+/).filter(Boolean);
  const write = l => e.setAttribute('class', l.join(' '));
  return {
    add(...c) { const l = read(); for (const x of c) if (!l.includes(x)) l.push(x); write(l); },
    remove(...c) { write(read().filter(x => !c.includes(x))); },
    contains(c) { return read().includes(c); },
    toggle(c, force) { const on = force === undefined ? !read().includes(c) : !!force; on ? this.add(c) : this.remove(c); return on; },
    replace(a, b) { if (!this.contains(a)) return false; this.remove(a); this.add(b); return true; },
    get length() { return read().length; },
    item(i) { return read()[i] || null; },
    [Symbol.iterator]() { return read()[Symbol.iterator](); }
  };
};

class Element extends parent(NodeBase) {
  get nodeType() { return 1; }
  get tagName() { return N.tag(this.__id).toUpperCase(); }
  get nodeName() { return this.tagName; }
  get localName() { return N.tag(this.__id); }
  getAttribute(n) { return N.get(this.__id, n); }
  setAttribute(n, v) { N.set(this.__id, n, String(v)); }
  removeAttribute(n) { N.del(this.__id, n); }
  hasAttribute(n) { return N.get(this.__id, n) !== null; }
  toggleAttribute(n, f) { const on = f === undefined ? !this.hasAttribute(n) : !!f; on ? this.setAttribute(n, '') : this.removeAttribute(n); return on; }
  get innerHTML() { return N.html(this.__id); }
  set innerHTML(v) { N.setHtml(this.__id, String(v)); }
  get outerHTML() { const d = document.createElement('div'); d.appendChild(this.cloneNode(true)); return d.innerHTML; }
  get innerText() { return this.textContent; }
  set innerText(v) { this.textContent = v; }
  insertAdjacentHTML(where, html) {
    const w = where.toLowerCase(), p = this.parentNode;
    if (w === 'beforeend') N.insertHtml(this.__id, -1, html);
    else if (w === 'afterbegin') { const f = this.firstChild; N.insertHtml(this.__id, f ? f.__id : -1, html); }
    else if (w === 'beforebegin' && p) N.insertHtml(p.__id, this.__id, html);
    else if (w === 'afterend' && p) { const n = this.nextSibling; N.insertHtml(p.__id, n ? n.__id : -1, html); }
  }
  insertAdjacentElement(where, el) {
    const w = where.toLowerCase(), p = this.parentNode;
    if (w === 'beforeend') this.appendChild(el);
    else if (w === 'afterbegin') this.insertBefore(el, this.firstChild);
    else if (w === 'beforebegin' && p) p.insertBefore(el, this);
    else if (w === 'afterend' && p) p.insertBefore(el, this.nextSibling);
    return el;
  }
  before(...a) { const p = this.parentNode; if (p) for (const x of a) N.insert(p.__id, asNode(x), this.__id); }
  after(...a) { const p = this.parentNode; if (!p) return; const n = this.nextSibling; for (const x of a) N.insert(p.__id, asNode(x), n ? n.__id : -1); }
  replaceWith(...a) { this.before(...a); this.remove(); }
  matches(s) { let r = this; while (r.parentNode) r = r.parentNode; return r.querySelectorAll(s).includes(this); }
  closest(s) { for (let e = this; e && e.nodeType === 1; e = e.parentNode) if (e.matches(s)) return e; return null; }
  get nextElementSibling() { let n = this.nextSibling; while (n && n.nodeType !== 1) n = n.nextSibling; return n; }
  get previousElementSibling() { let n = this.previousSibling; while (n && n.nodeType !== 1) n = n.previousSibling; return n; }
  get style() { return styleOf(this); }
  set style(v) { this.setAttribute('style', v); }
  get classList() { return classList(this); }
  get className() { return this.getAttribute('class') || ''; }
  set className(v) { this.setAttribute('class', v); }
  get dataset() {
    const e = this;
    return new Proxy({}, {
      get(_, k) { const v = e.getAttribute('data-' + camel(String(k))); return v === null ? undefined : v; },
      set(_, k, v) { e.setAttribute('data-' + camel(String(k)), v); return true; }
    });
  }
  get value() {
    if (this.localName === 'option') { const v = this.getAttribute('value'); return v === null ? this.textContent.trim() : v; }
    return N.value(this.__id);
  }
  set value(v) { if (this.localName === 'option') this.setAttribute('value', v); else N.setValue(this.__id, v === null ? '' : String(v)); }
  get options() { return this.querySelectorAll('option'); }
  get selectedIndex() {
    const o = this.options, v = N.value(this.__id);
    let i = o.findIndex(x => x.value === v);
    if (i < 0) i = o.findIndex(x => x.hasAttribute('selected'));
    return i < 0 && o.length ? 0 : i;
  }
  set selectedIndex(i) { const o = this.options[i]; if (o) N.setValue(this.__id, o.value); }
  get selectedOptions() { const o = this.options[this.selectedIndex]; return o ? [o] : []; }
  get selected() { return this.hasAttribute('selected'); }
  set selected(v) { this.toggleAttribute('selected', !!v); if (v) { const s = this.closest('select'); if (s) N.setValue(s.__id, this.value); } }
  add(option, before) { this.insertBefore(option, before || null); }
  get text() { return this.textContent; }
  set text(v) { this.textContent = v; }
  get checked() { return N.checked(this.__id); }
  set checked(v) { N.setChecked(this.__id, !!v); }
  get hidden() { return this.hasAttribute('hidden'); }
  set hidden(v) { this.toggleAttribute('hidden', !!v); }
  get disabled() { return this.hasAttribute('disabled'); }
  set disabled(v) { this.toggleAttribute('disabled', !!v); }
  get open() { return this.hasAttribute('open'); }
  set open(v) { this.toggleAttribute('open', !!v); }
  get form() { return this.closest('form'); }
  get elements() {
    const list = this.querySelectorAll('input,select,textarea,button');
    for (const e of list) for (const k of [e.getAttribute('name'), e.getAttribute('id')])
      if (k && !(k in list)) Object.defineProperty(list, k, { value: e });
    return list;
  }
  get href() { const v = this.getAttribute('href'); return v === null ? '' : N.resolve(v); }
  set href(v) { this.setAttribute('href', v); }
  get src() { const v = this.getAttribute('src'); return v === null ? '' : N.resolve(v); }
  set src(v) { this.setAttribute('src', v); }
  get offsetWidth() { return 0; }
  get offsetHeight() { return 0; }
  get clientWidth() { return this.tagName === 'HTML' || this.tagName === 'BODY' ? 320 : 0; }
  get clientHeight() { return 0; }
  getBoundingClientRect() {
    // Seule la position verticale est connue.
    const box = N.rect(this.__id);
    let top = 0, height = 0, left = 0, width = 0;
    if (box) { const [t, h, l, w] = box.split(',').map(Number); top = t - N.scroll(); height = h; left = l; width = w; }
    return { x: left, y: top, top, left, right: left + width, bottom: top + height, width, height };
  }
  focus() {} blur() {}
  setPointerCapture() { g.__captured = this; }
  releasePointerCapture() { g.__captured = null; }
  hasPointerCapture() { return g.__captured === this; }
  scrollIntoView() { const box = N.rect(this.__id); if (box) N.scrollTo(Number(box.split(',')[0])); }
  getComputedTextLength() { return this.textContent.length * 6; }
  getBBox() { return { x: 0, y: 0, width: this.getComputedTextLength(), height: 12 }; }
  setAttributeNS(_, n, v) { this.setAttribute(n.replace(/^.*:/, ''), v); }
  getAttributeNS(_, n) { return this.getAttribute(n); }
  get tabIndex() { return Number(this.getAttribute('tabindex') || 0); }
  set tabIndex(v) { this.setAttribute('tabindex', v); }
  animate() { return { cancel() {}, finished: Promise.resolve() }; }
  // Le « canvas » n'est pas dessiné : un contexte qui accepte tout évite d'arrêter le script.
  getContext() {
    const gradient = { addColorStop() {} };
    return new Proxy({ canvas: this }, { get(t, k) {
      if (k in t) return t[k];
      if (k === 'measureText') return s => ({ width: String(s).length * 6 });
      if (k === 'getImageData' || k === 'createImageData') return () => ({ data: [] });
      return () => gradient;
    } });
  }
  getAnimations() { return []; }
  click() { dispatch(this, 'click'); }
}
for (const n of ['id', 'title', 'name', 'type', 'alt', 'rel', 'placeholder', 'content', 'lang', 'action', 'method', 'min', 'max'])
  Object.defineProperty(Element.prototype, n, { configurable: true,
    get() { return this.getAttribute(n) || ''; }, set(v) { this.setAttribute(n, v); } });

// Propriétés « onclick » et semblables.
for (const t of ['click', 'change', 'input', 'submit', 'load'])
  Object.defineProperty(Element.prototype, 'on' + t, { configurable: true,
    get() { const h = handlers.get(this.__id); return (h && h[t]) || null; },
    set(f) { let h = handlers.get(this.__id); if (!h) handlers.set(this.__id, h = {}); h[t] = f; } });

const DocumentBase = parent(Target);
const document = new DocumentBase();
// Parcours dans l'ordre du document ; la liste est dressée au premier appel.
document.createTreeWalker = (root, show = -1, filter) => {
  let list = null, at = -1;
  const accept = filter && (typeof filter === 'function' ? filter : filter.acceptNode.bind(filter));
  const build = () => {
    list = [];
    const visit = node => {
      for (const child of node.childNodes) {
        const shown = show === -1 || (show & (child.nodeType === 1 ? 1 : child.nodeType === 3 ? 4 : 0));
        const verdict = shown && accept ? accept(child) : shown ? 1 : 3;
        if (verdict === 1) list.push(child);
        if (verdict !== 2 && child.nodeType === 1) visit(child);
      }
    };
    visit(root);
  };
  return { root, currentNode: root,
    nextNode() { if (!list) build(); if (at + 1 >= list.length) return null; this.currentNode = list[++at]; return this.currentNode; },
    previousNode() { if (!list || at <= 0) return null; this.currentNode = list[--at]; return this.currentNode; } };
};
Object.defineProperty(document, '__id', { value: N.root() });
cache.set(document.__id, document);
const first = s => document.querySelector(s);
get(document, {
  nodeType: { value: 9 },
  parentNode: { value: null },
  childNodes: { get: () => all(N.children(document.__id)) },
  firstChild: { get: () => document.childNodes[0] || null },
  documentElement: { get: () => first('html') },
  head: { get: () => first('head') || first('html') },
  body: { get: () => first('body') },
  title: { get: () => N.title(), set: v => N.setTitle(String(v)) },
  readyState: { writable: true, value: 'loading' },
  cookie: { writable: true, value: '' },
  referrer: { value: '' },
  forms: { get: () => document.querySelectorAll('form') },
  images: { get: () => document.querySelectorAll('img') },
  links: { get: () => document.querySelectorAll('a[href]') },
  getElementById: { value: i => wrap(N.byId(String(i))) },
  getElementsByName: { value: n => document.querySelectorAll('[name="' + n + '"]') },
  createElement: { value: t => wrap(N.create(String(t))) },
  createElementNS: { value: (_, t) => wrap(N.create(String(t))) },
  createTextNode: { value: t => wrap(N.createText(String(t))) },
  createDocumentFragment: { value: () => wrap(N.create('div')) },
  write: { value: (...a) => N.write(a.join('')) },
  writeln: { value: (...a) => N.write(a.join('') + '\n') },
  location: { get: () => location, set: v => N.navigate(String(v)) },
  defaultView: { get: () => g }
});

// --- Événements ---
const win = { __key: 'window' };
function dispatch(target, event) {
  const ev = typeof event === 'string' ? { type: event, bubbles: true } : event;
  const type = ev.type;
  ev.target = target;
  ev.defaultPrevented = false;
  let stop = false, stopNow = false;
  ev.preventDefault = () => { ev.defaultPrevented = true; };
  ev.stopPropagation = () => { stop = true; };
  ev.stopImmediatePropagation = () => { stop = stopNow = true; };
  const path = [];
  if (target === g) path.push(g);
  else {
    for (let n = target; n; n = n.parentNode) path.push(n);
    path.push(g);
  }
  for (const node of path) {
    ev.currentTarget = node;
    const key = node === g ? 'window' : node.__id;
    const m = listeners.get(key);
    const list = m && m[type] ? m[type].slice() : [];
    let prop = null;
    if (node === g) prop = g['on' + type];
    else if (node.nodeType === 1) {
      prop = node['on' + type];
      const code = node.getAttribute('on' + type);
      if (!prop && code !== null) {
        try { prop = new Function('event', code); } catch (e) { report(e); }
      }
    } else prop = node['on' + type];
    if (typeof prop === 'function') {
      try { if (prop.call(node, ev) === false) ev.defaultPrevented = true; } catch (e) { report(e); }
    }
    for (const fn of list) {
      if (stopNow) break;
      try { typeof fn === 'function' ? fn.call(node, ev) : fn.handleEvent(ev); } catch (e) { report(e); }
    }
    if (stop || ev.bubbles === false) break;
  }
  return !ev.defaultPrevented;
}
const report = e => g.console.error(e);

g.__dispatch = (id, type) => dispatch(wrap(id), type) ? 1 : 0;
// 0 : rien ; 1 : seulement un écouteur global (délégation) ; 2 : l'élément ou un parent réagit.
const pressEvents = ['click', 'pointerdown', 'pointerup', 'mousedown', 'mouseup'];
Object.defineProperty(g, 'scrollY', { get: () => N.scroll() });
Object.defineProperty(g, 'pageYOffset', { get: () => N.scroll() });
g.__clickable = id => {
  const has = key => { const m = listeners.get(key); return !!m && pressEvents.some(t => m[t] && m[t].length); };
  let weak = false;
  for (let n = wrap(id); n; n = n.parentNode) {
    const name = n.localName;
    if (n.nodeType !== 1 || name === 'body' || name === 'html') { if (has(n.__id)) weak = true; continue; }
    if (name === 'button' || name === 'summary' || name === 'label' || /^(button|tab|radio|option|switch|link)$/.test(n.getAttribute('role') || '') ||
        has(n.__id) || n.onclick || n.getAttribute('onclick') !== null) return 2;
  }
  return weak || has('window') || document.onclick || g.onclick ? 1 : 0;
};
// Un toucher : les événements qu'enverrait un doigt, dans l'ordre.
const pointerEvent = (type, x, y) => ({ type, bubbles: true, button: 0, buttons: type === 'pointerup' || type === 'mouseup' || type === 'click' ? 0 : 1,
  detail: 1, pointerId: 1, pointerType: 'touch', isPrimary: true, isTrusted: true,
  clientX: x, clientY: y, pageX: x, pageY: y + N.scroll() });
g.__draggable = id => {
  const has = (key, type) => { const m = listeners.get(key); return !!(m && m[type] && m[type].length); };
  for (let n = wrap(id); n; n = n.parentNode) {
    if (n.nodeType !== 1 || n.localName === 'body' || n.localName === 'html') continue;
    if (has(n.__id, 'pointerdown') && has(n.__id, 'pointermove')) return 1;
  }
  return 0;
};
let dragTarget = null;
g.__pointer = (id, type, x, y) => {
  if (type === 'pointerdown') { g.__captured = null; dragTarget = wrap(id); }
  // La page a pu redessiner ce qu'on tenait : l'élément qui a « capturé » le doigt prime.
  const target = g.__captured || dragTarget;
  if (target) dispatch(target, pointerEvent(type, x, y));
  if (type === 'pointerup') { g.__captured = null; dragTarget = null; }
  return 0;
};
g.__tap = (id, x, y) => {
  g.__captured = null;
  const target = wrap(id);
  let allowed = true;
  for (const type of ['pointerdown', 'mousedown', 'pointerup', 'mouseup', 'click']) {
    const ok = dispatch(g.__captured && type !== 'click' ? g.__captured : target, pointerEvent(type, x, y));
    if (type === 'click') allowed = ok;
  }
  return allowed ? 1 : 0;
};

// --- Minuteries ---
let timers = [], nextId = 1;
const timer = (fn, delay, args, every) => {
  if (timers.length >= 64) return 0;
  delay = Math.max(0, Number(delay) || 0);
  timers.push({ id: nextId, at: Date.now() + delay, delay, fn, args, every });
  return nextId++;
};
const fire = t => {
  if (t.every) t.at = Date.now() + Math.max(t.delay, 100); else timers = timers.filter(x => x !== t);
  try { typeof t.fn === 'function' ? t.fn(...t.args) : (0, eval)(String(t.fn)); } catch (e) { report(e); }
};
const earliest = () => timers.reduce((a, b) => (!a || b.at < a.at) ? b : a, null);
g.__tick = () => {
  for (let i = 0; i < 16; i++) {
    const t = earliest();
    if (!t || t.at > Date.now()) return t ? t.at - Date.now() : -1;
    fire(t);
  }
  return 30;
};
g.__ready = () => {
  document.readyState = 'interactive';
  dispatch(document, { type: 'DOMContentLoaded', bubbles: true });
  document.readyState = 'complete';
  dispatch(g, { type: 'load', bubbles: false });
  const body = document.body, attr = body && body.getAttribute('onload');
  if (attr) try { new Function(attr).call(body); } catch (e) { report(e); }
  // Les minuteries courtes s'exécutent avant le premier affichage.
  for (let i = 0; i < 40; i++) {
    const t = earliest();
    if (!t || t.every || t.delay > 500) break;
    fire(t);
  }
  return 0;
};

// --- Fenêtre ---
const parts = () => /^([a-z]+:)\/\/([^\/?#]*)([^?#]*)(\?[^#]*)?(#.*)?$/i.exec(N.url()) || ['', '', '', '', '', ''];
const location = {
  get href() { return N.url(); }, set href(v) { N.navigate(String(v)); },
  get protocol() { return parts()[1]; }, get host() { return parts()[2]; },
  get hostname() { return parts()[2].split(':')[0]; },
  get pathname() { return parts()[3] || '/'; },
  get search() { return parts()[4] || ''; }, set search(v) { N.navigate(location.pathname + (String(v)[0] === '?' ? v : '?' + v)); },
  get hash() { return parts()[5] || ''; }, set hash(v) { N.navigate(String(v)[0] === '#' ? v : '#' + v); },
  get origin() { return parts()[1] + '//' + parts()[2]; },
  assign(v) { N.navigate(String(v)); }, replace(v) { N.navigate(String(v)); }, reload() { N.navigate(N.url()); },
  toString() { return N.url(); }
};
const storage = () => {
  const m = new Map();
  return { getItem: k => m.has(String(k)) ? m.get(String(k)) : null, setItem: (k, v) => {
    // Les gros contenus (copies des données de la page) ne sont pas gardés : mémoire comptée.
    const s = String(v);
    if (s.length > 65536) { const e = new Error('QuotaExceededError'); e.name = 'QuotaExceededError'; throw e; }
    m.set(String(k), s);
  },
    removeItem: k => { m.delete(String(k)); }, clear: () => m.clear(), key: i => [...m.keys()][i] || null,
    get length() { return m.size; } };
};
const born = Date.now();
// Le moteur n'a pas « Intl » : formats français ou anglais courants.
const two = n => String(n).padStart(2, '0');
const french = l => !String(l || 'fr').startsWith('en');
const number = (v, locale, o) => {
  o = o || {};
  const min = o.minimumFractionDigits || (o.style === 'currency' ? 2 : 0);
  const max = Math.max(min, o.maximumFractionDigits === undefined ? (o.style === 'currency' ? 2 : 3) : o.maximumFractionDigits);
  if (!Number.isFinite(v)) return String(v);
  let [int, dec = ''] = Math.abs(o.style === 'percent' ? v * 100 : v).toFixed(Math.min(max, 20)).split('.');
  while (dec.length > min && dec.endsWith('0')) dec = dec.slice(0, -1);
  const fr = french(locale);
  if (o.useGrouping !== false) int = int.replace(/\B(?=(\d{3})+(?!\d))/g, fr ? '\u202f' : ',');
  let out = (v < 0 ? '-' : o.signDisplay === 'always' || (o.signDisplay === 'exceptZero' && v > 0) ? '+' : '') + int + (dec ? (fr ? ',' : '.') + dec : '');
  if (o.style === 'percent') out += fr ? '\u202f%' : '%';
  if (o.style === 'currency') out = fr ? out + '\u00a0€' : '€' + out;
  return out;
};
const months = ['janvier', 'février', 'mars', 'avril', 'mai', 'juin', 'juillet', 'août', 'septembre', 'octobre', 'novembre', 'décembre'];
const date = (d, locale, o) => {
  d = d === undefined ? new Date() : new Date(d);
  if (isNaN(d)) return 'Invalid Date';
  o = o || {};
  if (String(locale).endsWith('-CA')) return d.getFullYear() + '-' + two(d.getMonth() + 1) + '-' + two(d.getDate());
  if (o.month === 'long' || o.month === 'short') {
    const m = months[d.getMonth()];
    return [o.day ? d.getDate() : '', o.month === 'short' ? m.slice(0, 4) : m, o.year ? d.getFullYear() : ''].filter(x => x !== '').join(' ');
  }
  return two(d.getDate()) + '/' + two(d.getMonth() + 1) + '/' + d.getFullYear();
};
Number.prototype.toLocaleString = function (l, o) { return number(Number(this), l, o); };
Date.prototype.toLocaleDateString = function (l, o) { return date(this, l, o); };
Date.prototype.toLocaleTimeString = function () { return two(this.getHours()) + ':' + two(this.getMinutes()); };
Date.prototype.toLocaleString = function (l, o) { return this.toLocaleDateString(l, o) + ' ' + this.toLocaleTimeString(); };
const Intl = {
  NumberFormat: function (l, o) { return { format: v => number(Number(v), l, o) }; },
  DateTimeFormat: function (l, o) { return {
    format: v => date(v, l, o),
    // Fuseaux inconnus : on suppose l'heure française (UTC+1, +2 en été).
    formatToParts: v => {
      let t = v === undefined ? Date.now() : +v;
      const utc = o && o.timeZone === 'UTC', y = new Date(t).getUTCFullYear();
      const change = month => { const d = new Date(Date.UTC(y, month, 31, 1)); return d.getTime() - d.getUTCDay() * 864e5; };
      if (!utc) t += t >= change(2) && t < change(9) ? 72e5 : 36e5;
      const d = new Date(t), two = n => String(n).padStart(2, '0');
      return [['year', String(d.getUTCFullYear())], ['month', two(d.getUTCMonth() + 1)], ['day', two(d.getUTCDate())],
        ['hour', two(d.getUTCHours())], ['minute', two(d.getUTCMinutes())], ['second', two(d.getUTCSeconds())]]
        .map(([type, value]) => ({ type, value }));
    },
    resolvedOptions: () => ({ timeZone: (o && o.timeZone) || 'Europe/Paris', locale: String(l || 'fr-FR') })
  }; }
};
const nothing = () => {};
class URLSearchParams {
  constructor(q) {
    this.p = [];
    if (q && typeof q === 'object') this.p = Object.entries(q).map(([k, v]) => [k, String(v)]);
    else for (const part of String(q || '').replace(/^\?/, '').split('&')) {
      if (!part) continue;
      const i = part.indexOf('='), dec = s => { try { return decodeURIComponent(s.replace(/\+/g, ' ')); } catch (e) { return s; } };
      this.p.push(i < 0 ? [dec(part), ''] : [dec(part.slice(0, i)), dec(part.slice(i + 1))]);
    }
  }
  get(k) { const e = this.p.find(x => x[0] === k); return e ? e[1] : null; }
  getAll(k) { return this.p.filter(x => x[0] === k).map(x => x[1]); }
  has(k) { return this.p.some(x => x[0] === k); }
  set(k, v) { this.delete(k); this.append(k, v); }
  append(k, v) { this.p.push([k, String(v)]); }
  delete(k) { this.p = this.p.filter(x => x[0] !== k); }
  forEach(f) { for (const [k, v] of this.p) f(v, k, this); }
  entries() { return this.p.slice()[Symbol.iterator](); }
  [Symbol.iterator]() { return this.entries(); }
  toString() { return this.p.map(([k, v]) => encodeURIComponent(k) + '=' + encodeURIComponent(v)).join('&'); }
}
class URL {
  constructor(u, base) {
    const href = base === undefined ? String(u) : N.join(String(base), String(u));
    const m = /^([a-z][a-z0-9+.-]*:)\/\/([^\/?#]*)([^?#]*)(\?[^#]*)?(#.*)?$/i.exec(href);
    if (!m) throw new TypeError('adresse invalide');
    this.protocol = m[1]; this.host = m[2]; this.hostname = m[2].split(':')[0]; this.port = m[2].split(':')[1] || '';
    this.pathname = m[3] || '/'; this.hash = m[5] || ''; this.searchParams = new URLSearchParams(m[4] || '');
  }
  get origin() { return this.protocol + '//' + this.host; }
  get search() { const q = this.searchParams.toString(); return q ? '?' + q : ''; }
  get href() { return this.origin + this.pathname + this.search + this.hash; }
  toString() { return this.href; }
}
class Observer { observe() {} unobserve() {} disconnect() {} takeRecords() { return []; } }
Object.assign(g, {
  window: g, self: g, top: g, parent: g, document,
  console: { log: nothing, info: nothing, warn: nothing, debug: nothing, error: nothing },
  navigator: { userAgent: 'Mozilla/5.0 (Nintendo 3DS) Nomade3DS', language: 'fr', languages: ['fr', 'en'], onLine: true, cookieEnabled: false },
  screen: { width: 400, height: 240, availWidth: 400, availHeight: 240 },
  innerWidth: 400, innerHeight: 240, devicePixelRatio: 1, scrollX: 0, pageXOffset: 0,
  localStorage: storage(), sessionStorage: storage(),
  history: { length: 1, state: null, pushState: nothing, replaceState: nothing, back: nothing, forward: nothing, go: nothing },
  setTimeout: (f, d, ...a) => timer(f, d, a, false),
  setInterval: (f, d, ...a) => timer(f, d, a, true),
  clearTimeout: id => { timers = timers.filter(t => t.id !== id); },
  clearInterval: id => { timers = timers.filter(t => t.id !== id); },
  requestAnimationFrame: f => timer(f, 100, [Date.now()], false),
  cancelAnimationFrame: id => { timers = timers.filter(t => t.id !== id); },
  queueMicrotask: f => { Promise.resolve().then(f); },
  alert: m => N.message(String(m)),
  confirm: m => { N.message(String(m)); return false; },
  prompt: () => null,
  scrollTo: (a, b) => { const y = a && typeof a === 'object' ? a.top : b; if (y !== undefined) N.scrollTo(Number(y)); },
  scrollBy: (a, b) => { const y = a && typeof a === 'object' ? a.top : b; if (y) N.scrollTo(N.scroll() + Number(y)); },
  scroll: (a, b) => g.scrollTo(a, b),
  NodeFilter: { SHOW_ALL: -1, SHOW_ELEMENT: 1, SHOW_TEXT: 4, FILTER_ACCEPT: 1, FILTER_REJECT: 2, FILTER_SKIP: 3 },
  open: u => { if (u) N.navigate(String(u)); return null; }, close: nothing,
  getComputedStyle: e => ({ getPropertyValue: n => e.style.getPropertyValue(n) || (String(n).startsWith('--') ? N.cssVar(e.__id, String(n)) : ''),
    display: e.style.display, visibility: e.style.visibility }),
  // Sans animations, les pages montrent directement leur état final.
  matchMedia: q => ({ matches: /prefers-reduced-motion:\s*reduce/.test(q), addListener: nothing, removeListener: nothing, addEventListener: nothing, removeEventListener: nothing }),
  addEventListener: (t, f) => Target.prototype.addEventListener.call(win, t, f),
  removeEventListener: (t, f) => Target.prototype.removeEventListener.call(win, t, f),
  dispatchEvent: e => dispatch(g, e),
  Event: class { constructor(type, o) { this.type = type; this.bubbles = !!(o && o.bubbles); this.detail = o && o.detail; } },
  Element, HTMLElement: Element, Node: NodeBase, URL, URLSearchParams, Intl,
  fetch: (input, o) => new Promise((resolve, reject) => {
    const method = String((o && o.method) || 'GET').toUpperCase();
    const r = method === 'GET' ? N.fetch(String(input.url || input)) : null;
    if (!r) { reject(new TypeError('requête refusée')); return; }
    const [status, url, type, body] = r;
    resolve({ ok: status >= 200 && status < 300, status, url, redirected: false,
      headers: { get: n => String(n).toLowerCase() === 'content-type' ? type : null },
      text: () => Promise.resolve(body), json: () => new Promise(f => f(JSON.parse(body))) });
  }),
  performance: { now: () => Date.now() - born, getEntriesByType: () => [] },
  AbortSignal: { timeout: () => ({ aborted: false }) },
  AbortController: class { constructor() { this.signal = { aborted: false, addEventListener: nothing }; } abort() { this.signal.aborted = true; } },
  MutationObserver: Observer, IntersectionObserver: Observer, ResizeObserver: Observer
});
g.CustomEvent = g.Event;
Object.defineProperty(g, 'location', { get: () => location, set: v => N.navigate(String(v)) });
})(globalThis);
)JS";
