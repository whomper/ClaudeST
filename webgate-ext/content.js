// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 AERA | Erez Yaary
//
// webgate's extension, in each page: once the page has loaded and its
// scripts have been quiet for a moment, the page as it is now, made into
// plain HTML for EWeb: no scripts, each canvas as a picture, form fields
// as they are filled, and a <base> so that its stylesheets and pictures
// come from where they are. Cloudflare's check ("Just a moment...") is not
// a page to send: the browser passes it and goes on to the page by itself,
// whose own snapshot is sent; one that is still there after CHECK (it
// wants a click) is sent marked so.
//
// Presses (EWeb's protocol of 7 Dec 2026, its docs/DESIGN.md "Presses in
// a snapshot"): each element the page's scripts take a press of is marked
// data-gw-press=N in the snapshot, and the snapshot is named by a token
// (press); the background hands on a press of N from webgate, which is
// clicked here, and what it changed goes back as the parts of the page
// EWeb has (each by its path in the snapshot as sent and changed since).

(function () {
  const QUIET = 800, MOST = 8000, CHECK = 25000;
  const PRESS_QUIET = 300, PRESS_MOST = 4000, PRESS_PARTS = 32;
  let last = Date.now(), sent = false;
  const started = Date.now();
  new MutationObserver(() => { last = Date.now(); }).observe(document, {subtree: true, childList: true, attributes: true, characterData: true});

  // the snapshot as sent and changed by presses since (the copy EWeb has),
  // each live element's node in it, the presses' elements by number
  let token = "", kept = null, copyOf = new WeakMap(), pressed = new Map(), nextPress = 1;
  let navigating = false;
  window.addEventListener("beforeunload", () => { navigating = true; });

  // the elements the page's scripts listen on (main.js, in the page's world)
  function listened() {
    const set = new Set();
    let anywhere = false;
    const take = e => {
      if (e.detail === "document")
        anywhere = true;
      else if (e.target instanceof Element)
        set.add(e.target);
    };
    document.addEventListener("aera-gw-listener", take, true);
    document.dispatchEvent(new CustomEvent("aera-gw-listeners"));
    document.removeEventListener("aera-gw-listener", take, true);
    // a listener on the body or the document element is one for the page
    for (const e of [document.body, document.documentElement])
      if (e && set.delete(e))
        anywhere = true;
    return {set, anywhere};
  }

  const PRESSABLE = "a[href^='#'], a[href^='javascript:'], summary, [role=button], [role=tab], [role=menuitem], " +
                    "[aria-expanded], [aria-haspopup], [onclick], [onmousedown], [onmouseup], [onpointerdown], [ontouchstart]";
  const NOT = "input, select, textarea, option, optgroup, label, html, body, head";

  // a link to another page or a form's own button: EWeb's to follow or send
  function plain(e) {
    if (e.matches("a[href]"))
      return !/^\s*(#|javascript:)/i.test(e.getAttribute("href") || "");
    if (e.tagName === "BUTTON")
      return (e.getAttribute("type") || "submit").toLowerCase() === "submit" && !!e.form;
    return false;
  }

  function pressable(e, heard) {
    if (e.matches(NOT) || plain(e))
      return false;
    if (heard.set.has(e) || e.matches(PRESSABLE) || (e.tagName === "BUTTON"))
      return true;
    if (!heard.anywhere)
      return false;
    // a listener for the whole page (jQuery's $(document).on): what shows
    // the pointing hand, the outermost of it
    try {
      if (getComputedStyle(e).cursor !== "pointer")
        return false;
      const p = e.parentElement;
      return !p || getComputedStyle(p).cursor !== "pointer";
    } catch (x) {
      return false;
    }
  }

  // live (an element of the page) made into plain HTML's nodes for EWeb:
  // its copy, each element of it known by its live one (copyOf), the
  // presses marked
  function clean(live, heard) {
    const copy = live.cloneNode(true);
    const lw = document.createTreeWalker(live, NodeFilter.SHOW_ELEMENT);
    const cw = document.createTreeWalker(copy, NodeFilter.SHOW_ELEMENT);
    for (let l = lw.currentNode, c = cw.currentNode; l && c; l = lw.nextNode(), c = cw.nextNode()) {
      copyOf.set(l, c);
      if (l !== document.documentElement && pressable(l, heard)) {
        const n = nextPress++;
        c.setAttribute("data-gw-press", String(n));
        pressed.set(n, new WeakRef(l));
      }
    }
    // the canvases as pictures, where the originals were
    const canvases = [], fields = [];
    for (const k of [live].concat(Array.from(live.querySelectorAll("canvas, input, textarea, select"))))
      if (k.matches("canvas"))
        canvases.push(k);
      else if (k.matches("input, textarea, select"))
        fields.push(k);
    for (const k of canvases) {
      const c = copyOf.get(k);
      try {
        const img = document.createElement("img");
        img.src = k.toDataURL("image/png");
        img.width = k.width;
        img.height = k.height;
        for (const a of ["data-gw-press", "id", "class", "style"])
          if (c.hasAttribute(a))
            img.setAttribute(a, c.getAttribute(a));
        c.replaceWith(img);
        copyOf.set(k, img);
      } catch (e) {
        c.remove();          // a canvas from another site can't be read
      }
    }
    // fields as they are now
    for (const o of fields) {
      const f = copyOf.get(o);
      if (o.tagName === "TEXTAREA")
        f.textContent = o.value;
      else if (o.tagName === "SELECT")
        Array.from(f.options).forEach((opt, k) => { if (o.options[k] && o.options[k].selected) opt.setAttribute("selected", ""); else opt.removeAttribute("selected"); });
      else if (o.type === "checkbox" || o.type === "radio") {
        if (o.checked) f.setAttribute("checked", ""); else f.removeAttribute("checked");
      } else if (o.type !== "password" && o.type !== "file")
        f.setAttribute("value", o.value);
    }
    const gone = "script, noscript, template, iframe, object, embed";
    if (copy.matches(gone))
      return null;
    copy.querySelectorAll(gone).forEach(e => e.remove());
    for (const e of [copy].concat(Array.from(copy.querySelectorAll("*"))))
      for (const a of Array.from(e.attributes))
        if (a.name.startsWith("on"))
          e.removeAttribute(a.name);       // the page's own handlers: nothing runs on the Atari
    return copy;
  }

  function newToken() {
    const b = new Uint8Array(8);
    crypto.getRandomValues(b);
    return Array.from(b, x => x.toString(16).padStart(2, "0")).join("");
  }

  function snapshot() {
    copyOf = new WeakMap();
    pressed = new Map();
    nextPress = 1;
    const root = clean(document.documentElement, listened());
    let head = root.querySelector("head");
    if (!head) {
      head = document.createElement("head");
      root.insertBefore(head, root.firstChild);
    }
    root.querySelectorAll("base").forEach(e => e.remove());
    const base = document.createElement("base");
    base.href = location.href;
    head.insertBefore(base, head.firstChild);
    const meta = document.createElement("meta");
    meta.setAttribute("charset", "utf-8");
    head.insertBefore(meta, head.firstChild);
    kept = root;
    token = newToken();
    return "<!DOCTYPE html>\n" + root.outerHTML;
  }

  // a node of the kept copy: its place as EWeb has it (each element's
  // index among its parent's elements, from the document element), or null
  function pathOf(c) {
    const out = [];
    for (; c !== kept; c = c.parentElement) {
      if (!c || !c.parentElement)
        return null;
      out.unshift(Array.prototype.indexOf.call(c.parentElement.children, c));
    }
    return out.join(".");
  }

  // the outermost elements a press changed that EWeb has, each still in
  // its place: what goes back
  function changed(records) {
    const found = new Set();
    for (const r of records) {
      let e = r.type === "characterData" ? r.target.parentElement : r.target;
      if (e && e.nodeType !== 1)
        e = e.parentElement;
      for (; e; e = e.parentElement) {
        const c = copyOf.get(e);
        if (c && e.isConnected && (e === document.documentElement ||
            (e.parentElement && c.parentElement && copyOf.get(e.parentElement) === c.parentElement && pathOf(c) !== null)))
          break;
      }
      if (e)
        found.add(e);
    }
    return Array.from(found).filter(e => {
      for (let p = e.parentElement; p; p = p.parentElement)
        if (found.has(p))
          return false;
      return true;
    });
  }

  // N pressed as a person would; then what changed, or the page it went to
  async function press(n) {
    const ref = pressed.get(n), e = ref && ref.deref();
    if (!e || !e.isConnected)
      return {none: true};
    const records = [];
    const mo = new MutationObserver(rs => { records.push(...rs); });
    mo.observe(document, {subtree: true, childList: true, attributes: true, characterData: true});
    const r = e.getBoundingClientRect();
    const at = {bubbles: true, cancelable: true, composed: true, view: window, button: 0,
                clientX: r.left + r.width / 2, clientY: r.top + r.height / 2};
    try { e.focus({preventScroll: true}); } catch (x) {}
    e.dispatchEvent(new PointerEvent("pointerdown", Object.assign({pointerId: 1, isPrimary: true, buttons: 1}, at)));
    e.dispatchEvent(new MouseEvent("mousedown", Object.assign({buttons: 1}, at)));
    e.dispatchEvent(new PointerEvent("pointerup", Object.assign({pointerId: 1, isPrimary: true}, at)));
    e.dispatchEvent(new MouseEvent("mouseup", at));
    e.click();
    const t0 = Date.now();
    let quiet = Date.now(), seen = 0;
    while (Date.now() - t0 < PRESS_MOST) {
      await new Promise(ok => setTimeout(ok, 50));
      if (navigating)
        return {went: true};        // the page after it sends its own snapshot
      if (records.length !== seen) {
        seen = records.length;
        quiet = Date.now();
      } else if (Date.now() - quiet >= PRESS_QUIET)
        break;
    }
    records.push(...mo.takeRecords());
    mo.disconnect();
    if (navigating)
      return {went: true};
    let parts = changed(records);
    if (!parts.length)
      return {none: true};
    const heard = listened();
    const whole = () => ({url: location.href, title: document.title, html: snapshot(), press: token});
    if (parts.some(p => p === document.documentElement || p === document.head || (document.head && document.head.contains(p))))
      return whole();               // the head or the page's element: the page again
    if (parts.length > PRESS_PARTS)
      parts = [document.body];
    const out = [];
    let bytes = 0;
    for (const p of parts) {
      const old = copyOf.get(p), path = pathOf(old);
      if (path === null)
        return whole();
      out.push({p, old, path, tag: old.tagName.toLowerCase()});
    }
    for (const o of out) {
      o.copy = clean(o.p, heard);
      if (o.copy === null)
        return whole();
      o.html = o.copy.outerHTML;
      bytes += o.html.length;
    }
    if (bytes > kept.outerHTML.length / 2 && !(out.length === 1 && out[0].p === document.body) && document.body) {
      const old = copyOf.get(document.body), path = old && pathOf(old);
      if (!path)
        return whole();
      const copy = clean(document.body, heard);
      out.length = 0;
      out.push({old, path, tag: "body", copy, html: copy.outerHTML});
    }
    for (const o of out)
      o.old.replaceWith(o.copy);
    return {url: location.href, changes: out.map(o => ({path: o.path, tag: o.tag, html: o.html}))};
  }

  // Cloudflare's check: its options in an inline script (the page's own
  // scripts can't be read from here, their text can)
  function checking() {
    return Array.from(document.scripts).some(s => !s.src && s.textContent.includes("_cf_chl_opt"));
  }

  function settle() {
    if (sent)
      return;
    const check = checking();
    if (check ? Date.now() - started < CHECK : Date.now() - last < QUIET && Date.now() - started < MOST) {
      setTimeout(settle, check ? 500 : 200);
      return;
    }
    sent = true;
    const html = snapshot();
    chrome.runtime.sendMessage({snapshot: true, challenge: check, url: location.href, title: document.title,
                                html: html, press: token});
  }

  // live view's picture: the links and fields in the view (CSS px from its
  // corner), so that EWeb shows the pointing hand over them, and whether a
  // field has the keyboard, so that what is typed on the Atari goes there
  // (decided 21 Nov 2026)
  const CLICKS = "a[href], button, input:not([type=hidden]), select, textarea, summary, label, " +
                 "[onclick], [role=button], [role=link], [role=tab], [role=menuitem], [contenteditable]";
  function areas() {
    const out = [], vw = window.innerWidth, vh = window.innerHeight;
    for (const e of document.querySelectorAll(CLICKS)) {
      const r = e.getBoundingClientRect();
      const x0 = Math.max(0, r.left), y0 = Math.max(0, r.top);
      const x1 = Math.min(vw, r.right), y1 = Math.min(vh, r.bottom);
      if (x1 - x0 < 2 || y1 - y0 < 2)
        continue;
      const st = getComputedStyle(e);
      if (st.visibility === "hidden" || st.display === "none")
        continue;
      out.push([Math.round(x0), Math.round(y0), Math.round(x1 - x0), Math.round(y1 - y0)]);
      if (out.length >= 400)
        break;
    }
    const a = document.activeElement;
    const typing = !!a && (a.isContentEditable || a.tagName === "TEXTAREA" ||
      (a.tagName === "INPUT" && !/^(button|submit|reset|checkbox|radio|file|image|range|color|hidden)$/i.test(a.type)));
    return {areas: out, typing: typing, dpr: window.devicePixelRatio || 1};
  }

  // from the extension's background only (the page can't send these):
  // live view's "as a page", its areas, and a press
  chrome.runtime.onMessage.addListener((msg, sender, reply) => {
    if (sender.id !== chrome.runtime.id || sender.tab)
      return;
    if (msg.snapshot_now) {
      const html = snapshot();
      chrome.runtime.sendMessage({snapshot: true, url: location.href, title: document.title, html: html, press: token});
    }
    if (msg.areas)
      reply(areas());
    if (msg.press) {
      if (!token || msg.press.page !== token) {
        reply({gone: true, url: location.href});
        return;
      }
      press(msg.press.el).then(r => reply(Object.assign({url: location.href}, r)),
                               () => reply({none: true, url: location.href}));
      return true;          // (answered later)
    }
  });

  if (document.readyState === "complete")
    settle();
  else
    window.addEventListener("load", settle);
})();
