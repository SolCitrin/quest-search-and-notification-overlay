// Quest Search and Notification Overlay: the box layer (0.16.0). One stack for both kinds of box:
// - a quest box (QSO 0.11.0): kind, heading, quest, objective line, place;
// - a game line (merged from HUD Notification Replacer 0.2.0): the game's white top-left text, Flash HTML.
// The plugin holds boxes while a menu, a conversation, a fade, a loading screen or the J overlay is up, and sends them
// in order afterwards; this page shows them. Kept in its own file so a notifications-only build can ship it alone.
//
// From the plugin: window.qsoToast(json), window.qsoToastPause('1' | '0').
// From overlay.js (if present): window.qsoBoxesPanel(true | false) while the J overlay is open / closed.
// To the plugin:   window.qsoCommand('toasts:idle:<newest id>') once nothing is on screen or waiting; 'log:<text>' on errors.
// 1.7.0-test10: a notice from another mod also has "ext" (its number): 'toasts:gone:<ext>' when its box leaves.
// qsoToast json, quest box: {"id":3,"pos":1,"secs":8,"scale":100,"max":5,"kind":"arrive|leave|near|updated",
//   "head":"Here in Whiterun","quest":"Hunt and Gather","line":"Bring venison to Anoriath","where":"...","more":0,"key":"J"}
// qsoToast json, game line: {"id":4,"pos":1,"secs":6,"scale":100,"max":5,"box":"game","fold":false,"text":"<raw line>"}
// 1.3.0: quest boxes may also be "kind":"bounty" / "bounty-clear" (the bounty boxes: head, amount as "quest", "line").
// 1.2.0: every box also has "theme": the colour preset id (iTheme), applied before the box is drawn (window.qsoTheme).
// 0.17.0: every box also has "min": the player's "Min time on screen" in seconds (1-30, iMinBoxSeconds).
// 1.5.0: every box also has "merge" (bMergeSame): 1 = a box with exactly the same text as one on screen or waiting is
//   not shown again; that box counts it, "(x3)", and its time on screen starts over. Exact text only: another gold
//   amount or another item is another box. The "+N more" box never merges.
// 1.5.0 R2: a bounty-change box also has "mkey" ("bounty:<hold>"), "add" (the gold this change added, negative when
//   it went down) and "rest" (the line without the amount). With "merge" on, a new change in a hold whose bounty box is
//   on screen (or waiting) updates that box: the new total, the gold added by all of them ("+40") and a count "(x2)";
//   its time on screen starts over. The plugin already makes one change of crimes 2 s apart or closer.
// 1.5.0 R2: a game line that could still merge (merge on, nothing waiting) stays MERGE_HOLD_MS longer once its own time
//   is up: the game drops a repeat of the same line for about 5-6 s before the plugin sees it, so the repeat came after
//   the box had gone and lines almost never merged (TESTING-1.5.0 F2).
// 1.5.0 R3: every box also has "long" (bLongNoteTime): 1 = long boxes get EXTRA_MS_PER_WORD per word past LONG_WORDS
//   (on their time and their minimum) and a game line the MERGE_HOLD_MS merge hold; 0 = every box stays exactly its
//   timer. A box without "long" (older plugin) counts as 1. The "(xN)" count sits on the heading line, right after the
//   heading text; a game line (no heading) has it at the right end of its first line.
// 1.5.0: the box size no longer follows the page's root size (the J overlay's iTextScale changes that): the layer's
//   font size is the screen-based base size (window.qsoBasePx) times iBoxScale.
// 0.17.0: ids are consecutive (the plugin numbers every box it sends). Boxes are shown in id order even if the calls
//   arrive out of order (TESTING-0.16.1 A3: a 51-call burst showed "1, 6, 8, 10, +30 more ..." first, the plugin's log
//   had them in order); a missing id is waited for GAP_MS, then skipped with a log line.
// 0.17.0: the stack reads oldest to newest from top to bottom in every position, like the game's own lines: at the top
//   and middle spots new boxes join at the bottom of the stack, at the bottom spots the newest sits at the spot.
//
// Never drops a box: at the box limit new ones WAIT and the oldest on screen is hurried out, so a backlog (say 30 lines
// after a load door) plays through faster than one box per 6 s, but still readably (0.16.1):
// - a hurried box stays at least MIN_MS on screen;
// - while boxes wait, at most one leaves every PACE_MS, oldest first, and the next one comes in at once in its place.
// 0.16.0 hurried with 1.5 s and no pace: once the oldest had been up 1.5 s, every box behind it had been up as long, so
// the whole stack left in the same millisecond and the next 10 replaced it (a full-screen swap every 1.5 s; user test
// B13 "too fast to see", and B14's "+N more" box arrived after only five swaps).
(function () {
  'use strict';

  var MIN_MS = 3000;     // least time a hurried box stays visible (default; the plugin sends the player's "min")
  var LONG_WORDS = 8;    // 0.17.0: a box with more words than this gets EXTRA_MS_PER_WORD for each extra word,
  var EXTRA_MS_PER_WORD = 300;  // both on its own clock and as its minimum (about 200 words a minute)
  var MIN_CAP_MS = 30000;       // the minimum never goes above 30 s (user: "No longer than 30 seconds")
  var GAP_MS = 250;      // 0.17.0: how long to wait for a box id that has not arrived yet
  var PACE_MS = 1000;    // while others wait, at most one box leaves per this many ms
  var WAIT_CAP = 50;     // more waiting than this: the oldest waiting ones fold into one "+N more" box
  var MERGE_HOLD_MS = 3000;  // 1.5.0 R2: a game line's extra time for a repeat to merge (only while nothing waits)

  var layer = document.getElementById('toasts');
  var boxes = [];        // on screen, oldest first: {el, total, remaining, started, timer, hurried}
  var waiting = [];      // arrived while full or paused, oldest first
  var folded = 0;        // waiting boxes folded away by WAIT_CAP (the plugin's log has every line)
  var pluginPaused = false;  // from the plugin: a menu / fade / loading screen / the overlay
  var panelOpen = false;     // from overlay.js: the J overlay is on screen
  var lastId = 0;
  var idleSentFor = -1;
  var leaving = 0;
  var max = 5;
  var lastLayout = { pos: 1, scale: 100 };
  var lastLeave = 0;     // Date.now() when the last box started to leave
  var pausedTotal = 0;   // ms the layer has been paused, in total (for visibleMs)
  var pauseStart = 0;    // Date.now() when the current pause began, 0 = not paused
  var nextId = 1;        // 0.17.0: the id expected next from the plugin
  var early = {};        // id -> box that arrived before an earlier id
  var gapTimer = 0;

  function paused() { return pluginPaused || panelOpen; }

  // 1.5.0: the overlay's 100% size, from the screen: about 18 px at 1080p, 24 px at 1440p, at most 30 px (the CSS used
  // clamp(15px, 0.94vw, 30px) on the root; the root now carries the J overlay's text size, so the boxes compute it).
  function basePx() { return Math.max(15, Math.min(30, (window.innerWidth || 1920) * 0.0094)); }
  window.qsoBasePx = basePx;

  // 1.5.0 bMergeSame: what makes two boxes "the same": every text they show.
  function sameKey(d) {
    if (d.box === 'game') return d.fold ? '' : 'g\u0001' + String(d.text == null ? '' : d.text);
    return 'q\u0001' + [d.kind, d.head, d.quest, d.line, d.where, d.more, d.key].map(function (v) { return v == null ? '' : String(v); }).join('\u0001');
  }

  function countLabel(n) { return '(x' + n + ')'; }

  // 1.5.0 R2: bounty count-up. "1,040" like the plugin's gold numbers; the minus is U+2212 as in the plugin's line.
  function goldText(n) { return String(Math.abs(Math.round(n))).replace(/\B(?=(\d{3})+(?!\d))/g, ','); }
  function countUp(into, d) {
    into.add = (Number(into.add) || 0) + (Number(d.add) || 0);
    into.head = d.head;
    into.quest = d.quest;
    into.rest = d.rest;
    var sign = (into.add < 0 ? '−' : '+') + goldText(into.add);
    into.line = [sign, d.rest].filter(function (s) { return s; }).join(' · ');
  }

  function paintCount(el, n) {
    var c = el.querySelector('.b-count');
    if (!c) {
      var kind = el.querySelector('.b-kind');
      var text = el.querySelector('.b-text');
      if (kind) {  // 1.5.0 R3: on the heading line, after the heading ("BOUNTY · THE RIFT (x3)"), not beside the amount
        c = textEl('span', 'b-count', '');
        kind.appendChild(c);
      } else if (text) {  // a game line: the right end of its first line
        c = textEl('span', 'b-count b-count-end', '');
        text.insertBefore(c, text.firstChild);
      } else {
        c = textEl('span', 'b-count', '');
        el.appendChild(c);
      }
    }
    c.textContent = countLabel(n);  // no pulse: nothing animates once a box has arrived (CPU rendering, see boxes.css)
  }

  function send(command) {
    if (typeof window.qsoCommand === 'function') window.qsoCommand(command);
  }


  window.addEventListener('error', function (e) {
    send('log:JS error ' + (e && e.message ? e.message : '?') + ' at ' + (e && e.filename ? e.filename : '?') + ':' +
      (e && e.lineno ? e.lineno : '?'));
  });

  function textEl(tagName, cls, text) {
    var el = document.createElement(tagName);
    if (cls) el.className = cls;
    el.textContent = text;
    return el;
  }

  // ---- a game line's text: Flash HTML ----
  // Kept: <font color="#rrggbb">, <b>, <i>, <u>, <br>. Every other tag is dropped (as Flash drops tags it does not know)
  // and its text kept. Built with DOM nodes and textContent only, never innerHTML, so no line can inject anything.
  var ENTITIES = { lt: '<', gt: '>', amp: '&', quot: '"', apos: "'", nbsp: ' ' };

  function decode(s) {
    return s.replace(/&(#x[0-9a-fA-F]+|#[0-9]+|[a-zA-Z]+);/g, function (all, e) {
      if (e.charAt(0) === '#') {
        var n = e.charAt(1) === 'x' || e.charAt(1) === 'X' ? parseInt(e.slice(2), 16) : parseInt(e.slice(1), 10);
        return n > 0 && n < 0x110000 ? String.fromCodePoint(n) : all;
      }
      var v = ENTITIES[e.toLowerCase()];
      return v === undefined ? all : v;
    });
  }

  function colourOf(attrs) {
    var m = /color\s*=\s*["']?\s*(#[0-9a-fA-F]{6}|#[0-9a-fA-F]{3})(?![0-9a-fA-F])/i.exec(attrs || '');
    return m ? m[1] : '';
  }

  function renderLine(target, raw) {
    var stack = [{ name: '', el: target }];
    var re = /<(\/?)([a-zA-Z][a-zA-Z0-9]*)([^<>]*)>/g;
    var at = 0;
    var m;
    function top() { return stack[stack.length - 1].el; }
    function text(s) { if (s) top().appendChild(document.createTextNode(decode(s))); }
    while ((m = re.exec(raw)) !== null) {
      text(raw.slice(at, m.index));
      at = re.lastIndex;
      var closing = m[1] === '/';
      var name = m[2].toLowerCase();
      if (name === 'br' && !closing) { top().appendChild(document.createElement('br')); continue; }
      if (name !== 'font' && name !== 'b' && name !== 'i' && name !== 'u') continue;  // dropped, text kept
      if (closing) {
        for (var k = stack.length - 1; k > 0; k--) {
          if (stack[k].name === name) { stack.length = k; break; }
        }
        continue;
      }
      var span = document.createElement('span');
      if (name === 'font') {
        var c = colourOf(m[3]);
        if (c) span.style.color = c;
      } else {
        span.className = 't-' + name;
      }
      top().appendChild(span);
      stack.push({ name: name, el: span });
    }
    text(raw.slice(at));
  }

  // ---- the two kinds of box ----
  function questBoxEl(d) {
    var el = textEl('div', 'box pre kind-' + String(d.kind || 'near'), '');
    var head = textEl('div', 'b-head', '');
    head.appendChild(textEl('span', 'b-kind', String(d.head || '')));
    if (d.key) head.appendChild(textEl('span', 'b-key', String(d.key)));
    el.appendChild(head);
    el.appendChild(textEl('div', 'b-quest', String(d.quest || '')));
    if (d.line) {
      var line = textEl('div', 'b-line', String(d.line));
      if (d.more > 0) line.appendChild(textEl('span', 'b-more', '+' + d.more + ' more'));
      el.appendChild(line);
    }
    if (d.where) el.appendChild(textEl('div', 'b-where', String(d.where)));
    return el;
  }

  function lineBoxEl(d) {
    var el = textEl('div', 'box pre game' + (d.fold ? ' more' : ''), '');
    var t = textEl('div', 'b-text', '');
    renderLine(t, String(d.text == null ? '' : d.text));
    el.appendChild(t);
    return el;
  }

  // ---- clocks ----
  // A backlog is waiting: then only the oldest box's clock runs (the others keep their place until it is their turn),
  // so boxes leave one at a time instead of together when their own clocks run out.
  function backlog() { return waiting.length > 0 || folded > 0; }

  // Time a box has really been visible (wall clock, minus time paused).
  function visibleMs(b) {
    var pausedNow = pausedTotal + (pauseStart ? Date.now() - pauseStart : 0);
    return Date.now() - b.addedAt - (pausedNow - b.pausedAtAdd);
  }

  function startClock(b) {
    if (b.timer || paused()) return;
    if (backlog() && b !== boxes[0]) return;
    b.started = Date.now();
    b.timer = setTimeout(function () { timeUp(b); }, Math.max(0, b.remaining));
  }

  // 1.5.0 R2: its time is up. A game line that could still merge gets MERGE_HOLD_MS more, once, when nothing waits.
  function timeUp(b) {
    b.timer = 0;
    if (b.game && b.key && b.longOn && !b.held && !b.hurried && !backlog()) {
      b.held = true;
      b.remaining = MERGE_HOLD_MS;
      startClock(b);
      return;
    }
    dismiss(b);
  }

  function stopClock(b) {
    if (!b.timer) return;
    clearTimeout(b.timer);
    b.timer = 0;
    b.remaining -= Date.now() - b.started;
  }

  // Others are waiting: let this box go once it has been seen for MIN_MS, and not sooner than PACE_MS after the box
  // before it left. Called for the oldest box only; the next one is hurried when this one has gone.
  function hurry(b) {
    if (!b || b.hurried) return;
    b.hurried = true;
    stopClock(b);
    b.remaining = Math.min(b.remaining, Math.max(0, b.minMs - visibleMs(b), lastLeave + PACE_MS - Date.now()));
    startClock(b);  // it is the oldest: its clock runs (unless paused)
  }

  function dismiss(b) {
    var at = boxes.indexOf(b);
    if (at === -1) return;
    boxes.splice(at, 1);
    if (b.timer) { clearTimeout(b.timer); b.timer = 0; }
    if (b.data.ext) send('toasts:gone:' + b.data.ext);  // 1.7.0-test10: another mod's notice: the same one may show again
    b.el.classList.add('out');
    lastLeave = Date.now();
    leaving += 1;
    setTimeout(function () {
      if (b.el.parentNode) b.el.parentNode.removeChild(b.el);
      leaving -= 1;
      checkIdle();
    }, 420);
    pump();
  }

  // 1.9.0 (user: "Whatever is the topmost notification at any time, a little card pops up out of it. All it has in it is the
  // buttons you press to make the notification go away sooner."): the plugin says what those are ("Shift + J", "LB + A"), or
  // "" = nothing closes a box now: no card. One card for the whole stack: the topmost box is always the oldest one.
  var closeKey = '';
  var card = null;
  function paintCard() {
    var on = !!closeKey && boxes.length > 0;
    if (!on) { if (card) card.classList.remove('on'); return; }
    if (!card) {
      card = textEl('div', 'k-card', '');
      card.appendChild(textEl('span', '', closeKey));
      layer.appendChild(card);
      void card.offsetHeight;  // laid out behind the box first, so it comes up
    }
    card.firstChild.textContent = closeKey;
    card.classList.add('on');
  }
  window.qsoCloseKey = function (text) {
    closeKey = String(text || '');
    paintCard();
  };

  function checkIdle() {
    if (boxes.length || waiting.length || folded || leaving || gapTimer) return;
    if (idleSentFor === lastId || lastId === 0) return;  // nothing ever shown: nothing to report
    idleSentFor = lastId;
    send('toasts:idle:' + lastId);
  }

  function layerClass() {
    var pos = Math.max(0, Math.min(5, Number(lastLayout.pos) || 0));
    return 'toasts pos-' + pos + (paused() ? ' paused' : '');
  }

  function wordsOf(el) {
    var t = (el.textContent || '').trim();
    return t ? t.split(/\s+/).length : 0;
  }

  function addBox(d) {
    layer.className = layerClass();
    layer.style.fontSize = (basePx() * Math.max(50, Math.min(200, Number(lastLayout.scale) || 100)) / 100).toFixed(2) + 'px';
    var game = d.box === 'game';
    var el = game ? lineBoxEl(d) : questBoxEl(d);
    var longOn = d.long === undefined || Number(d.long) !== 0;  // 1.5.0 R3 bLongNoteTime
    var extra = longOn ? Math.max(0, wordsOf(el) - LONG_WORDS) * EXTRA_MS_PER_WORD : 0;
    var total = Math.min(60000, Math.max(1, Math.min(60, Number(d.secs) || (game ? 6 : 8))) * 1000 + extra);
    var minMs = Math.min(MIN_CAP_MS, (Number(d.min) > 0 ? Math.min(30, Number(d.min)) * 1000 : MIN_MS) + extra);
    var b = { el: el, total: total, remaining: total, started: 0, timer: 0, hurried: false, addedAt: Date.now(),
      pausedAtAdd: pausedTotal, minMs: minMs, key: d.merge ? sameKey(d) : '', count: d.count || 1,
      data: d, game: game, mkey: d.merge && d.mkey ? String(d.mkey) : '', held: false, longOn: longOn };
    if (b.count > 1) paintCount(el, b.count);
    layer.appendChild(el);  // 0.17.0: oldest first in the DOM; the CSS anchors the bottom spots at the bottom
    void el.offsetHeight;  // lay it out folded first, so the unfold animates
    el.classList.remove('pre');
    boxes.push(b);
    startClock(b);
  }

  // Shows waiting boxes while there is room; while some still wait, the oldest box on screen is hurried.
  function pump() {
    if (paused()) { paintCard();  return; }
    while (boxes.length < max && (waiting.length || folded)) {
      if (waiting.length) {
        addBox(waiting.shift());
      } else {
        var n = folded;
        folded = 0;
        addBox({ box: 'game', fold: true, secs: 6,
          text: '+' + n + ' more notification' + (n === 1 ? '' : 's') + ', not shown (all in QuestSearchOverlay.log)' });
      }
    }
    if (backlog()) {
      boxes.forEach(function (b, i) { if (i > 0) stopClock(b); });
      hurry(boxes[0]);
    } else {
      boxes.forEach(startClock);  // the backlog is through: every box's own clock runs again
    }
    paintCard();
    
    checkIdle();
  }

  function applyPause() {
    var p = paused();
    if (p && !pauseStart) pauseStart = Date.now();
    if (!p && pauseStart) { pausedTotal += Date.now() - pauseStart; pauseStart = 0; }
    layer.classList.toggle('paused', p);
    boxes.forEach(p ? stopClock : startClock);
    if (!p) pump();
    checkIdle();
  }

  // 1.5.0: an identical box on screen counts one more and starts its time over; one still waiting just counts.
  function restartClock(b) {
    b.count += 1;
    paintCount(b.el, b.count);
    stopClock(b);
    b.remaining = b.total;
    b.hurried = false;
    b.held = false;
    b.addedAt = Date.now();
    b.pausedAtAdd = pausedTotal;
    if (pauseStart) b.pausedAtAdd += Date.now() - pauseStart;
    startClock(b);
  }

  function mergeInto(d) {
    if (d.mkey) {  // 1.5.0 R2: a bounty change in a hold whose box is up: count up that box
      var mk = String(d.mkey);
      for (var m = boxes.length - 1; m >= 0; m--) {
        var mb = boxes[m];
        if (mb.mkey !== mk) continue;
        countUp(mb.data, d);
        var fresh = questBoxEl(mb.data);
        while (mb.el.firstChild) mb.el.removeChild(mb.el.firstChild);
        while (fresh.firstChild) mb.el.appendChild(fresh.firstChild);
        restartClock(mb);
        return true;
      }
      for (var w = waiting.length - 1; w >= 0; w--) {
        if (!waiting[w].merge || String(waiting[w].mkey || '') !== mk) continue;
        countUp(waiting[w], d);
        waiting[w].count = (waiting[w].count || 1) + 1;
        return true;
      }
      return false;
    }
    var key = sameKey(d);
    if (!key) return false;
    for (var i = boxes.length - 1; i >= 0; i--) {
      var b = boxes[i];
      if (b.key !== key) continue;
      restartClock(b);
      return true;
    }
    for (var j = waiting.length - 1; j >= 0; j--) {
      if (waiting[j].merge && sameKey(waiting[j]) === key) {
        waiting[j].count = (waiting[j].count || 1) + 1;
        return true;
      }
    }
    return false;
  }

  function enqueue(d) {
    lastLayout = { pos: d.pos, scale: d.scale };  // one stack: the newest box's position and size apply to all
    max = Math.max(1, Math.min(10, Number(d.max) || 5));
    if (d.merge && mergeInto(d)) return;
    waiting.push(d);
    while (waiting.length > WAIT_CAP) {
      var at = 0;  // 1.7.0-test10: a notice is never folded away (the plugin told its sender that it will show)
      while (at < waiting.length && waiting[at].kind === 'notice') at += 1;
      if (at === waiting.length) break;
      var gone = waiting.splice(at, 1)[0];
      folded += 1;
    }
  }

  // Puts every box that is next in line into the queue, in id order.
  function drain() {
    while (early[nextId]) {
      enqueue(early[nextId]);
      delete early[nextId];
      nextId += 1;
    }
    var left = Object.keys(early).length > 0;
    if (left && !gapTimer) {
      gapTimer = setTimeout(giveUpGap, GAP_MS);
    } else if (!left && gapTimer) {
      clearTimeout(gapTimer);
      gapTimer = 0;
    }
    pump();
  }

  function giveUpGap() {
    gapTimer = 0;
    var ids = Object.keys(early).map(Number).sort(function (a, b) { return a - b; });
    if (!ids.length) return;
    send('log:boxes ' + nextId + (ids[0] - 1 > nextId ? '-' + (ids[0] - 1) : '') + ' never reached the page; going on with ' + ids[0]);
    nextId = ids[0];
    drain();
  }

  window.qsoToast = function (json) {
    var d;
    try { d = JSON.parse(json || '{}'); } catch (e) { send('log:bad qsoToast json'); return; }
    if (d.theme !== undefined && typeof window.qsoTheme === 'function') window.qsoTheme(d.theme);  // 1.2.0: the preset
    var id = Number(d.id) || 0;
    lastId = Math.max(lastId, id);
    if (!id || id < nextId) {  // no id, or one we already gave up waiting for: show it now rather than never
      enqueue(d);
      pump();
      return;
    }
    early[id] = d;
    drain();
  };

  // 0.17.0: the Notifications tab (overlay.js) shows game lines with the same renderer.
  window.qsoRenderLine = renderLine;

  // 1.7.0 Shift+J (or the controller's dismiss button): the oldest box on screen leaves now, one per press. Nothing
  // happens while the boxes are paused (the J overlay or a menu holds them) or when no box is on screen.
  window.qsoBoxDismiss = function () {
    if (paused() || !boxes.length) return;
    var b = boxes[0];
    b.dismissed = true;
    dismiss(b);
  };

  // 1.9.0: the plugin after this page was loaded again (Magelight UI may drop a hidden page when memory is short): its
  // newest box id. A new page counts ids from 1, so nothing is missing before the first box it has. Nothing here at all =
  // say "idle" for that id, or the plugin would wait for it for good.
  window.qsoToastSync = function (id) {
    if (gapTimer) { clearTimeout(gapTimer); giveUpGap(); }
    lastId = Math.max(lastId, Number(id) || 0);
    nextId = Math.max(nextId, lastId + 1);
    checkIdle();
  };

  window.qsoToastPause = function (flag) {
    pluginPaused = String(flag) === '1' || flag === true;
    applyPause();
  };

  window.qsoBoxesPanel = function (open) {
    panelOpen = !!open;
    applyPause();
  };
})();

// ===================== 1.2.0: colour presets (DESIGN-PRESETS.md) =====================
// One copy for both pages (the J overlay and the notifications-only page load this file). A preset is two colours,
// primary (bg: the panel) and secondary (acc: frame, ring, headings, selection, tags), plus optional ink / muted / warn,
// a separate line colour (Solitude) and tint strengths (k). derive() turns it into every CSS token; qsoTheme(id) puts
// the tokens on :root and on every .toasts element (an inline style beats boxes.css's own values).
// id = the saved iTheme value: fixed for good (never reused or renumbered); the list order is the display order.
(function () {
  'use strict';

  var GROUPS = ['Classic', 'Factions', 'Ruins and realms', 'Peoples', 'Holds', 'Other worlds', 'Accessibility'];
  var PRESETS = [
    { id: 0, g: 0, name: 'Thalmor', bg: '#0c0a08', acc: '#c9a961', ink: '#e8e0cc', muted: '#a39a86', warn: '#d08a6a' },
    { id: 6, g: 0, name: 'Vanilla', bg: '#060606', acc: '#d9d9d9', ink: '#f4f4f4', muted: '#9c9c9c' },

    { id: 1, g: 1, name: 'Stormcloak', bg: '#101a2c', acc: '#d9a877' },
    { id: 2, g: 1, name: 'Empire', bg: '#2a0d0f', acc: '#f1ebe3' },
    { id: 7, g: 1, name: 'Dark Brotherhood', bg: '#0a0606', acc: '#ff4d55' },
    { id: 8, g: 1, name: 'Thieves Guild', bg: '#1b140e', acc: '#93ab7c' },
    { id: 9, g: 1, name: 'College of Winterhold', bg: '#0f1229', acc: '#bdb6e2' },
    { id: 10, g: 1, name: 'Companions', bg: '#1d1e20', acc: '#d3a27a' },
    { id: 11, g: 1, name: 'Dawnguard', bg: '#20170f', acc: '#c3c7cd' },
    { id: 12, g: 1, name: 'Volkihar', bg: '#0d070c', acc: '#ff4a78' },
    { id: 13, g: 1, name: 'Greybeards', bg: '#26272a', acc: '#ecebe6' },
    { id: 14, g: 1, name: 'Blades', bg: '#1e1e20', acc: '#e3956d' },

    { id: 15, g: 2, name: 'Dwemer', bg: '#423412', acc: '#8fd8c8' },
    { id: 16, g: 2, name: 'Daedric', bg: '#0a0605', acc: '#ec6431' },
    { id: 17, g: 2, name: 'Nordic ruins', bg: '#1b2026', acc: '#a2d4ea' },

    { id: 18, g: 3, name: 'Dragonborn', bg: '#1b1815', acc: '#f28c30' },
    { id: 19, g: 3, name: 'Dunmer', bg: '#1c1a1a', acc: '#ff7b69' },
    { id: 20, g: 3, name: 'Argonian', bg: '#0f1b13', acc: '#52c2b1' },
    { id: 21, g: 3, name: 'Khajiit', bg: '#2a2217', acc: '#f2aa35', ink: '#f1e4c8' },
    { id: 22, g: 3, name: 'Falmer', bg: '#161a1e', acc: '#abd1e8' },

    { id: 23, g: 4, name: 'Whiterun', bg: '#1d1e16', acc: '#d6b44a', ink: '#e7e5d2' },
    { id: 24, g: 4, name: 'Windhelm', bg: '#132a36', acc: '#efe5d2' },
    { id: 25, g: 4, name: 'Solitude', bg: '#3a0b14', acc: '#c4bcb9', line: '#c22f3d', k: { line: 0.85, faint: 0.45, mid: 0.85, strong: 0.95 } },
    { id: 26, g: 4, name: 'Markarth', bg: '#121a0c', acc: '#cfa93d' },

    { id: 3, g: 5, name: 'Wasteland terminal', bg: '#030a04', acc: '#45ff7d', ink: '#b4f5c4' },
    { id: 4, g: 5, name: 'Mojave', bg: '#0a0703', acc: '#ff9d2e', ink: '#ffdcae' },
    { id: 5, g: 5, name: 'Frontier colony', bg: '#182029', acc: '#bcb07e' },

    { id: 27, g: 6, name: 'High contrast', bg: '#000000', acc: '#ffd60a', ink: '#ffffff', muted: '#d8d8d8', warn: '#ff9f7a',
      k: { alpha: 1, soft: 0.24, line: 0.7, faint: 0.4, mid: 0.8, strong: 0.85, field: 0.1, fieldHi: 0.16, hover: 0.12 } },
    { id: 28, g: 6, name: 'Colour-blind safe', bg: '#0d1117', acc: '#56b4e9', ink: '#f2f2f2', warn: '#e69f00' }
  ];
  var BY_ID = {};
  PRESETS.forEach(function (p) { BY_ID[p.id] = p; });

  // ---- colour maths ----
  function rgb(h) { var n = parseInt(h.slice(1), 16); return [n >> 16 & 255, n >> 8 & 255, n & 255]; }
  function pad2(v) { var t = Math.round(Math.max(0, Math.min(255, v))).toString(16); return t.length < 2 ? '0' + t : t; }
  function hex(c) { return '#' + c.map(pad2).join(''); }
  function mix(a, b, t) { var x = rgb(a), y = rgb(b); return hex([0, 1, 2].map(function (i) { return x[i] + (y[i] - x[i]) * t; })); }
  function over(top, alpha, under) { return mix(under, top, alpha); }  // top at alpha over under
  function rgba(h, a) { var c = rgb(h); return 'rgba(' + c[0] + ', ' + c[1] + ', ' + c[2] + ', ' + a + ')'; }
  function lum(h) {
    var c = rgb(h).map(function (v) { v /= 255; return v <= 0.03928 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4); });
    return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
  }
  function contrast(a, b) { var x = lum(a), y = lum(b); return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05); }
  function hue(h) {
    var c = rgb(h).map(function (v) { return v / 255; });
    var mx = Math.max.apply(0, c), mn = Math.min.apply(0, c), d = mx - mn;
    if (!d) return -1;
    var hh = mx === c[0] ? ((c[1] - c[2]) / d) % 6 : mx === c[1] ? (c[2] - c[0]) / d + 2 : (c[0] - c[1]) / d + 4;
    return (hh * 60 + 360) % 360;
  }
  function sat(h) { var c = rgb(h); var mx = Math.max.apply(0, c), mn = Math.min.apply(0, c); return mx ? (mx - mn) / mx : 0; }
  function hueGap(a, b) { var d = Math.abs(hue(a) - hue(b)); return Math.min(d, 360 - d); }

  var K = { alpha: 0.94, soft: 0.14, line: 0.35, faint: 0.15, mid: 0.5, strong: 0.55, field: 0.05, fieldHi: 0.07, hover: 0.05 };
  var WARNS = ['#d08a6a', '#e8c35e', '#8fb8ff'];  // terracotta, straw, sky: the first far enough in hue from the accent

  // The lower contrast of fg over the panel with pure black and with pure white behind it (the worst backdrops).
  function worst(fg, fgAlpha, panelBg, alpha, softOver) {
    var lo = 99;
    ['#000000', '#ffffff'].forEach(function (behind) {
      var p = over(panelBg, alpha, behind);
      if (softOver) p = over(softOver.c, softOver.a, p);
      var f = fgAlpha < 1 ? over(fg, fgAlpha, p) : fg;
      lo = Math.min(lo, contrast(f, p));
    });
    return lo;
  }

  // A preset -> every token. Guards lift a colour toward white in small steps until it passes the readability checks
  // (none fires on the shipped presets; they are there in case a preset is ever added carelessly).
  function derive(p) {
    var k = {};
    Object.keys(K).forEach(function (n) { k[n] = p.k && p.k[n] !== undefined ? p.k[n] : K[n]; });
    var acc = p.acc, a = k.alpha, bg = p.bg, n = 0, fixes = [];
    while (worst(acc, 1, bg, a, { c: acc, a: k.soft }) < 4.5 && n++ < 40) acc = mix(acc, '#ffffff', 0.04);
    if (acc !== p.acc) fixes.push('accent');
    var ink = p.ink || mix('#f0f0f0', acc, 0.15);
    n = 0;
    while (worst(ink, 1, bg, a, { c: acc, a: k.soft }) < 7 && n++ < 40) ink = mix(ink, '#ffffff', 0.1);
    if (p.ink && ink !== p.ink) fixes.push('ink');
    var mt = 0.33, muted = p.muted || mix(ink, bg, mt);
    n = 0;
    while (worst(muted, 1, bg, a, { c: acc, a: k.soft }) < 4.5 && n++ < 30) muted = p.muted ? mix(muted, '#ffffff', 0.05) : mix(ink, bg, (mt -= 0.02));
    if (p.muted && muted !== p.muted) fixes.push('muted');
    var warn = p.warn;
    if (!warn) {
      warn = WARNS[2];
      for (var i = 0; i < WARNS.length; i++) {
        if (sat(acc) < 0.25 || hueGap(WARNS[i], acc) >= 22) { warn = WARNS[i]; break; }
      }
    }
    n = 0;
    while (worst(warn, 1, bg, a) < 4.5 && n++ < 30) warn = mix(warn, '#ffffff', 0.05);
    var lc = p.line || acc;  // borders and frames
    var t = {
      '--ink': ink, '--muted': muted, '--gold': acc, '--warn': warn,
      '--panel': rgba(bg, a), '--panel-solid': rgba(bg, Math.max(a, 0.98)),
      '--gold-soft': rgba(acc, k.soft), '--line': rgba(lc, k.line), '--line-faint': rgba(lc, k.faint),
      '--line-mid': rgba(lc, k.mid), '--line-strong': rgba(lc, k.strong),
      '--glow-lo': rgba(acc, 0.25), '--glow-hi': rgba(acc, 0.75), '--glow-tab': rgba(acc, 0.45), '--glow-tab-in': rgba(acc, 0.18),
      '--on-gold': p.id === 0 ? '#12100c' : mix(bg, '#000000', 0.25),
      '--field': rgba('#ffffff', k.field), '--field-hi': rgba('#ffffff', k.fieldHi), '--hover': rgba('#ffffff', k.hover)
    };
    var r = {
      ink: worst(ink, 1, bg, a), inkSel: worst(ink, 1, bg, a, { c: acc, a: k.soft }),
      muted: worst(muted, 1, bg, a), mutedSel: worst(muted, 1, bg, a, { c: acc, a: k.soft }),
      hint: worst(muted, 0.75, bg, a), acc: worst(acc, 1, bg, a), accSel: worst(acc, 1, bg, a, { c: acc, a: k.soft }),
      warn: worst(warn, 1, bg, a), onGold: contrast(t['--on-gold'], acc)
    };
    return { tokens: t, report: r, fixes: fixes, p: p };
  }

  var current = -1;
  // Apply preset id (an unknown id = Thalmor). The same id again does nothing (no repaint for every box).
  function apply(id) {
    var p = BY_ID[Number(id)] || BY_ID[0];
    if (p.id === current) return p.id;
    current = p.id;
    var d = derive(p);
    var targets = [document.documentElement].concat(Array.prototype.slice.call(document.querySelectorAll('.toasts')));
    targets.forEach(function (el) { Object.keys(d.tokens).forEach(function (name) { el.style.setProperty(name, d.tokens[name]); }); });
    return p.id;
  }

  window.qsoTheme = function (id) { return apply(id); };
  window.qsoThemes = {
    GROUPS: GROUPS, PRESETS: PRESETS, BY_ID: BY_ID, derive: derive,
    current: function () { return current < 0 ? 0 : current; },
    order: function () { return PRESETS.map(function (p) { return p.id; }); }
  };
})();
