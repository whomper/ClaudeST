// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 AERA | Erez Yaary
//
// webgate's extension, its background: asks webgate on this Pi (the port
// in WEBGATE below) which address to open next, opens it in the browser's
// tab as you would, and sends back the snapshot the page's content.js
// makes once the page has settled. No automation protocol: the browser is
// an ordinary one, with its own profile.

const WEBGATE = "http://127.0.0.1:8281";
let wanted = null;          // {id, url} being opened
let handed = [];            // EWeb's cookies set for the page being opened: {url, name}
let handedAt = 0;

// EWeb's cookies are its logins: set for the page's own host, as session
// cookies (never written to the profile's disk), and taken out again once
// the snapshot is sent (2 Dec 2026). A cookie the browser already has by
// that name for this address is left out: the browser's stays as it is,
// so nothing in the profile is ever replaced, even if the browser is
// stopped in the middle of a page
async function hand(url, cookies) {
  await unhand();
  for (const c of cookies || []) {
    try {
      if (await chrome.cookies.get({url: url, name: c.name}))
        continue;
      await chrome.cookies.set({url: url, name: c.name, value: c.value, path: "/",
                                secure: url.startsWith("https:")});
      handed.push({url: url, name: c.name, value: c.value});
      handedAt = Date.now();
    } catch (e) {}
  }
}

async function unhand() {
  const done = handed;
  handed = [];
  for (const h of done) {
    try {
      // one the site has set again since (a login made by a form) is the site's: kept
      const now = await chrome.cookies.get({url: h.url, name: h.name});
      if (now && now.value === h.value)
        await chrome.cookies.remove({url: h.url, name: h.name});
    } catch (e) {}
  }
}

// the tab's page loaded (or 30 s gone by)
function loaded(id) {
  return new Promise(ok => {
    const done = () => { chrome.tabs.onUpdated.removeListener(on); clearTimeout(t); ok(); };
    const on = (tid, change) => { if (tid === id && change.status === "complete") done(); };
    const t = setTimeout(done, 30000);
    chrome.tabs.onUpdated.addListener(on);
  });
}

// a form through the browser (2 Dec 2026): sent from the page it is on,
// as a form of that page would send it, so that the site's own checks
// (Origin, its token among the fields) see its page; the page after it
// is the snapshot. The page it is on sends no snapshot of its own
async function submit(tab, w) {
  if (!tab)
    tab = await chrome.tabs.create({url: "about:blank"});
  if ((tab.url || "").split("#")[0] !== w.from.split("#")[0]) {
    const done = loaded(tab.id);
    await chrome.tabs.update(tab.id, {url: w.from});
    await done;
  }
  const [r] = await chrome.scripting.executeScript({
    target: {tabId: tab.id},
    func: (action, fields) => {
      const f = document.createElement("form");
      f.method = "post";
      f.action = action;
      f.enctype = "application/x-www-form-urlencoded";
      f.style.display = "none";
      for (const [n, v] of fields) {
        const i = document.createElement("input");
        i.type = "hidden";
        i.name = n;
        i.value = v;
        f.appendChild(i);
      }
      (document.body || document.documentElement).appendChild(f);
      HTMLFormElement.prototype.submit.call(f);
    },
    args: [w.url, w.form.map(c => [c.name, c.value])],
  });
  w.before = r && r.documentId;     // the form's page: its own snapshot isn't the answer
  w.sent = true;
}

// the browser's view sized to w x h for live view: the window made a
// normal one at the screen's top left, as big as that view and Chromium's
// bar; then a moment for the page to lay itself out again. Returns where
// the view is on the screen [ox, oy] (decided 30 Oct 2026: the picture as
// wide as EWeb's page and three of its screens tall, at 1:1)
async function fit(tab, w, h) {
  let win = await chrome.windows.get(tab.windowId);
  if (tab.width !== w || tab.height !== h) {
    if (win.state !== "normal")
      await chrome.windows.update(win.id, {state: "normal"});
    // the bar a normal window has comes a moment after it leaves full
    // screen: sized again until the tab is the size asked (3 tries)
    for (let i = 0; i < 3 && (tab.width !== w || tab.height !== h); i++) {
      win = await chrome.windows.get(win.id);
      tab = await chrome.tabs.get(tab.id);
      await chrome.windows.update(win.id, {left: 0, top: 0, width: w + (win.width - tab.width),
                                           height: h + (win.height - tab.height)});
      await new Promise(ok => setTimeout(ok, 500));
      win = await chrome.windows.get(win.id);
      tab = await chrome.tabs.get(tab.id);
    }
  }
  return [win.left + (win.width - tab.width), win.top + (win.height - tab.height)];
}

