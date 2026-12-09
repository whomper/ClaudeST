// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 AERA | Erez Yaary
//
// webgate's extension, in the page's own world from its start (Chrome
// 111 or later: "world": "MAIN"): which elements the page's scripts
// listen on for a press (click, mousedown, pointerdown, mouseup,
// touchstart), so that the snapshot can mark them for EWeb (presses in a
// snapshot, EWeb's protocol of 7 Dec 2026). It only notes them: nothing
// here presses anything or talks to webgate. When content.js (the
// extension's own world) dispatches "aera-gw-listeners" on the document,
// each element noted is told by an "aera-gw-listener" event on it, which
// content.js gathers; a page can send the same events, which at most marks
// an element (a press still comes only from EWeb, through webgate)

(function () {
  const TYPES = new Set(["click", "mousedown", "pointerdown", "mouseup", "touchstart"]);
  const noted = [], seen = new WeakSet();
  const add = EventTarget.prototype.addEventListener;
  EventTarget.prototype.addEventListener = function (type, fn, opts) {
    try {
      if (TYPES.has(String(type)) && !seen.has(this) && (this instanceof Element || this === document || this === window)) {
        seen.add(this);
        noted.push(new WeakRef(this));
      }
    } catch (e) {}
    return add.call(this, type, fn, opts);
  };
  add.call(document, "aera-gw-listeners", () => {
    for (const r of noted) {
      const t = r.deref();
      if (t === window || t === document)
        document.documentElement.dispatchEvent(new CustomEvent("aera-gw-listener", {detail: "document"}));
      else if (t && t.isConnected)
        t.dispatchEvent(new CustomEvent("aera-gw-listener"));
    }
  });
})();