// the browser's view as a JPEG, width pixels wide at most (live view),
// and the view's own width
async function shot(width, quality) {
  const url = await chrome.tabs.captureVisibleTab(null, {format: "png"});
  const bmp = await createImageBitmap(await (await fetch(url)).blob());
  const w = Math.min(width, bmp.width), h = Math.round(bmp.height * w / bmp.width);
  const c = new OffscreenCanvas(w, h);
  c.getContext("2d").drawImage(bmp, 0, 0, w, h);
  const jpeg = await c.convertToBlob({type: "image/jpeg", quality: quality});
  return [new Uint8Array(await jpeg.arrayBuffer()), bmp.width];
}

// a press: EWeb's cookies for the tab's page handed in as for a page, the
// element clicked by content.js, the answer to webgate. A press that went
// to another page is answered by that page's snapshot (wanted, below)
async function press(tab, w) {
  let r = {gone: true};
  try {
    if (tab && /^https?:/.test(tab.url || "")) {
      await hand(tab.url, w.cookies);
      wanted = Object.assign({}, w, {pressing: true});
      r = await chrome.tabs.sendMessage(tab.id, {press: w.press}) || {gone: true};
    }
  } catch (e) {
    // the page unloaded before content.js could answer: the press went
    // to another page, whose snapshot answers it; else the tab is gone
    r = {gone: true};
    try {
      const t = await chrome.tabs.get(tab.id);
      if (t.status === "loading" || t.url !== tab.url)
        r = {went: true};
    } catch (x) {}
  }
  if (r.went)
    return;                         // the next page's snapshot answers it
  if (wanted && wanted.id === w.id)
    wanted = null;
  await unhand();
  await fetch(WEBGATE + "/snapshot?id=" + encodeURIComponent(w.id), {
    method: "POST",
    headers: {"Content-Type": "application/json"},
    body: JSON.stringify(r),
  }).catch(() => {});
}

async function next() {
  for (;;) {
    try {
      const r = await fetch(WEBGATE + "/next", {cache: "no-store"});
      if (r.status === 200) {
        const w = await r.json();
        const [tab] = await chrome.tabs.query({active: true, lastFocusedWindow: true});
        if (w.shot) {
          // live view: a picture of what the browser shows now
          let pic = new Uint8Array(0), full = 0, why = "", at = [0, 0], seen = {};
          try {
            if (tab && w.w && w.h)
              at = await fit(tab, w.w, w.h);
            [pic, full] = await shot(w.shot, w.quality || 0.7);
            // the page's links and fields in the view, and whether a field
            // has the keyboard (content.js: none from a page it isn't in)
            if (tab)
              seen = await chrome.tabs.sendMessage(tab.id, {areas: true}).catch(() => ({})) || {};
          } catch (e) {
            why = "&why=" + encodeURIComponent(String(e).slice(0, 200));
          }
          await fetch(WEBGATE + "/shot?id=" + encodeURIComponent(w.id) + "&w=" + full + "&ox=" + at[0] +
                      "&oy=" + at[1] + why, {method: "POST", body: pic,
                                             headers: {"X-Live-Areas": JSON.stringify(seen)}});
        } else if (w.press) {
          // a press in a snapshot (EWeb's, 7 Dec 2026): clicked in the
          // tab's page, if it is still the page EWeb has; what changed
          // goes back, or the page it went to (sent by that page itself)
          await press(tab, w);
        } else if (w.fetch) {
          // a picture Cloudflare's check kept from webgate, fetched by the
          // tab's page itself (same-origin: the pass never leaves the
          // browser; content.js sends only a picture back)
          let r = {none: true};
          if (tab)
            r = await chrome.tabs.sendMessage(tab.id, {fetch: w.fetch}).catch(() => ({none: true})) || {none: true};
          await fetch(WEBGATE + "/snapshot?id=" + encodeURIComponent(w.id), {
            method: "POST",
            headers: {"Content-Type": "application/json"},
            body: JSON.stringify(r),
          }).catch(() => {});
        } else if (w.snap) {
          // the page shown now, as a snapshot (live view's "as a page")
          wanted = w;
          if (tab)
            await chrome.tabs.sendMessage(tab.id, {snapshot_now: true}).catch(() => {});
        } else {
          wanted = w;
          // EWeb's cookies for this address (webgate leaves Cloudflare's
          // out), for the page's host, before it opens
          await hand(w.url, w.cookies);
          if (w.form) {
            w.sent = false;
            await submit(tab, w).catch(() => {});
          } else if (tab)
            await chrome.tabs.update(tab.id, {url: w.url});
          else
            await chrome.tabs.create({url: w.url});
        }
      }
    } catch (e) {
      await new Promise(ok => setTimeout(ok, 2000));    // webgate not there yet
    }
  }
}

// The proxy's rules for the browser too (guideline 7.3): unless webgate
// runs with --allow-local, every request into the home network is blocked,
// pages and what they load, as far as the address shows it: the private
// and loopback ranges, single names (router/), .local and the like. A file
// or the browser's own pages never stay in the tab.
const HOME = [
  "^[a-z]+://(127\\.|10\\.|0\\.|169\\.254\\.|192\\.168\\.|172\\.(1[6-9]|2[0-9]|3[01])\\.|localhost([:/]|$)|\\[(::1|f[cd]|fe[89ab])[^\\]]*\\])",
  "^[a-z]+://[^/.:]+(:[0-9]+)?(/|$)",
  "^[a-z]+://[^/:]+\\.(local|lan|home|internal|localdomain|home\\.arpa)\\.?(:[0-9]+)?(/|$)",
];
const TYPES = ["main_frame", "sub_frame", "stylesheet", "script", "image", "font", "object", "xmlhttprequest",
               "ping", "media", "websocket", "webtransport", "other"];

async function guard() {
  let local = false;
  try {
    local = (await (await fetch(WEBGATE + "/config", {cache: "no-store"})).json()).allow_local;
  } catch (e) {
    setTimeout(guard, 2000);        // webgate not there yet: blocked meanwhile
  }
  const old = (await chrome.declarativeNetRequest.getDynamicRules()).map(r => r.id);
  const rules = local ? [] : HOME.map((re, i) => ({
    id: i + 1, priority: 1, action: {type: "block"},
    condition: {regexFilter: re, resourceTypes: TYPES},
  }));
  // webgate itself, on this Pi, is the one address of home this extension
  // may reach; a page never may (it could take the Atari's next page from
  // /next, or hand in a snapshot of its own), with --allow-local too.
  // webgate refuses them as well (Sec-Fetch-Site, Origin)
  if (!local)
    rules.push({id: 100, priority: 2, action: {type: "allow"},
                condition: {urlFilter: "|" + WEBGATE + "/", initiatorDomains: [chrome.runtime.id],
                            resourceTypes: TYPES}});
  rules.push({id: 101, priority: 3, action: {type: "block"},
              condition: {urlFilter: "|" + WEBGATE + "/", excludedInitiatorDomains: [chrome.runtime.id],
                          resourceTypes: TYPES}});
  await chrome.declarativeNetRequest.updateDynamicRules({removeRuleIds: old, addRules: rules});
}

chrome.tabs.onUpdated.addListener((id, change) => {
  if (change.url && !/^(https?:|about:blank|data:)/.test(change.url))
    chrome.tabs.update(id, {url: "about:blank"});
});

chrome.runtime.onMessage.addListener((msg, sender) => {
  // a form's answer is the page after it, not the page it was sent from
  if (wanted && wanted.form && (!wanted.sent || sender.documentId === wanted.before))
    return;
  if (msg.snapshot && wanted) {
    const id = wanted.id;
    wanted = null;
    // EWeb's cookies out of the browser before the page goes back
    unhand().finally(() => fetch(WEBGATE + "/snapshot?id=" + encodeURIComponent(id), {
      method: "POST",
      headers: {"Content-Type": "application/json"},
      body: JSON.stringify({url: msg.url, title: msg.title, html: msg.html, challenge: !!msg.challenge,
                            press: msg.press || ""}),
    }).catch(() => {}));
  }
});

// Chromium stops an extension's background (a service worker) after 30 s
// in which no event came and no extension call was made, and a fetch
// waiting on /next is neither: so the browser stopped answering webgate a
// minute after its last page (the live view, 30 Oct 2026). A cheap
// call every 20 s keeps it going; if it is stopped all the same, the alarm
// starts it again within a minute, and this script with it.
setInterval(() => chrome.runtime.getPlatformInfo(() => {}), 20000);
chrome.alarms.create("wake", {periodInMinutes: 1});
chrome.alarms.onAlarm.addListener(() => {
  // a page that never sent its snapshot (webgate waits 60 s at most)
  if (handed.length && (!wanted || Date.now() - handedAt > 120000))
    unhand();
});

guard().then(next, next);
