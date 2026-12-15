(function () {
  'use strict';
  var panel = document.getElementById('panel');
  var search = document.getElementById('search');
  var build = document.getElementById('build');
  var list = document.getElementById('list');
  var empty = document.getElementById('empty');
  var status = document.getElementById('status');
  var scroll = document.getElementById('scroll');
  var footer = document.getElementById('keys');
  var toast = document.getElementById('toast');
  var detail = document.getElementById('detail');
  var sortButton = document.getElementById('sort');
  var untrackButton = document.getElementById('untrackall');
  var nearbyButton = document.getElementById('nearby');
  var readyButton = document.getElementById('ready');
  var crashBanner = document.getElementById('crash-banner');  // 1.6.0: "A recent crash involved QSNO" (rc3: until dismissed)
  var crashText = document.getElementById('crash-text');
  var here = { area: '', hold: '', placed: false, radius: 300, areaName: '', holdName: '' };  // where the player is, from the plugin
  // 0.14.0: '' = the combined tabs (Main / Side / Misc / Completed), else one single view: 'pinned', 'nearby' or 'hidden'.
  var single = '';
  // 1.7.0-test9: the open key on a marked item in an item menu: a list of only the quests that want it. Not a tab: the
  // plugin opens it (qsoOpened json has "item":{"name":"Iron Ore","quests":["0001A2B3",...]}), and it is gone when the
  // window closes. While it is open single is 'item', and itemBefore keeps the normal view for the next opening.
  var itemView = null;      // {name, ids: {quest FormID: true}}
  var itemBefore = null;
  var nearbyWanted = false; // the player left NEARBY on when closing: open on it again while it has something to show
  var hiddenSet = {};       // quest FormID -> true; from the plugin at each open (kept per save in the co-save)
  var singleTabs = Array.prototype.slice.call(document.querySelectorAll('.tab[data-view]'));
  var toastTimer = 0;
  var chips = Array.prototype.slice.call(document.querySelectorAll('.chip[data-filter]'));

  var quests = [];       // prepared rows
  var listProblem = '';
  var journalCode = 'KeyJ';
  var filters = { main: true, side: true, misc: true, done: false };
  var options = { showCompleted: false, rememberSearch: false, maxObjectives: 3 };
  var visible = [];      // rows currently on screen, in order
  var selKey = '';       // keyboard selection (quest key), '' = none
  // 1.7.0 (MENU-STYLE-GUIDE 1.11): the ring may also stop on a group heading; selGroup = that heading's group key
  // ('' = none; then selKey says which quest row). navItems = the ring's stops in screen order: {h: group} for a
  // heading, {i: index in visible[]} for a quest row. Headings are stops only while not searching (groups stay open).
  var selGroup = '';
  var navItems = [];
  var PAGE = 5;
  var openedBefore = false;
  var hoverKey = '';      // quest under the mouse: previewed in the detail pane (1.1.1: ahead of the selection)
  var SORTS = [
    { key: 'tracked', label: 'Tracked first' },
    { key: 'newest', label: 'Newest' },
    { key: 'az', label: 'A\u2013Z' },
    { key: 'type', label: 'Type' }
  ];
  var sortIndex = 0;      // kept for the whole game session
  // ---- 0.13.0 group headings + pins ----
  var pinSet = {};        // quest FormID -> true; from the plugin at each open (kept per save in the co-save)
  var folded = {};        // group key -> true; kept for the whole game session, like the sort
  var openNotes = {};     // 0.15.0: quest key + '#' + book -> true; kept for the whole game session
  var groupedNow = false; // this render shows type headings (so rows drop their type badge)
  // Engine quest types (QuestReader TypeName): 0 None, 1 Main, 2 College, 3 Thieves, 4 DarkBrotherhood, 5 Companions,
  // 6 Misc, 7 Daedric, 8 Side, 9 CivilWar, 10 Dawnguard, 11 Dragonborn. CC and mod quests use these too.
  var GROUPS = [
    { key: 'pinned', label: 'Pinned' }, { key: 't1', label: 'Main' }, { key: 't9', label: 'Civil War' },
    { key: 't10', label: 'Dawnguard' }, { key: 't11', label: 'Dragonborn' }, { key: 't5', label: 'Companions' },
    { key: 't2', label: 'College of Winterhold' }, { key: 't3', label: 'Thieves Guild' },
    { key: 't4', label: 'Dark Brotherhood' }, { key: 't7', label: 'Daedric' }, { key: 't8', label: 'Side' },
    { key: 't6', label: 'Misc' }, { key: 'done', label: 'Completed' }
  ];
  var GROUP_RANK = {};
  GROUPS.forEach(function (g, i) { GROUP_RANK[g.key] = i; });

  function headingsOn() { return Number(settingsValues.bGroupHeadings) !== 0; }  // missing = on (the default)

  // Which group a quest is listed under. Headings off: only the Pinned block is separate ('' = the flat list).
  function groupOf(q) {
    if (q.done) return headingsOn() ? 'done' : '';
    if (q.pinned) return 'pinned';
    if (!headingsOn()) return '';
    var t = q.type === 0 ? 6 : q.type;
    return GROUP_RANK['t' + t] !== undefined ? 't' + t : 't8';  // an unknown type goes with Side
  }
  var seen = null;        // key -> signature at the last open; null = nothing to compare yet (first open after a load)
  var lastLoadId = -1;  // with rememberSearch, the INI defaults still apply on the first open of a session

  // DirectInput scan code (what the game's control map stores) <-> KeyboardEvent.code / old-style keyCode / the name
  // the plugin's clash check and notices use (KeyScan.cpp DX_NAMES). 1.7.0-test3: one table for the Journal key and
  // the press-to-bind rows (Open key, the close key). Unknown codes fall back to J for the Journal key.
  var KEY_TABLE = (function () {
    var t = [];  // [scan, code, keyCode, name]
    function add(scan, code, keyCode, name) { t.push([scan, code, keyCode, name]); }
    var digits = '1234567890';
    for (var i = 0; i < 10; i++) add(0x02 + i, 'Digit' + digits[i], digits.charCodeAt(i), digits[i]);
    function letters(start, s) { for (var j = 0; j < s.length; j++) add(start + j, 'Key' + s[j], s.charCodeAt(j), s[j]); }
    letters(0x10, 'QWERTYUIOP'); letters(0x1E, 'ASDFGHJKL'); letters(0x2C, 'ZXCVBNM');
    for (var f = 1; f <= 10; f++) add(0x3A + f, 'F' + f, 111 + f, 'F' + f);
    add(0x57, 'F11', 122, 'F11'); add(0x58, 'F12', 123, 'F12');
    add(0x01, 'Escape', 27, 'Esc'); add(0x0C, 'Minus', 189, '-'); add(0x0D, 'Equal', 187, '='); add(0x0E, 'Backspace', 8, 'Backspace');
    add(0x0F, 'Tab', 9, 'Tab'); add(0x1A, 'BracketLeft', 219, '['); add(0x1B, 'BracketRight', 221, ']'); add(0x1C, 'Enter', 13, 'Enter');
    add(0x27, 'Semicolon', 186, ';'); add(0x28, 'Quote', 222, "'"); add(0x29, 'Backquote', 192, '`'); add(0x2B, 'Backslash', 220, '\\');
    add(0x33, 'Comma', 188, ','); add(0x34, 'Period', 190, '.'); add(0x35, 'Slash', 191, '/'); add(0x39, 'Space', 32, 'Space');
    add(0x3A, 'CapsLock', 20, 'CapsLock'); add(0x46, 'ScrollLock', 145, 'ScrollLock'); add(0xC5, 'Pause', 19, 'Pause');
    add(0x52, 'Numpad0', 96, 'Num0'); add(0x4F, 'Numpad1', 97, 'Num1'); add(0x50, 'Numpad2', 98, 'Num2'); add(0x51, 'Numpad3', 99, 'Num3');
    add(0x4B, 'Numpad4', 100, 'Num4'); add(0x4C, 'Numpad5', 101, 'Num5'); add(0x4D, 'Numpad6', 102, 'Num6'); add(0x47, 'Numpad7', 103, 'Num7');
    add(0x48, 'Numpad8', 104, 'Num8'); add(0x49, 'Numpad9', 105, 'Num9'); add(0x37, 'NumpadMultiply', 106, 'Num*');
    add(0x4E, 'NumpadAdd', 107, 'Num+'); add(0x4A, 'NumpadSubtract', 109, 'Num-'); add(0x53, 'NumpadDecimal', 110, 'Num.');
    add(0xB5, 'NumpadDivide', 111, 'Num/'); add(0x9C, 'NumpadEnter', -1, 'NumEnter');
    add(0xC7, 'Home', 36, 'Home'); add(0xCF, 'End', 35, 'End'); add(0xC9, 'PageUp', 33, 'PgUp'); add(0xD1, 'PageDown', 34, 'PgDn');
    add(0xD2, 'Insert', 45, 'Insert'); add(0xD3, 'Delete', 46, 'Delete'); add(0xC8, 'ArrowUp', 38, 'Up'); add(0xD0, 'ArrowDown', 40, 'Down');
    add(0xCB, 'ArrowLeft', 37, 'Left'); add(0xCD, 'ArrowRight', 39, 'Right');
    add(0x2A, 'ShiftLeft', 16, 'LShift'); add(0x36, 'ShiftRight', -1, 'RShift'); add(0x1D, 'ControlLeft', 17, 'LCtrl');
    add(0x9D, 'ControlRight', -1, 'RCtrl'); add(0x38, 'AltLeft', 18, 'LAlt'); add(0xB8, 'AltRight', -1, 'RAlt');
    return t;
  })();
  var SCAN_TO_CODE = {};
  var SCAN_NAME = {};
  (function () {
    for (var i = 0; i < KEY_TABLE.length; i++) { SCAN_TO_CODE[KEY_TABLE[i][0]] = KEY_TABLE[i][1]; SCAN_NAME[KEY_TABLE[i][0]] = KEY_TABLE[i][3]; }
  })();
  function scanName(scan) { return SCAN_NAME[scan] || ('0x' + Number(scan || 0).toString(16).toUpperCase()); }
  // the scan code of a keydown (event.code first, keyCode for engines that do not fill it); 0 = not in the table
  function eventScan(event) {
    for (var i = 0; i < KEY_TABLE.length; i++) {
      if (event.code ? event.code === KEY_TABLE[i][1] : event.keyCode === KEY_TABLE[i][2]) return KEY_TABLE[i][0];
    }
    return 0;
  }

  // KeyboardEvent.code -> old-style keyCode, for engines that do not fill event.code.
  function codeToKeyCode(code) {
    for (var i = 0; i < KEY_TABLE.length; i++) if (KEY_TABLE[i][1] === code) return KEY_TABLE[i][2];
    return -1;
  }

  function isJournalKey(event) {
    if (event.code) return event.code === journalCode;
    return event.keyCode === codeToKeyCode(journalCode);
  }

  function keyLabel(code) {
    for (var i = 0; i < KEY_TABLE.length; i++) if (KEY_TABLE[i][1] === code) return KEY_TABLE[i][3];
    return code;
  }

  // Lower case, accents removed, so "dragon" finds "Dragón" and the like.
  function fold(text) {
    var s = String(text || '').toLowerCase();
    try { s = s.normalize('NFD').replace(/[\u0300-\u036f]/g, ''); } catch (e) { /* engine without normalize */ }
    return s;
  }

  function realId(id) { id = String(id || ''); return /^0*$/.test(id) ? '' : id; }

  function withinRadius(o) { return here.placed && o.dist >= 0 && o.dist <= here.radius; }

  // 2 = an open objective in the town/area the player is in, 1 = one within the nearby radius (0.10.4; was "same
  // hold"), 0 = not nearby.
  function nearness(q) {
    if (q.done || q.hidden) return 0;  // 0.14.0: a hidden quest is silent
    var best = 0;
    q.objectives.forEach(function (o) {
      if (o.state !== 1) return;
      if (here.area && o.area === here.area) best = 2;
      else if (best < 1 && withinRadius(o)) best = 1;
    });
    return best;
  }

  // Metres to the quest's closest open objective that counts as nearby (in this town, or within the radius), rounded
  // to 10; -1 = no distance known. Used by both tags (0.10.5: HERE keeps its distance too, user request).
  function nearestMetres(q) {
    var best = -1;
    q.objectives.forEach(function (o) {
      if (o.state !== 1 || !here.placed || o.dist < 0) return;
      if (!withinRadius(o) && !(here.area && o.area === here.area)) return;
      if (best < 0 || o.dist < best) best = o.dist;
    });
    return best < 0 ? -1 : Math.round(best / 10) * 10;
  }

  // 1.4.0 Ready to turn in: from the plugin (C++ Ready.cpp); never for finished, hidden or earlier runs.
  function readyOn() { return Number(settingsValues.bShowReady) !== 0; }  // missing = on (the default)
  // 1.7.0: the two search rows (Settings > Quest list > Search). The page value wins over the opening's options, so a
  // change on the Settings page counts at once.
  function rememberOn() {
    var v = Number(settingsValues.bRememberSearch);
    return isNaN(v) ? options.rememberSearch : v !== 0;
  }
  function escClearsOn() { return Number(settingsValues.bEscClears) !== 0; }  // missing = on (the default)
  function isReady(q) { return readyOn() && q.ready && !q.done && !q.hidden; }
  function readyTag() { return tag('Ready', 'tag-ready'); }

  function withMetres(label, q) { var m = nearestMetres(q); return m < 0 ? label : label + ' · ' + m + ' m'; }
  function nearTag(q) { return tag(withMetres('Near', q), 'tag-hold'); }
  function hereTag(q) { return tag(withMetres('Here', q), 'tag-here'); }

  function setHere(raw) {
    raw = raw || {};
    var radius = Number(raw.radius);
    here = { area: realId(raw.area), hold: realId(raw.hold), placed: raw.placed === true, radius: radius > 0 ? radius : 300,
      areaName: String(raw.areaName || ''), holdName: String(raw.holdName || '') };
  }

  function bucketOf(type) {
    if (type === 1) return 'main';
    if (type === 6 || type === 0) return 'misc';
    return 'side';
  }

  function prepare(raw) {
    var objectives = (raw.objectives || []).map(function (o) {
      var place = String(o.place || ''), town = String(o.town || ''), hold = String(o.hold || '');
      // Short form for the list ("Dragonsreach, Whiterun"), full form for the detail pane (+ the hold).
      var parts = [];
      [place, town, hold].forEach(function (p) { if (p && parts.indexOf(p) === -1) parts.push(p); });
      var shortWhere = parts.slice(0, parts.length > 2 ? 2 : parts.length).join(', ');
      if (parts.length === 1 && hold && parts[0] === hold) shortWhere = hold;
      return { state: o.state, index: o.index, map: !!o.map && o.state === 1, text: String(o.text || ''), folded: fold(o.text),
        loc: String(o.loc || ''), place: place, town: town, hold: hold, where: shortWhere, whereFull: parts.join(' \u00B7 '),
        area: realId(o.area), holdId: realId(o.holdId), dist: typeof o.dist === 'number' ? o.dist : -1,
        whereFolded: fold(parts.join(' ')) };
    });
    // The objective "Show on map" uses for the whole quest: the newest open one with a target (the journal's default).
    var mapObjective = null;
    for (var m = 0; m < objectives.length && !mapObjective; m++) if (objectives[m].map) mapObjective = objectives[m];
    var plugin = String(raw.plugin || '');
    var leftover = !raw.completed && !raw.failed && bucketOf(raw.type) === 'misc' &&
      (raw.objectives || []).length > 0 && !(raw.objectives || []).some(function (o) { return o.state === 1; });
    var desc = String(raw.desc || '');
    var notes = (raw.notes || []).map(function (n) {
      var name = String(n.name || 'Note');
      var text = String(n.text || '');
      return { book: String(n.book || ''), name: name, text: text, folded: fold(name + ' ' + text) };
    });
    return {
      id: raw.id,
      inst: raw.inst,
      // A quest with no name (radiant favours) goes by its newest objective, as in the vanilla journal's Misc list.
      name: String(raw.name || (objectives[0] && objectives[0].text) || '(unnamed quest)'),
      folded: fold(raw.name || (objectives[0] && objectives[0].text)),
      plugin: plugin,
      pluginShort: plugin.replace(/\.(esp|esm|esl)$/i, ''),
      pluginFolded: fold(plugin),
      desc: desc,
      descFolded: fold(desc),
      notes: notes,
      type: raw.type,
      // What "changed" means for the NEW badge: the objectives (text + state) and the journal text.
      sig: desc + '|' + (raw.objectives || []).map(function (o) { return o.state + ':' + o.text; }).join('|'),
      isNew: false,
      typeName: String(raw.typeName || ''),
      bucket: bucketOf(raw.type),
      tracked: !!raw.tracked,
      // 1.4.0: pins and hides belong to the current run; an earlier run never shows them.
      pinned: !raw.oldRun && !!pinSet[String(raw.id || '')],
      hidden: !raw.oldRun && !!hiddenSet[String(raw.id || '')],
      oldRun: !!raw.oldRun,
      ready: !!raw.ready,
      readyWhy: String(raw.readyWhy || ''),
      needs: readNeeds(raw),
      done: !!raw.completed || !!raw.failed || leftover,
      failed: !!raw.failed,
      // "Finished": a misc quest that is still running but has no objective left to do (e.g. the vanilla
      // "An enemy's gratitude" letter quests, WIKill*). The vanilla journal's Misc list shows only open objectives, so
      // these never appear there; here they go with the completed ones instead of cluttering the open list.
      leftover: leftover,
      status: raw.failed ? 'Failed' : (raw.completed ? 'Completed' : (leftover ? 'Finished' : '')),
      objectives: objectives,
      mapObjective: mapObjective,
      order: 0
    };
  }

  // 1.7.0-test11: the items the quest asks for and how many the player carries, only where the plugin is sure of both.
  function readNeeds(raw) {
    if (raw.completed || raw.failed || raw.oldRun) return [];
    return (raw.needs || []).map(function (n) {
      var need = Number(n.q) || 0;
      var have = Math.max(0, Number(n.h) || 0);
      return { name: String(n.n || ''), folded: fold(n.n || ''), count: Math.min(have, need) + '/' + need, met: have >= need,
        still: n.s && have < need ? need - have : 0 };
    });
  }

  // One line per item: "Jazbay Grapes 12/20", and "You still need 8 more" when the game's own text already says to bring it.
  function needsList(needs, words, cls) {
    var ul = textEl('ul', 'needs' + (cls ? ' ' + cls : ''), '');
    needs.forEach(function (n) {
      var li = textEl('li', n.met ? 'met' : '', '');
      var name = textEl('span', 'n-name', '');
      appendHighlighted(name, n.name, words);
      li.appendChild(name);
      li.appendChild(textEl('span', 'n-count', n.count));
      if (n.still) li.appendChild(textEl('span', 'n-still', 'You still need ' + n.still + ' more'));
      ul.appendChild(li);
    });
    return ul;
  }

  function tokens() {
    return fold(search.value).split(/\s+/).filter(function (t) { return t.length > 0; });
  }

  // Every search word must appear somewhere in the quest: name, objectives, journal text or plugin name.
  function matches(quest, words) {
    for (var i = 0; i < words.length; i++) {
      var w = words[i];
      if (quest.folded.indexOf(w) !== -1 || quest.descFolded.indexOf(w) !== -1 || quest.pluginFolded.indexOf(w) !== -1) continue;
      var found = false;
      for (var n = 0; n < quest.notes.length && !found; n++) found = quest.notes[n].folded.indexOf(w) !== -1;
      for (var m = 0; m < quest.needs.length && !found; m++) found = quest.needs[m].folded.indexOf(w) !== -1;
      for (var k = 0; k < quest.objectives.length && !found; k++) {
        found = quest.objectives[k].folded.indexOf(w) !== -1 ||
          (quest.objectives[k].state === 1 && quest.objectives[k].whereFolded.indexOf(w) !== -1);
      }
      if (!found) return false;
    }
    return true;
  }

  // Appends text to a node with every search word wrapped in <mark>. Built with text nodes only (no innerHTML),
  // so quest text can never inject markup.
  function appendHighlighted(node, text, words) {
    var folded = fold(text);
    if (folded.length !== text.length || words.length === 0) {
      // Folding changed the length (rare characters): no offsets to trust, show plain text.
      node.appendChild(document.createTextNode(text));
      return;
    }
    var marks = new Array(text.length);
    words.forEach(function (w) {
      var at = folded.indexOf(w);
      while (at !== -1) {
        for (var i = at; i < at + w.length; i++) marks[i] = true;
        at = folded.indexOf(w, at + w.length);
      }
    });
    var i = 0;
    while (i < text.length) {
      var j = i;
      while (j < text.length && !!marks[j] === !!marks[i]) j++;
      var piece = document.createTextNode(text.slice(i, j));
      if (marks[i]) {
        var mark = document.createElement('mark');
        mark.appendChild(piece);
        node.appendChild(mark);
      } else {
        node.appendChild(piece);
      }
      i = j;
    }
  }

  function objectiveHits(objective, words) {
    for (var i = 0; i < words.length; i++) if (objective.folded.indexOf(words[i]) !== -1 || objective.whereFolded.indexOf(words[i]) !== -1) return true;
    return false;
  }

  function renderRow(quest, words) {
    var li = document.createElement('li');
    li.className = 'quest' + (quest.tracked ? ' tracked' : '') + (quest.done ? ' done' : '');
    li.setAttribute('data-index', String(quests.indexOf(quest)));
    li.title = quest.done && !quest.tracked ? 'Nothing left to track in this quest' : (quest.tracked ? 'Click to stop tracking' : 'Click to track');

    var head = document.createElement('div');
    head.className = 'head';
    var star = textEl('span', 'star' + (quest.pinned ? ' on' : ''), quest.pinned ? '\u2605' : '\u2606');
    star.title = quest.pinned ? 'Unpin (P)' : 'Pin to the top (P)';
    head.appendChild(star);
    var name = document.createElement('span');
    name.className = 'name';
    appendHighlighted(name, quest.name, words);
    head.appendChild(name);
    var tags = document.createElement('span');
    tags.className = 'tags';
    if (quest.isNew) tags.appendChild(tag('New', 'tag-new'));
    if (quest.tracked) tags.appendChild(tag('Tracked', 'tag-tracked'));
    if (isReady(quest)) tags.appendChild(readyTag());
    if (quest.done) tags.appendChild(tag(quest.status, 'tag-done'));
    var near = nearness(quest);
    if (near === 2) tags.appendChild(hereTag(quest));
    else if (near === 1) tags.appendChild(nearTag(quest));
    if (!groupedNow) tags.appendChild(tag(typeLabel(quest), 'tag-type'));  // the heading says it (0.13.0)
    head.appendChild(tags);
    li.appendChild(head);
    if (quest.plugin) {
      var from = document.createElement('div');
      from.className = 'from';
      appendHighlighted(from, quest.pluginShort, words);
      li.appendChild(from);
    }

    // Current objectives first (newest first, like the journal); finished ones only when they match the search.
    var shown = quest.objectives.filter(function (o) { return o.state === 1; });
    var extra = quest.objectives.filter(function (o) { return o.state !== 1 && words.length > 0 && objectiveHits(o, words); });
    if (quest.done && shown.length === 0 && extra.length === 0) shown = quest.objectives.slice(0, 1);
    var max = options.maxObjectives;
    var hidden = Math.max(0, shown.length - max);
    shown = shown.slice(0, max).concat(extra.slice(0, max));
    if (shown.length > 0) {
      var ul = document.createElement('ul');
      ul.className = 'objectives';
      shown.forEach(function (o) {
        var item = document.createElement('li');
        if (o.state !== 1) item.className = 'finished';
        appendHighlighted(item, o.text, words);
        if (o.state === 1 && o.where) {
          var at = textEl('span', 'where', '');
          appendHighlighted(at, o.where, words);
          item.appendChild(at);
        }
        ul.appendChild(item);
      });
      if (hidden > 0) {
        var more = document.createElement('li');
        more.className = 'more';
        more.textContent = '+' + hidden + ' more objective' + (hidden === 1 ? '' : 's');
        ul.appendChild(more);
      }
      li.appendChild(ul);
    }
    if (quest.needs.length) li.appendChild(needsList(quest.needs, words, 'in-row'));
    return li;
  }

  function headingRow(key, count, isFolded) {
    var li = textEl('li', 'group' + (isFolded ? ' folded' : '') + (key === 'pinned' ? ' g-pinned' : ''), '');
    li.setAttribute('data-group', key);
    li.appendChild(textEl('span', 'g-arrow', isFolded ? '\u25B8' : '\u25BE'));
    li.appendChild(textEl('span', 'g-name', GROUPS[GROUP_RANK[key]].label));
    li.appendChild(textEl('span', 'g-count', String(count)));
    li.title = isFolded ? 'Click to show these quests' : 'Click to fold this group';
    return li;
  }

  function typeLabel(quest) {
    return quest.typeName === 'None' ? 'Misc' : quest.typeName.replace(/([a-z])([A-Z])/g, '$1 $2');
  }

  function tag(text, cls) {
    var s = document.createElement('span');
    s.className = 'tag ' + cls;
    s.textContent = text;
    return s;
  }

  // 1.5.0 R2: a long list (Completed on its own can be 1000+ quests on a long save) is drawn in parts: the first
  // ROW_CHUNK quest rows, then more as the list scrolls near its end or the selection moves past the drawn rows.
  // Every render rebuilds the rows (each keystroke in the search box), so drawing only what can be seen keeps typing
  // quick in Ultralight. visible[] still holds every quest, so counts, selection and the details pane are unchanged.
  var ROW_CHUNK = 150;
  var pendingRows = [];  // rows not drawn yet, in order: {q, words} or a heading {h, n, f}
  function drawMore(atLeast) {
    if (!pendingRows.length) return;
    var want = Math.max(ROW_CHUNK, atLeast || 0);
    var frag = document.createDocumentFragment();
    var drawn = 0;
    while (pendingRows.length && drawn < want) {
      var it = pendingRows.shift();
      if (it.q) { drawn += 1; frag.appendChild(renderRow(it.q, it.words)); }
      else frag.appendChild(headingRow(it.h, it.n, it.f));
    }
    while (pendingRows.length && !pendingRows[0].q && (pendingRows.length === 1 || !pendingRows[1].q)) {
      var h = pendingRows.shift();  // folded groups' headings right after the last drawn row (no rows of their own)
      frag.appendChild(headingRow(h.h, h.n, h.f));
    }
    list.appendChild(frag);
  }
  // Quest row `index` of visible[] is in the list (drawn).
  function ensureDrawn(index) {
    var have = list.querySelectorAll('li.quest').length;
    if (index >= have && pendingRows.length) drawMore(index - have + 1 + 20);
  }
  scroll.addEventListener('scroll', function () {
    if (pendingRows.length && scroll.scrollTop + scroll.clientHeight > scroll.scrollHeight - scroll.clientHeight) drawMore(0);
  });

  function render(resetScroll) {
    var words = tokens();
    var keepDrawn = resetScroll ? 0 : list.querySelectorAll('li.quest').length;  // a re-render keeps what was drawn
    columnsEl.classList.toggle('history-mode', single === 'history');
    panel.classList.toggle('item-view', !!itemView);             // 1.7.0-test9: no tabs, search box or buttons
    var histShown = [];
    if (single === 'history') {
      visible = [];  // no quest rows: keyboard selection, Enter, P, H and M do nothing here
      histShown = history ? history.entries.filter(function (e) { return historyMatches(e, words); }) : [];
    } else if (single === 'nearby') {
      // Nearby mode ignores the type filters: everything with work in this town first, then what is within the radius.
      visible = quests.filter(function (q) { return nearness(q) > 0 && matches(q, words); });
      visible.sort(function (a, b) {
        return (nearness(b) - nearness(a)) || (isReady(b) - isReady(a)) || (quests.indexOf(a) - quests.indexOf(b));
      });
    } else if (single === 'ready') {
      // 1.4.0: what you can hand in now; where you are first (here, then near), then tracked, then the list order.
      visible = quests.filter(function (q) { return isReady(q) && matches(q, words); });
      visible.sort(function (a, b) {
        return (nearness(b) - nearness(a)) || (b.tracked - a.tracked) || (quests.indexOf(a) - quests.indexOf(b));
      });
    } else if (single) {
      // 0.14.0 Pinned / Hidden: every quest of that kind, finished ones last (quests[] is in sort order).
      visible = quests.filter(function (q) { return inSingle(q, single) && matches(q, words); });
    } else {
      visible = quests.filter(function (q) { return inCombined(q) && matches(q, words); });
    }
    while (list.firstChild) list.removeChild(list.firstChild);
    pendingRows = [];
    navItems = [];
    var frag = document.createDocumentFragment();
    if (single === 'history') {
      groupedNow = false;
      histShown.forEach(function (e) { frag.appendChild(historyRow(e, words)); });
    } else if (single) {
      groupedNow = false;  // the single views are flat lists; pinned rows keep their star
      visible.forEach(function (q, i) { pendingRows.push({ q: q, words: words }); navItems.push({ i: i }); });
    } else {
      // 0.13.0: group order first, then the chosen sort (quests[] is already in sort order).
      var pos = {};
      quests.forEach(function (q, i) { pos[keyOf(q)] = i; });
      visible.forEach(function (q) { q.group = groupOf(q); });
      visible.sort(function (a, b) {
        var ra = a.group ? GROUP_RANK[a.group] : 0.5, rb = b.group ? GROUP_RANK[b.group] : 0.5;  // flat rows after Pinned
        return (ra - rb) || (pos[keyOf(a)] - pos[keyOf(b)]);
      });
      groupedNow = headingsOn();
      var counts = {};
      visible.forEach(function (q) { counts[q.group] = (counts[q.group] || 0) + 1; });
      var openAll = words.length > 0;  // while searching every group is open, so a hit is never hidden
      var shown = [];
      var current = null;
      visible.forEach(function (q) {
        if (q.group !== current) {
          current = q.group;
          if (current) {
            pendingRows.push({ h: current, n: counts[current], f: !openAll && !!folded[current] });
            if (!openAll) navItems.push({ h: current });  // 1.7.0: a ring stop
          }
        }
        if (current && !openAll && folded[current]) return;
        navItems.push({ i: shown.length });
        shown.push(q);
        pendingRows.push({ q: q, words: words });
      });
      visible = shown;  // keyboard selection moves over the shown rows only
    }
    list.appendChild(frag);
    drawMore(keepDrawn);
    if (resetScroll) scroll.scrollTop = 0;
    if (selKey && selIndex() === -1) {  // the selected quest is gone from this view: one that is on screen takes over (test7)
      var on = resetScroll ? 0 : Math.max(0, rowOnScreen(list.querySelectorAll('li.quest'), 1));
      selKey = visible.length ? keyOf(visible[on]) : '';
    }
    if (selGroup && navPos() < 0) selGroup = '';  // its heading is gone (searching, another tab)
    paintSelection();
    renderDetail(words);
    untrackButton.disabled = !quests.some(function (q) { return q.tracked; });
    if (untrackButton.disabled) untrackAskEnd();

    var total = quests.filter(function (q) { return !q.hidden && (filters.done || !q.done); }).length;
    var tracked = quests.filter(function (q) { return q.tracked; }).length;
    var fresh = quests.filter(function (q) { return q.isNew && !q.hidden; }).length;
    var nHere = quests.filter(function (q) { return nearness(q) === 2; }).length;
    var nNear = quests.filter(function (q) { return nearness(q) === 1; }).length;
    var nHidden = quests.filter(function (q) { return q.hidden; }).length;
    var nReady = quests.filter(isReady).length;
    if (readyButton) {
      readyButton.style.display = readyOn() ? '' : 'none';  // inline: the stylesheet's display rules beat the attribute
      readyButton.classList.toggle('glow', nReady > 0);
      readyButton.title = nReady + ' quest' + (nReady === 1 ? '' : 's') + ' you can hand in now (you carry what the turn-in needs, ' +
        'or the next step hands something over). Click to show only those.';
    }
    singleTabs.forEach(function (t) {
      var v = t.getAttribute('data-view');
      if (v === 'history') {  // its count is known only once it has been opened in this game session
        tabText(t, history ? (words.length ? history.entries.filter(function (e) { return historyMatches(e, words); }).length : history.entries.length) : '');
        t.classList.toggle('on', single === v);
        return;
      }
      var n = v === 'nearby' ? nHere + nNear : quests.filter(function (q) { return inSingle(q, v) && matches(q, words); }).length;
      tabText(t, n);
      t.classList.toggle('on', single === v);
    });
    nearbyButton.classList.toggle('glow', nHere > 0);
    nearbyButton.classList.toggle('warm', nHere === 0 && nNear > 0);
    nearbyButton.title = (here.areaName ? 'You are in ' + here.areaName + '. ' : '') +
      nHere + ' quest' + (nHere === 1 ? '' : 's') + ' with an objective in this town, ' + nNear + ' more within ' + here.radius +
      ' m. Click to show only those.';
    if (single === 'history') {
      status.textContent = 'Notifications: ' + (history ? 'showing ' + histShown.length + ' of ' + history.entries.length +
        ' (this game session, the newest ' + history.cap + ' kept)' : 'loading\u2026');
    } else if (itemView) {
      status.textContent = visible.length + ' quest' + (visible.length === 1 ? ' wants' : 's want') + ' this item';
    } else status.textContent = (single ? SINGLE_NAMES[single] + ': ' : '') + 'Showing ' + visible.length + ' of ' + total +
      (tracked ? ' \u00b7 ' + tracked + ' tracked' : '') + (fresh ? ' \u00b7 ' + fresh + ' new' : '') +
      (nHidden ? ' \u00b7 ' + nHidden + ' hidden' : '');
    // Each tab shows how many quests it covers with the current search; the combined tabs are lit only in that view.
    chips.forEach(function (chip) {
      var key = chip.getAttribute('data-filter');
      var n = quests.filter(function (q) {
        if (q.hidden || !matches(q, words)) return false;
        if (key === 'done') return q.done;
        return q.bucket === key && (filters.done || !q.done);
      }).length;
      tabText(chip, n);
      chip.classList.toggle('on', !single && !!filters[key]);
    });
    if (single === 'history') {
      empty.textContent = !history ? 'Loading the notifications\u2026' : histShown.length ? '' : history.entries.length ?
        'No notification matches "' + search.value.trim() + '".' :
        'No notifications yet in this game session. Quest boxes and the game\'s own lines are listed here as they come (not saved: the list is gone when the game closes). Click NOTIFICATIONS again to go back.';
    } else if (itemView) {
      empty.textContent = visible.length ? '' : 'No quest is left in this list. Quests you hid are under the Hidden tab of the quest window. ' +
        (padMode ? 'Press B to go back to your items.' : 'Press Esc to go back to your items.');
    } else if (listProblem) {
      empty.textContent = 'Could not read the quest list (' + listProblem + '). The pause menu Quests tab still works.';
    } else if (quests.length === 0) {
      empty.textContent = 'Your journal has no quests yet.';
    } else if (visible.length === 0 && single === 'pinned') {
      empty.textContent = 'No pinned quests' + (words.length > 0 ? ' match "' + search.value.trim() + '"' : '') +
        '. Pin one with its star or P. Click PINNED again to see everything.';
    } else if (visible.length === 0 && single === 'hidden') {
      empty.textContent = 'No hidden quests' + (words.length > 0 ? ' match "' + search.value.trim() + '"' : '') +
        '. Hide one with H or the Hide button on the right. Click HIDDEN again to see everything.';
    } else if (visible.length === 0 && single === 'ready') {
      empty.textContent = 'Nothing to hand in right now' + (words.length > 0 ? ' that matches "' + search.value.trim() + '"' : '') +
        '. A quest shows here when you carry what its turn-in needs, or its next step hands something over. ' +
        'Jobs like missives, favours and fetch quests show up here; story steps that only send you to talk to someone, ' +
        'gold payments and bounties do not. Click READY again to see everything.';
    } else if (visible.length === 0 && single === 'nearby') {
      empty.textContent = (here.areaName ? 'Nothing to do in ' + here.areaName + ' or within ' + here.radius + ' m' : 'Nothing to do within ' + here.radius + ' m') +
        (words.length > 0 ? ' that matches "' + search.value.trim() + '"' : '') +
        '. Only objectives with a quest marker count. Click NEARBY again to see everything.';
    } else if (visible.length === 0) {
      empty.textContent = words.length > 0 ? 'No quest matches "' + search.value.trim() + '" with these filters.' : 'No quests with these filters.';
    } else {
      empty.textContent = '';
    }
    // Say when the search would find quests that a filter is hiding, so an empty list is never a dead end.
    var hiddenHits = (words.length === 0 || single) ? 0 : quests.filter(function (q) {  // (never in the single views)
      return visible.indexOf(q) === -1 && !q.hidden && matches(q, words);  // groups are all open while searching
    }).length;
    if (hiddenHits > 0) {
      empty.textContent += (empty.textContent ? ' ' : '') + hiddenHits + (visible.length ? ' more' : '') + (hiddenHits === 1 ? ' quest matches' : ' quests match') +
        ' with other tabs (Main / Side / Misc / Completed on the left).';
    }
    empty.hidden = empty.textContent === '';
    // 1.7.0-test9: the last row went (hidden, untracked, another tab): the ring does not stay on the empty list.
    if (ringOn() && !settingsOpen && padZone === 'list' && listEmpty()) paintPadFocus();
  }

  // ---- 0.14.0 tabs ----
  var SINGLE_NAMES = { item: 'Item', pinned: 'Pinned', nearby: 'Nearby', ready: 'Ready', hidden: 'Hidden', history: 'Notifications' };

  // ---- 0.17.0 Notifications tab: this game session's notifications, from the plugin (memory only) ----
  var history = null;    // {cap, total, entries[]} newest first; null = not asked yet / waiting
  var HOW = { 'box': '', 'vanilla': "game's own text", 'vanilla-disabled': "game's own text (switched off)",
    'vanilla-B612': "game's own text (B612)", 'vanilla-not-ready': "game's own text (page not ready)",
    'bounty-replaced': 'replaced by the bounty box', 'vanilla-icon': "game's own icon" };

  function stripTags(s) { return String(s || '').replace(/<[^<>]*>/g, ''); }

  function historyText(e) {
    if (e.kind === 'game') return stripTags(e.text);
    return [e.head, e.quest, e.line, e.where].filter(function (x) { return x; }).join(' \u00b7 ');
  }

  function historyMatches(e, words) {
    if (!words.length) return true;
    var hay = fold(historyText(e) + ' ' + (e.real || '') + ' ' + (e.game || ''));
    return words.every(function (w) { return hay.indexOf(w) !== -1; });
  }

  function historyRow(e, words) {
    var li = textEl('li', 'hist', '');
    var meta = textEl('div', 'h-meta', '');
    meta.appendChild(textEl('span', 'h-kind', e.kind === 'game' ? 'Game' : e.kind === 'notice' ? (e.ext ? 'Mod' : 'QSNO') :  // update notices; test10: another mod's
      String(e.kind || '').indexOf('bounty') === 0 ? 'Crime' : 'Quest'));
    meta.appendChild(textEl('span', 'h-time', (e.real || '') + (e.game ? ' \u00b7 ' + e.game : '')));
    if (e.folded) meta.appendChild(textEl('span', 'h-flag warn', 'not shown: too many at once'));
    if (HOW[e.how]) meta.appendChild(textEl('span', 'h-flag', HOW[e.how]));
    li.appendChild(meta);
    var body = textEl('div', 'h-body', '');
    if (e.kind === 'game') {
      if (words.length || typeof window.qsoRenderLine !== 'function') appendHighlighted(body, stripTags(e.text), words);
      else window.qsoRenderLine(body, String(e.text || ''));
    } else {
      var head = textEl('div', 'h-sub', '');
      appendHighlighted(head, String(e.head || ''), words);
      body.appendChild(head);
      var q = textEl('div', '', '');
      appendHighlighted(q, String(e.quest || ''), words);
      body.appendChild(q);
      if (e.line) { var l = textEl('div', 'h-sub', ''); appendHighlighted(l, '\u25c7 ' + e.line + (e.more > 0 ? ' (+' + e.more + ' more)' : ''), words); body.appendChild(l); }
      if (e.where) { var w = textEl('div', 'h-sub', ''); appendHighlighted(w, '\u2014 ' + e.where, words); body.appendChild(w); }
    }
    li.appendChild(body);
    return li;
  }

  window.qsoHistory = function (json) {
    try { history = JSON.parse(json || '{}'); } catch (e) { history = { cap: 0, total: 0, entries: [] }; }
    history.entries = history.entries || [];
    if (single === 'history') render(false);
  };

  // The combined tabs: Main / Side / Misc / Completed as switched on; hidden quests never.
  // 1.5.0 R2 (user, TESTING-1.5.0 G2): Completed lit on its own = every completed quest of any type. Before, Completed
  // only added the finished quests of the lit Main / Side / Misc tabs, so alone it showed nothing ("I don't expect
  // players to remember every quest they completed").
  function completedOnly() { return !!filters.done && !filters.main && !filters.side && !filters.misc; }
  function inCombined(q) {
    if (q.hidden) return false;
    if (q.done && !filters.done) return false;
    if (completedOnly()) return !!q.done;
    return !!filters[q.bucket];
  }

  function inSingle(q, view) {
    if (view === 'item') return !!itemView && !!itemView.ids[q.id] && !q.oldRun && !q.hidden;
    if (view === 'pinned') return q.pinned && !q.hidden;  // hidden wins: a hidden quest shows only under Hidden
    if (view === 'hidden') return q.hidden;
    if (view === 'nearby') return nearness(q) > 0;
    if (view === 'ready') return isReady(q);
    return false;
  }

  function tabText(tab, n) {
    while (tab.firstChild) tab.removeChild(tab.firstChild);
    tab.appendChild(textEl('span', 't-label', tab.getAttribute('data-label')));
    tab.appendChild(textEl('span', 't-count', String(n)));
  }

  function setSingle(view) {
    single = single === view ? '' : view;  // clicking the lit single tab again goes back to the combined tabs
    nearbyWanted = single === 'nearby';
    if (single === 'history') { history = null; send('history'); }  // fresh each time the tab is opened
    selKey = ''; selGroup = '';
    render(true);
  }

  // 0.14.0: hidden per quest (all instances share it), saved by the plugin in the co-save. Silent: no boxes, not
  // nearby. Tracking and map markers are left alone.
  function toggleHide(quest) {
    if (!quest) return;
    if (quest.oldRun) { showToast('An earlier run of ' + quest.name + ': hide the current run instead.', 'off'); return; }
    var on = !quest.hidden;
    if (on) hiddenSet[quest.id] = true; else delete hiddenSet[quest.id];
    quests.forEach(function (q) { if (q.id === quest.id && !q.oldRun) q.hidden = on; });
    send('hide:' + quest.id + ':' + (on ? 1 : 0));
    showToast(on ? 'Hidden: ' + quest.name + '. It is under the Hidden tab now.' : 'Shown again: ' + quest.name, on ? 'off' : 'on');
    renderKeepingPlace(quest);
  }

  function send(command) {
    if (typeof window.qsoCommand === 'function') window.qsoCommand(command);
  }

  // ---- detail pane: 1.1.1: the quest under the mouse (while the mouse is over the list or the pane), else the
  // selected quest, else the first one shown ----
  function focusedQuest() {
    var key = hoverKey || selKey;
    for (var i = 0; i < visible.length; i++) if (keyOf(visible[i]) === key) return visible[i];
    return visible[0] || null;
  }

  function renderDetail(words) {
    while (detail.firstChild) detail.removeChild(detail.firstChild);
    detailHint = null;
    // 1.7.0: the ring is on a group heading (and the mouse is not over a quest): say what A / Enter does there.
    if (selGroup && !hoverKey && GROUP_RANK[selGroup] !== undefined) {
      var head = list.querySelector('li.group[data-group="' + selGroup + '"] .g-count');
      var n = head ? Number(head.textContent) || 0 : 0;
      detail.appendChild(textEl('h2', '', GROUPS[GROUP_RANK[selGroup]].label));
      detail.appendChild(textEl('p', 'd-hint', n + ' quest' + (n === 1 ? '' : 's') + ' in this group' +
        (folded[selGroup] ? ', folded away.' : '.')));
      detailHint = { el: textEl('p', 'd-hint', ''), group: selGroup };  // 1.7.0-test10: as below
      detail.appendChild(detailHint.el);
      paintFooter();
      return;
    }
    var q = focusedQuest();
    if (!q) {
      detail.appendChild(textEl('p', 'd-empty', 'No quest selected.'));
      paintFooter();
      return;
    }
    var title = textEl('h2', '', '');
    appendHighlighted(title, q.name, words);
    detail.appendChild(title);
    var meta = document.createElement('div');
    meta.className = 'd-meta';
    if (q.isNew) meta.appendChild(tag('New', 'tag-new'));
    if (q.hidden) meta.appendChild(tag('Hidden', 'tag-done'));
    if (q.tracked) meta.appendChild(tag('Tracked', 'tag-tracked'));
    if (isReady(q)) meta.appendChild(readyTag());
    if (q.done) meta.appendChild(tag(q.status, 'tag-done'));
    if (q.oldRun) meta.appendChild(tag('Earlier run', 'tag-done'));
    var qNear = nearness(q);
    if (qNear === 2) meta.appendChild(hereTag(q));
    else if (qNear === 1) meta.appendChild(nearTag(q));
    if (q.leftover) detail.appendChild(textEl('p', 'd-hint', 'Still running in the game, but it has nothing left to do. The vanilla journal does not list it; it is filed with the completed quests here.'));
    meta.appendChild(tag(typeLabel(q), 'tag-type'));
    detail.appendChild(meta);
    // 1.4.0 test (user 2026-12-04): no "Ready to turn in. <why>" line here; the READY tag and the objective say it.
    if (q.oldRun) detail.appendChild(textEl('p', 'd-hint', 'An earlier run of a quest that started again (a new missive or job). It is filed with the completed quests; pin or hide the current run.'));
    var pinButton = textEl('button', 'chip action d-pinbutton' + (q.pinned ? ' on' : ''), q.pinned ? '\u2605 Unpin' : '\u2606 Pin to the top');
    if (q.oldRun) pinButton.disabled = true;
    pinButton.type = 'button';
    pinButton.setAttribute('data-pin', '1');
    pinButton.title = q.pinned ? 'Remove the pin (P)' : 'Keep this quest at the top of the list, for this character (P)';
    detail.appendChild(pinButton);
    var hideButton = textEl('button', 'chip action d-hidebutton' + (q.hidden ? ' on' : ''), q.hidden ? 'Unhide' : 'Hide');
    if (q.oldRun) hideButton.disabled = true;
    hideButton.type = 'button';
    hideButton.setAttribute('data-hide', '1');
    hideButton.title = q.hidden ? 'Show this quest in the other tabs again (H)' :
      'Hide this quest: it shows only under the Hidden tab and sends no notifications. Tracking is not changed (H)';
    detail.appendChild(hideButton);
    if (q.mapObjective && !itemView) {  // the map cannot open over an item menu
      var mapButton = textEl('button', 'chip action d-mapbutton', 'Show on map');
      mapButton.type = 'button';
      mapButton.setAttribute('data-map', String(q.mapObjective.index));
      mapButton.title = 'Close this and open the map at: ' + q.mapObjective.text + ' (M)';
      detail.appendChild(mapButton);
    }
    if (q.plugin) {
      var from = textEl('div', 'd-from', 'From ');
      appendHighlighted(from, q.plugin, words);
      detail.appendChild(from);
    }
    var desc = textEl('p', 'd-desc', '');
    if (q.desc) appendHighlighted(desc, q.desc, words);
    else { desc.textContent = 'The journal has no description for this quest.'; desc.className += ' d-none'; }
    detail.appendChild(desc);
    // 0.15.0: the quest's notes (a missive, a letter), folded; a search word inside a note opens it.
    q.notes.forEach(function (n) {
      var noteKey = keyOf(q) + '#' + n.book;
      var hit = words.length > 0 && words.some(function (w) { return n.folded.indexOf(w) !== -1; });
      var open = !!openNotes[noteKey] || hit;
      var line = textEl('button', 'd-note' + (open ? ' open' : ''), '');
      line.type = 'button';
      line.setAttribute('data-note', noteKey);
      line.title = open ? 'Fold the note' : 'Show what the note says (the item is not opened)';
      line.appendChild(textEl('span', 'd-note-arrow', open ? '▾' : '▸'));
      var label = textEl('span', 'd-note-name', '');
      appendHighlighted(label, n.name, words);
      line.appendChild(label);
      detail.appendChild(line);
      if (open) {
        var body = textEl('p', 'd-note-text', '');
        appendHighlighted(body, n.text, words);
        detail.appendChild(body);
      }
    });
    if (q.objectives.length) {
      detail.appendChild(textEl('h3', '', 'Objectives'));
      var ul = document.createElement('ul');
      ul.className = 'objectives';
      q.objectives.forEach(function (o) {  // newest first, finished ones crossed out
        var item = document.createElement('li');
        if (o.state !== 1) item.className = 'finished';
        appendHighlighted(item, o.text, words);
        if (o.state === 1 && o.whereFull) {
          var at = textEl('div', 'd-where', '');
          appendHighlighted(at, o.whereFull, words);
          item.appendChild(at);
        }
        if (o.map && !itemView) {
          var pin = textEl('button', 'd-pin', 'map');
          pin.type = 'button';
          pin.setAttribute('data-map', String(o.index));
          pin.title = 'Show this objective on the map';
          item.appendChild(pin);
        }
        ul.appendChild(item);
      });
      detail.appendChild(ul);
    }
    if (q.needs.length) {
      detail.appendChild(textEl('h3', '', 'Items you carry'));
      detail.appendChild(needsList(q.needs, words, ''));
    }
    detailHint = { el: textEl('p', 'd-hint', ''), q: q };  // 1.7.0-test10: its text follows the focus (paintDetailHint)
    detail.appendChild(detailHint.el);
    if (!q.mapObjective && !q.done && !itemView) {
      detail.appendChild(textEl('p', 'd-hint', 'Nothing to show on the map: no open objective has a marker (the vanilla journal has no Show on Map for it either).'));
    }

    if (padMode && padZone === 'detail') paintPadFocus();  // rebuilt: ring again
    else paintFooter();
  }

  var columnsEl = document.getElementById('columns');

  function textEl(tagName, cls, text) {
    var el = document.createElement(tagName);
    if (cls) el.className = cls;
    el.textContent = text;
    return el;
  }

  // ---- sorting: applied on open and when the Sort button is pressed, never while clicking (rows stay put) ----
  function sortQuests() {
    if (headingsOn() && SORTS[sortIndex].key === 'type') sortIndex = 0;  // the headings already group by type
    var mode = SORTS[sortIndex].key;
    quests.sort(function (a, b) {
      if (a.done !== b.done) return a.done ? 1 : -1;
      if (mode === 'tracked' && a.tracked !== b.tracked) return a.tracked ? -1 : 1;
      if (mode === 'tracked' && isReady(a) !== isReady(b)) return isReady(a) ? -1 : 1;  // 1.4.0: then what you can hand in
      if (mode === 'newest' && a.isNew !== b.isNew) return a.isNew ? -1 : 1;
      if (mode === 'az') { var c = a.name.localeCompare(b.name); if (c) return c; }
      if (mode === 'type') {
        var ta = a.type === 1 ? -1 : a.type, tb = b.type === 1 ? -1 : b.type;  // Main first
        if (ta !== tb) return ta - tb;
      }
      return a.order - b.order;
    });
    sortButton.textContent = 'Sort: ' + SORTS[sortIndex].label;
  }

  // ---- keyboard selection ----
  function selIndex() {
    for (var i = 0; i < visible.length; i++) if (keyOf(visible[i]) === selKey) return i;
    return -1;
  }

  var LIST_PAD = 4;  // test7: #scroll's padding in overlay.css (the gold frame sits in it)
  function paintSelection() {
    var at = selIndex();
    if (at >= 0) ensureDrawn(at);  // 1.5.0 R2: a long list is drawn in parts
    var rows = list.querySelectorAll('li.quest');
    for (var i = 0; i < rows.length; i++) {
      if (i === at) rows[i].classList.add('sel'); else rows[i].classList.remove('sel');
    }
    // 1.7.0: a selected heading (the ring stops on it; A / Enter folds or unfolds)
    var heads = list.querySelectorAll('li.group');
    var headRow = null;
    for (var j = 0; j < heads.length; j++) {
      var on = !!selGroup && heads[j].getAttribute('data-group') === selGroup;
      if (on) { heads[j].classList.add('sel'); headRow = heads[j]; } else heads[j].classList.remove('sel');
    }
    if (headRow) {
      var ht = headRow.offsetTop - list.offsetTop;
      if (ht < scroll.scrollTop) scroll.scrollTop = ht;
      else if (ht + headRow.offsetHeight + 2 * LIST_PAD > scroll.scrollTop + scroll.clientHeight) scroll.scrollTop = ht + headRow.offsetHeight + 2 * LIST_PAD - scroll.clientHeight;
    }
    if (at >= 0 && rows[at]) {
      // Keep the selected row in view (manual, so it works without scrollIntoView options).
      var row = rows[at];
      var top = row.offsetTop - list.offsetTop;
      var prev = row.previousElementSibling;  // the first row of a group: keep its heading in view too
      if (prev && prev.classList.contains('group') && top - prev.offsetHeight < scroll.scrollTop) top -= prev.offsetHeight;
      if (top < scroll.scrollTop) scroll.scrollTop = top;
      else if (row.offsetTop - list.offsetTop + row.offsetHeight + 2 * LIST_PAD > scroll.scrollTop + scroll.clientHeight) scroll.scrollTop = row.offsetTop - list.offsetTop + row.offsetHeight + 2 * LIST_PAD - scroll.clientHeight;
    }
  }

  function select(index) {
    hoverKey = '';  // 1.1.1: the keyboard / pad selection takes the pane back from a mouse preview
    selGroup = '';
    if (visible.length === 0) { selKey = ''; selGroup = ''; paintSelection(); return; }
    index = Math.max(0, Math.min(visible.length - 1, index));
    selKey = keyOf(visible[index]);
    paintSelection();
    renderDetail(tokens());
  }

  // 1.7.0: the ring's place in navItems (-1 = nothing selected).
  function navPos() {
    var at = selGroup ? -1 : selIndex();
    for (var i = 0; i < navItems.length; i++) {
      var it = navItems[i];
      if (selGroup ? it.h === selGroup : (it.h === undefined && it.i === at && at >= 0)) return i;
    }
    return -1;
  }
  function selectHeading(key) {
    hoverKey = '';
    selKey = '';
    selGroup = key;
    var at = -1;
    for (var i = 0; i < navItems.length; i++) if (navItems[i].h === key) at = i;
    // a heading after the drawn rows: draw up to its first quest (or everything)
    for (var j = at + 1; j < navItems.length && pendingRows.length; j++) if (navItems[j].h === undefined) { ensureDrawn(navItems[j].i); break; }
    if (pendingRows.length && !list.querySelector('li.group[data-group="' + key + '"]')) drawMore(100000);
    paintSelection();
    renderDetail(tokens());
  }
  function selectNav(pos) {
    if (!navItems.length) { select(0); return; }
    pos = Math.max(0, Math.min(navItems.length - 1, pos));
    var it = navItems[pos];
    if (it.h !== undefined) selectHeading(it.h);
    else { selGroup = ''; select(it.i); }
  }
  // ---- 1.7.0-test7 (user 2026-12-11): the keys never send the list back to the top ----
  // With nothing selected, or with the selected row scrolled out of sight (mouse wheel), a move first picks a quest that
  // is on screen: the first one (down), the last one (up). The list does not scroll for that pick.
  function shownPx(row) {  // how much of a row shows in the list's box
    var b = scroll.getBoundingClientRect();
    var r = row.getBoundingClientRect();
    return Math.min(r.bottom, b.bottom) - Math.max(r.top, b.top);
  }
  function ringOnScreen() {
    var row = list.querySelector('li.quest.sel, li.group.sel');
    return !!row && shownPx(row) > Math.min(8, row.offsetHeight / 2);
  }
  // Index in a_rows of the first (dir 1) or last (dir -1) row that shows whole, else of the one showing most; -1 = none.
  function rowOnScreen(a_rows, dir) {
    var best = -1, most = 0;
    for (var n = 0; n < a_rows.length; n++) {
      var i = dir < 0 ? a_rows.length - 1 - n : n;
      var px = shownPx(a_rows[i]);
      if (px >= a_rows[i].offsetHeight - 1) return i;
      if (px > most) { most = px; best = i; }
    }
    return best;
  }
  function pickOnScreen(dir) {
    var keep = scroll.scrollTop;
    var at = rowOnScreen(list.querySelectorAll('li.quest'), dir);  // drawn rows are visible[] from 0 on, in order
    if (at >= 0) select(at);
    else {  // only folded headings on screen
      var heads = list.querySelectorAll('li.group');
      at = rowOnScreen(heads, dir);
      if (at < 0) { selectNav(0); return; }
      selectHeading(heads[at].getAttribute('data-group'));
    }
    scroll.scrollTop = keep;
  }
  // The first quest row at or after the ring (for PgUp / PgDn from a heading).
  function questAtRing() {
    if (!ringOnScreen()) {  // test7: page moves count from what is on screen too
      var on = rowOnScreen(list.querySelectorAll('li.quest'), 1);
      if (on >= 0) return on;
    }
    if (!selGroup) return selIndex();
    for (var i = Math.max(0, navPos()); i < navItems.length; i++) if (navItems[i].h === undefined) return navItems[i].i;
    return visible.length - 1;
  }
  function toggleFold(key) {
    folded[key] = !folded[key];
    render();
    selectHeading(key);  // the ring stays on the heading
  }

  // 1.7.0-test9: no row at all in the list (nothing matches, an empty tab): the ring never goes there.
  function listEmpty() { return !list.firstChild && !pendingRows.length; }

  function leaveBox() {  // with an empty list the ring goes to the lit tab (paintPadFocus)
    search.blur();
    keyNav = true;  // 1.1.1: Down out of the box: the list has the focus (gold frame)
    padZone = 'list';
    if (!ringOnScreen()) pickOnScreen(1);  // test7: a quest that is on screen (was: the top of the list)
    paintPadFocus();
  }

  function backToBox() {
    if (itemView) return;  // no search box in an item's list
    keyNav = false;  // 1.1.1: typing: the text cursor is the focus now, not the ring
    padZone = 'list';
    paintPadFocus();
    selKey = ''; selGroup = '';
    paintSelection();
    renderDetail(tokens());
    focusBox();
  }

  function syncChips() {
    chips.forEach(function (chip) {
      var key = chip.getAttribute('data-filter');
      if (filters[key]) chip.classList.add('on'); else chip.classList.remove('on');
    });
  }

  window.qsoOpened = function (json) {
    var data = {};
    try { data = JSON.parse(json || '{}'); } catch (e) { data = { list: { valid: false, problem: 'bad data from the plugin' } }; }
    build.textContent = 'Quest Search and Notification Overlay' + (data.build ? ' · build ' + data.build : '');
    captureHooked = !!data.captureHooked;
    b612Present = !!data.b612;
    buildVersion = String(data.build || '');
    if (data.report) { reportInfo = data.report; reportBusy = !!data.report.busy; }  // 1.6.0
    if (data.crashNotice) crashText.textContent = String(data.crashNotice);
    crashBanner.hidden = !data.crashNotice;  // rc3: sent at every opening until Dismiss / Go to Settings
    var o = data.options || {};
    options.showCompleted = !!o.showCompleted;
    options.rememberSearch = !!o.rememberSearch;
    options.maxObjectives = Math.max(1, Math.min(10, Number(o.maxObjectives) || 3));
    journalCode = SCAN_TO_CODE[data.journalKey] || 'KeyJ';
    gameJournalScan = Number(data.gameJournalKey) || 0x24;  // 1.7.0-test3: the game's own Journal key (Match vanilla row)
    if (data.settings) settingsValues = data.settings;
    applySavedTheme();  // 1.2.0: the colour preset (boxes.js)
    applyDisplay();  // 1.5.0: text size, full screen
    thanks = null;  // 1.7.0: thanks.txt is read again when the Thank You tab next opens
    pinSet = {};
    (data.pins || []).forEach(function (id) { pinSet[String(id).toUpperCase()] = true; });
    hiddenSet = {};
    (data.hidden || []).forEach(function (id) { hiddenSet[String(id).toUpperCase()] = true; });
    showSettings(false);
    if (itemView) endItemView();  // (an opening without a close before it)
    if (data.item) startItemView(data.item);
    loadList(data.list || {});
    // NEW = a quest that was not there, or whose objectives / journal text changed, since the last open. After a save
    // is loaded there is nothing to compare with, so the first open marks nothing.
    // An item's list (1.7.0-test9) shows the badges but does not use them up: the next normal opening still has them.
    if (data.loadId !== lastLoadId && !itemView) { seen = null; lastLoadId = data.loadId; }
    var nowSeen = {};
    quests.forEach(function (q) {
      q.isNew = seen !== null && data.loadId === lastLoadId && seen[keyOf(q)] !== q.sig;
      nowSeen[keyOf(q)] = q.sig;
    });
    if (!itemView) seen = nowSeen;
    sortQuests();
    if (itemView) {
      // its own view; tabs, filters and search text stay as they are for the next normal opening
    } else if (!rememberOn() || !openedBefore) {
      openedBefore = true;
      search.value = '';
      filters = { main: true, side: true, misc: true, done: options.showCompleted };
      single = '';
    }
    // Reopen on NEARBY if it was on when the overlay was closed, unless nothing is nearby now (0.10.1, user request).
    if (itemView) {
      single = 'item';
    } else if (nearbyWanted) {
      single = quests.some(function (q) { return nearness(q) > 0; }) ? 'nearby' : '';
    } else if (single === 'pinned' && !quests.some(function (q) { return inSingle(q, 'pinned'); })) {
      single = '';  // an empty single view would open on nothing (e.g. another save was loaded)
    } else if (single === 'hidden' && !quests.some(function (q) { return q.hidden; })) {
      single = '';
    } else if (single === 'ready' && !quests.some(isReady)) {
      single = '';
    }
    if (single === 'history') { history = null; send('history'); }
    syncChips();
    selKey = ''; selGroup = '';
    hoverKey = '';
    toast.textContent = '';
    toast.className = '';
    panel.hidden = false;
    // 1.7.0 (search text bug): with "Text stays" off the box is cleared again once the panel shows. A value set while
    // the panel was display:none could still show the old text in Prisma.
    if (!rememberOn() && search.value) search.value = '';
    applyPause();
    render(true);
    // rc9: "gameMenu":false = the plugin could not find the game's journal functions on this game version: no System /
    // General Stats entries (and their line), no "Hold Start" hint.
    // (An inline display style, because the stylesheet's display rules would override the hidden attribute.)
    var gameMenuShow = data.gameMenu === false ? 'none' : '';
    Array.prototype.forEach.call(document.querySelectorAll('#tabs [data-game]'), function (b) {
      b.style.display = gameMenuShow;
      var rule = b.previousElementSibling;
      if (rule && rule.classList.contains('tab-rule')) rule.style.display = gameMenuShow;
    });
    gameMenuOn = data.gameMenu !== false;
    footer.style.minHeight = '';  // (the text size or the window may have changed)
    if (data.pad) {  // 1.1.0: opened with the pad: the list is selected (no typing on a pad), pad hints show
      setPadMode(true);
      search.blur();
      if (single !== 'history') select(0);
      paintPadFocus();
    } else if (itemView) {  // no search box here: the ring starts on the first quest
      setPadMode(false);
      search.blur();
      keyNav = true;
      select(0);
      paintPadFocus();
    } else {
      setPadMode(false);
      focusBox();
    }
  };

  // ---- 1.7.0-test9: an item's quest list (see itemView) ----
  var openKeyHeld = 0;  // the press that opened it, when it was last seen: still held, it must not close it again
  function startItemView(raw) {
    itemView = { name: String(raw.name || 'this item'), ids: {} };
    (raw.quests || []).forEach(function (id) { itemView.ids[String(id).toUpperCase()] = true; });
    itemBefore = { single: single, nearbyWanted: nearbyWanted, search: search.value };
    nearbyWanted = false;
    search.value = '';
    openKeyHeld = Date.now();
    crashBanner.hidden = true;  // (the plugin sends the notice again at the next opening)
    titleEl.textContent = 'Quests that want: ' + itemView.name;
  }
  function endItemView() {
    if (!itemView) return;
    single = itemBefore.single;
    nearbyWanted = itemBefore.nearbyWanted;
    search.value = itemBefore.search;
    itemView = null;
    itemBefore = null;
    titleEl.textContent = 'Quests';
    panel.classList.remove('item-view');
  }
  document.addEventListener('keyup', function (event) { if (isJournalKey(event)) openKeyHeld = 0; }, true);
  function openKeyStillHeld(event) {
    if (!itemView || !openKeyHeld) return false;
    if (event.repeat || Date.now() - openKeyHeld < 700) { openKeyHeld = Date.now(); return true; }
    openKeyHeld = 0;
    return false;
  }

  function loadList(raw) {
    listProblem = raw.valid === false ? String(raw.problem || 'unknown problem') : '';
    setHere(raw.here);
    quests = (raw.quests || []).map(prepare);
    quests.forEach(function (q, i) { q.order = i; });
  }

  function keyOf(q) { return q.id + '/' + q.inst; }

  // The game's real state after a track call: keep the current row order, search and filters, update the flags,
  // add any quest that appeared, drop any that left the journal.
  window.qsoRefresh = function (json) {
    if (panel.hidden) return;
    var raw;
    try { raw = JSON.parse(json || '{}'); } catch (e) { return; }
    if (raw.valid === false) return;  // keep showing what we have rather than blanking the list
    setHere(raw.here);
    var fresh = {};
    (raw.quests || []).forEach(function (r, i) { var q = prepare(r); q.order = i; fresh[keyOf(q)] = q; });
    var kept = [];
    quests.forEach(function (q) {
      var f = fresh[keyOf(q)];
      if (!f) return;
      f.order = q.order;
      f.isNew = q.isNew;
      kept.push(f);
      delete fresh[keyOf(q)];
    });
    Object.keys(fresh).forEach(function (k) { kept.push(fresh[k]); if (seen && !itemView) seen[k] = fresh[k].sig; });
    quests = kept;
    render();
  };

  function showToast(text, cls) {
    toast.textContent = text;
    toast.className = 'show ' + (cls || '');
    if (toastTimer) clearTimeout(toastTimer);
    toastTimer = setTimeout(function () { toast.className = ''; }, 2600);
  }

  list.addEventListener('mousedown', function (event) {
    var t = event.target;
    if (t && t.classList && (t.classList.contains('star') || t.classList.contains('group'))) event.preventDefault();
  });
  list.addEventListener('click', function (event) {
    var node = event.target;
    var g = node;
    while (g && g !== list && !(g.classList && g.classList.contains('group'))) g = g.parentNode;
    if (g && g !== list) {
      var gk = g.getAttribute('data-group');
      if (tokens().length > 0) { showToast('Groups stay open while you search.', 'warn'); return; }
      if (selGroup === gk) { toggleFold(gk); return; }  // 1.7.0: the ring stays on its heading
      folded[gk] = !folded[gk];
      render();
      return;
    }
    var onStar = !!(node && node.classList && node.classList.contains('star'));
    while (node && node !== list && !(node.classList && node.classList.contains('quest'))) node = node.parentNode;
    if (!node || node === list) return;
    var quest = quests[Number(node.getAttribute('data-index'))];
    if (!quest) return;
    selKey = keyOf(quest);
    selGroup = '';
    if (onStar) togglePin(quest); else toggleTrack(quest);
  });

  // 1.1.1: re-render after pinning / hiding without the list jumping. The gold row stays at the same height on screen.
  // If the quest that changed was the selected one, the gold row moves on to the quest that was just below it (just
  // above at the end of the list), so you can work down the list; otherwise it stays on its quest. The list scrolls only
  // as much as needed to keep that row where the gold row was.
  function selRowY() {
    var row = list.querySelector('li.quest.sel');
    return row ? row.getBoundingClientRect().top - scroll.getBoundingClientRect().top : null;
  }

  function renderKeepingPlace(quest) {
    var at = selIndex();
    var wasSelected = at >= 0 && !!quest && keyOf(visible[at]) === keyOf(quest);
    var next = wasSelected ? (visible[at + 1] || visible[at - 1] || null) : null;
    var nextKey = next ? keyOf(next) : '';
    var y = selRowY();
    var top = scroll.scrollTop;
    render();
    if (wasSelected) {
      var i = -1;
      for (var n = 0; n < visible.length; n++) if (keyOf(visible[n]) === nextKey) i = n;
      if (i < 0 && visible.length) i = Math.min(at, visible.length - 1);
      selKey = i >= 0 ? keyOf(visible[i]) : '';
      selGroup = '';
    }
    scroll.scrollTop = top;
    paintSelection();
    var y2 = selRowY();
    if (y !== null && y2 !== null) scroll.scrollTop += y2 - y;  // the gold row back where it was
    renderDetail(tokens());
  }

  // 0.13.0: pins are per quest (all instances of a radiant quest share one), saved by the plugin in the co-save.
  function togglePin(quest) {
    if (!quest) return;
    if (quest.oldRun) { showToast('An earlier run of ' + quest.name + ': pin the current run instead.', 'off'); return; }
    var on = !quest.pinned;
    if (on) pinSet[quest.id] = true; else delete pinSet[quest.id];
    quests.forEach(function (q) { if (q.id === quest.id && !q.oldRun) q.pinned = on; });
    send('pin:' + quest.id + ':' + (on ? 1 : 0));
    showToast((on ? 'Pinned: ' : 'Unpinned: ') + quest.name, on ? 'on' : 'off');
    renderKeepingPlace(quest);
  }

  // Same as the vanilla journal's "Show on Map": the plugin closes the overlay and opens the map at the target.
  function showOnMap(quest, index, ctlId) {
    if (!quest) return;
    if (itemView) {
      showToast('The map cannot open over your items.', 'warn');
      return;
    }
    var objective = null;
    quest.objectives.forEach(function (o) { if (o.map && (index === undefined || o.index === index)) objective = objective || o; });
    if (!objective) {
      showToast(quest.done ? quest.status + ' quests have nothing to show on the map.' : 'This quest has nothing to show on the map.', 'warn');
      return;
    }
    send('map:' + quest.id + ':' + quest.inst + ':' + objective.index);
  }

  detail.addEventListener('mousedown', function (event) {
    var t = event.target;
    if (t && t.getAttribute && (t.getAttribute('data-map') !== null || t.getAttribute('data-pin') !== null ||
      t.getAttribute('data-hide') !== null)) event.preventDefault();
    var nb = noteButton(t);
    if (nb) event.preventDefault();  // keep the focus in the search box
  });
  function noteButton(node) {
    while (node && node !== detail) {
      if (node.getAttribute && node.getAttribute('data-note') !== null) return node;
      node = node.parentNode;
    }
    return null;
  }
  detail.addEventListener('click', function (event) {
    var node = event.target;
    var nb = noteButton(node);
    if (nb) {
      var nk = nb.getAttribute('data-note');
      if (openNotes[nk]) delete openNotes[nk]; else openNotes[nk] = true;
      renderDetail(tokens());
      return;
    }
    if (node && node.getAttribute && node.getAttribute('data-pin') !== null) { togglePin(focusedQuest()); return; }
    if (node && node.getAttribute && node.getAttribute('data-hide') !== null) { toggleHide(focusedQuest()); return; }
    if (!node || !node.getAttribute || node.getAttribute('data-map') === null) return;
    showOnMap(focusedQuest(), Number(node.getAttribute('data-map')),
      node.classList.contains('d-mapbutton') ? 'detail-show-on-map' : 'detail-objective-map');
  });

  window.qsoNotice = function (text) { showToast(String(text || ''), 'warn'); };

  function toggleTrack(quest) {
    if (quest.done && !quest.tracked) {  // a finished quest that is somehow still tracked can still be untracked
      showToast(quest.status + ' quests cannot be tracked.', 'warn');
      return;
    }
    var on = !quest.tracked;
    quest.tracked = on;  // shown at once; the plugin sends the game's real state back when the call finishes
    send('track:' + quest.id + ':' + (on ? 1 : 0));
    showToast((on ? 'Tracking: ' : 'Stopped tracking: ') + quest.name, on ? 'on' : 'off');
    render();
  }

  list.addEventListener('mouseover', function (event) {
    var node = event.target;
    while (node && node !== list && !(node.classList && node.classList.contains('quest'))) node = node.parentNode;
    if (!node || node === list) return;
    var quest = quests[Number(node.getAttribute('data-index'))];
    if (!quest || keyOf(quest) === hoverKey) return;
    hoverKey = keyOf(quest);
    renderDetail(tokens());  // 1.1.1: preview it (only when the hovered quest changes; the selection is untouched)
  });

  // 1.1.1: the preview stays while the mouse is over the list or the details pane (so it can reach the previewed
  // quest's Pin / Hide / notes) and goes back to the selected quest anywhere else.
  // 1.1.1 rc2: the gap between the list and the pane belongs to their container (#columns): it counts as part of the
  // zone (before, crossing it slowly reverted the preview). Anywhere else the revert waits kHoverRevertMs and is
  // cancelled if the mouse comes back over the list, the gap or the pane first.
  var kHoverRevertMs = 200;
  var hoverRevertTimer = 0;
  function inPreviewZone(t) { return !!t && (t === columnsEl || scroll.contains(t) || detail.contains(t)); }
  function cancelHoverRevert() { if (hoverRevertTimer) { clearTimeout(hoverRevertTimer); hoverRevertTimer = 0; } }
  function scheduleHoverRevert() {
    if (hoverRevertTimer || !hoverKey) return;
    hoverRevertTimer = setTimeout(function () {
      hoverRevertTimer = 0;
      if (!hoverKey || panel.hidden) return;
      hoverKey = '';
      renderDetail(tokens());
    }, kHoverRevertMs);
  }
  document.addEventListener('mouseover', function (event) {
    if (!hoverKey || panel.hidden) return;
    if (inPreviewZone(event.target)) cancelHoverRevert(); else scheduleHoverRevert();
  });
  document.addEventListener('mouseout', function (event) {  // out of the page altogether
    if (hoverKey && !panel.hidden && !event.relatedTarget) scheduleHoverRevert();
  });

  sortButton.addEventListener('mousedown', function (event) { event.preventDefault(); });
  sortButton.addEventListener('click', function () {
    sortIndex = (sortIndex + 1) % SORTS.length;
    if (headingsOn() && SORTS[sortIndex].key === 'type') sortIndex = (sortIndex + 1) % SORTS.length;
    sortQuests();
    render(true);
  });

  singleTabs.forEach(function (t) {
    t.addEventListener('mousedown', function (event) { event.preventDefault(); });  // keep focus where it is
    t.addEventListener('click', function () { setSingle(t.getAttribute('data-view')); });
  });

  untrackButton.addEventListener('mousedown', function (event) { event.preventDefault(); });
  // 1.9.0 (user: "Just have the Untrack All button turn into a 'are you sure?' button that glows."): the first press asks,
  // the second one does it. A second press within UNTRACK_DOUBLE ms is the same press twice and does not count. Moving the
  // mouse or the ring away, Esc / B, typing, closing the window or UNTRACK_WAIT ms without a press turns it back.
  var UNTRACK_DOUBLE = 500, UNTRACK_WAIT = 5000;
  var untrackAskAt = 0;  // when it asked, 0 = it does not ask now
  var untrackAskTimer = 0;
  var untrackAskRing = false;  // asked with the ring on it (else by the mouse)
  function untrackAskEnd() {
    if (!untrackAskAt) return;
    untrackAskAt = 0;
    clearTimeout(untrackAskTimer);
    untrackButton.textContent = 'Untrack all';
    untrackButton.classList.remove('ask');
    paintFooter();
  }
  function untrackAsk() {
    untrackAskAt = Date.now();
    untrackAskRing = untrackButton.classList.contains('pad-focus');
    untrackAskTimer = setTimeout(function () {
      untrackAskEnd();
    }, UNTRACK_WAIT);
    untrackButton.textContent = 'Are you sure?';
    untrackButton.classList.add('ask');
    paintFooter();
  }
  function untrackAskCheck() {  // the ring moved, or the device changed
    if (untrackAskAt && (ringOn() ? !untrackButton.classList.contains('pad-focus') : untrackAskRing)) untrackAskEnd();
  }
  untrackButton.addEventListener('mouseleave', untrackAskEnd);
  untrackButton.addEventListener('click', function () {
    if (!quests.some(function (q) { return q.tracked; })) return;
    if (!untrackAskAt) { untrackAsk(); return; }
    if (Date.now() - untrackAskAt < UNTRACK_DOUBLE) return;
    untrackAskEnd();
    var n = 0;
    quests.forEach(function (q) { if (q.tracked) { q.tracked = false; n += 1; } });
    send('untrackall');
    showToast('Stopped tracking ' + n + ' quest' + (n === 1 ? '' : 's') + '.', 'off');
    render();
  });

  window.qsoClosed = function () {
    untrackAskEnd();
    endItemView();  // 1.7.0-test9: gone for good; the normal view is back as it was
    if (!rememberOn()) search.value = '';  // 1.7.0: cleared on close as well as on the next open
    panel.hidden = true;
    search.blur();
    showSettings(false);
    applyPause();
  };

  search.addEventListener('input', function () { untrackAskEnd(); selKey = ''; selGroup = ''; render(true); });

  chips.forEach(function (chip) {
    chip.addEventListener('mousedown', function (event) { event.preventDefault(); });  // keep focus where it is
    chip.addEventListener('click', function () {
      var key = chip.getAttribute('data-filter');
      // In a single view (Pinned / Nearby / Hidden) a combined tab first takes you back to the combined list.
      if (single) { single = ''; nearbyWanted = false; } else { filters[key] = !filters[key]; }
      syncChips();
      render(true);
    });
  });

  // 1.5.0 R2 (B8): Esc steps back one level: an open preset list closes, Settings goes back to the quest list, the quest
  // list closes the overlay. The plugin reads Esc itself too (the page may not get the key) and calls qsoEsc(); one
  // press can reach both ways, so a second Esc within ESC_SAME_MS of the first is the same press.
  var ESC_SAME_MS = 250;
  var lastEsc = 0;
  function onEsc() {
    var now = Date.now();
    if (now - lastEsc < ESC_SAME_MS) return;
    lastEsc = now;
    if (panel.hidden) return;
    if (settingsOpen) {
      if (binding) { stopBinding(); return; }  // 1.7.0-test3: Esc cancels a press-to-bind
      if (themeListOpen) closeThemeList(false);
      else if (resetAsk) answerReset(false);  // 1.6.0: the Reset question closes first
      else { showSettings(false); if (padMode) paintPadFocus(); else focusBox(); }
      return;
    }
    if (untrackAskAt) { untrackAskEnd(); return; }  // 1.9.0: Esc answers "no"
    // 1.6.0 (MENU-STYLE-GUIDE 3.2): in the search box, Esc clears the text first; the next Esc closes.
    // 1.7.0: only with "Esc clears text" on; off = Esc closes at once.
    if (document.activeElement === search && search.value && escClearsOn()) { clearSearch(); return; }
    send('close:esc');  // rc4: the reason (why the overlay closed) goes with the close
  }
  window.qsoEsc = function () {
    var before = lastEsc;
    onEsc();
  };

  function clearSearch() {
    search.value = '';
    selKey = ''; selGroup = '';
    render(true);
  }

  // 1.7.0 (user 2026-12-11), Settings > Quest list > "W, A, S, D move too" (bWasdMoves): W A S D move the ring like the
  // arrow keys, by place on the keyboard (scan code), as the game reads them. Never with a text field in use, during a
  // press-to-bind, with Shift / Ctrl / Alt held, or for a letter that is the open key or (alone) the close key.
  function wasdOn() { return sv('bWasdMoves', 1) !== 0; }
  var WASD = { 0x11: 'up', 0x1E: 'left', 0x1F: 'down', 0x20: 'right' };
  function wasdMove(event) {
    if (!wasdOn() || binding || event.shiftKey || event.ctrlKey || event.altKey || event.metaKey) return '';
    var el = document.activeElement;
    if (el && (el !== search || !settingsOpen) && (/^(INPUT|TEXTAREA)$/.test(el.tagName) || el.isContentEditable)) return '';
    var scan = eventScan(event);
    if (!WASD[scan] || isJournalKey(event)) return '';
    if (sv('bKeyDismiss', 1) !== 0 && sv('iDismissMod', 1) === 0 && sv('iDismissKey', 0) === scan) return '';
    return WASD[scan];
  }

  // ---- 1.7.0-test10 (user 2026-12-11): the key reminders ----
  // The footer names only keys that do something where the focus is now, and says what: in the search box Enter goes to
  // the quest list, on a button it presses that button, on a quest it tracks. [keys, text] pairs, keyboard or pad.
  var gameMenuOn = true;  // false: this game version lacks the journal functions (no "Hold Start")
  var footerShown = '';

  // What Enter / A does on the ringed control, '' = nothing.
  function pressHint(el) {
    if (!el || el.disabled) return '';
    if (el === search) return 'type in the search box';
    if (el === gearButton) return 'open Settings';
    if (el.id === 'crash-go') return 'go to Settings';
    if (el.id === 'crash-dismiss') return 'dismiss this notice';
    if (el === sortButton) return 'change the order';
    if (el === untrackButton) return untrackAskAt ? 'yes, stop tracking every quest' : 'stop tracking every quest (asks first)';
    var game = el.getAttribute('data-game');
    if (game !== null) return "open the game's own " + (game === 'stats' ? 'General Stats' : 'System menu');
    var view = el.getAttribute('data-view');
    if (view !== null) return view === single ? 'leave this tab' : view === 'history' ? 'show the notifications' : 'show only these quests';
    var filter = el.getAttribute('data-filter');
    if (filter !== null) return single ? 'back to the full list' : filters[filter] ? 'take these out of the list' : 'add these to the list';
    var q = focusedQuest();
    if (el.getAttribute('data-pin') !== null) return q && q.pinned ? 'unpin' : 'pin to the top';
    if (el.getAttribute('data-hide') !== null) return q && q.hidden ? 'unhide' : 'hide';
    if (el.getAttribute('data-note') !== null) return el.classList.contains('open') ? 'fold the note' : 'read the note';
    if (el.getAttribute('data-map') !== null) return 'show on map';
    return 'press';
  }

  function keyHints() {
    var out = [];
    function add(keys, text) { if (text) out.push([keys, text]); }
    var typing = document.activeElement === search;
    var zone = ringOn() ? padZone : 'list';
    var hist = single === 'history';
    var empty = listEmpty();
    var onHead = !!selGroup;
    var at = selIndex();
    var row = at >= 0 ? visible[at] : null;
    var quest = hist || onHead ? null : row || focusedQuest();  // what pin, hide and map act on
    var press = zone === 'list' ? '' : pressHint(zoneItems(zone)[padAt]);
    var track = !row ? '' : !row.done ? 'track / untrack' : row.tracked ? 'stop tracking' : '';
    var pin = quest && !quest.oldRun ? (quest.pinned ? 'unpin' : 'pin to the top') : '';
    var hide = quest && !quest.oldRun ? (quest.hidden ? 'unhide' : 'hide') : '';
    var map = quest && quest.mapObjective && !itemView ? 'show on map' : '';
    var close = itemView ? 'back to your items' : 'close';

    if (padMode) {
      add(['D-pad', '/', 'LS'], hist && zone === 'list' && !empty ? 'scroll' : 'move');
      if (zone !== 'list') add(['A'], press);
      else if (!hist) add(['A'], onHead ? 'fold / unfold' : row ? track : visible.length ? 'select a quest' : typing ? 'go to the tabs' : '');
      if (zone === 'list' || zone === 'detail') {
        add(['X'], pin);
        add(['Y'], map);
        add(['R3'], hide);
      }
      if (!itemView) add(['LB', 'RB'], 'tabs');
      if (zone === 'tabs' || zone === 'detail') add(['LT', 'RT'], 'first / last');
      else if (zone === 'list' && !empty) add(['LT', 'RT'], 'page');
      if (!itemView) add(['Back'], 'settings');
      var back = untrackAskAt ? 'no, keep them' : typing ? (search.value ? (escClearsOn() ? 'clear the search' : '') : 'leave the search box') :
        zone === 'list' || (empty && (zone === 'tabs' || itemView)) ? '' : empty ? 'to the tabs' : 'back to the list';
      add(['B'], back);
      add(back ? ['Start'] : ['B', 'or', 'Start'], close);
      if (gameMenuOn && !itemView) add(['Hold Start'], 'game menu');
      return out;
    }

    if (typing) {
      add(['Enter', 'or', '\u2193'], empty ? 'go to the tabs' : hist ? 'go to the notifications' : 'go to the quest list');
      add(['\u2191'], shown(crashBanner) ? 'go to the crash notice' : 'go to the Settings button');
      if (!empty && !hist) add([], 'Click a quest: track / untrack');
      add(['Esc'], untrackAskAt ? 'no, keep them' : search.value && escClearsOn() ? 'clear the search, then close' : 'close');
      return out;
    }
    var wasd = wasdOn() ? ['or', 'W', 'A', 'S', 'D'] : [];
    if (zone !== 'list') {
      add(['\u2191', '\u2193', '\u2190', '\u2192'].concat(wasd), 'move');
      add(['Enter', 'or click'], press);
    } else if (hist) {
      add(['\u2191', '\u2193'].concat(wasdOn() ? ['or', 'W', 'S'] : []), 'scroll');
      add(['PgUp', 'PgDn'], 'scroll a page');
      add(['Home', 'End'], 'top / bottom');
    } else {
      add(['\u2191', '\u2193'].concat(wasd), 'move');
      if (onHead) add(['Enter', 'or click'], 'fold / unfold');
      else if (row) add(['Enter', 'or click'], track);
      else if (!empty) add([], 'Click a quest: track / untrack');
    }
    if (zone === 'list' || zone === 'detail') {
      var own = keyLabel(journalCode);  // an open key on one of these letters closes instead
      if (own !== 'M') add(['M'], map);
      if (own !== 'P') add(['P', 'or \u2606'], pin);
      if (own !== 'H') add(['H'], hide);
    }
    if (untrackAskAt) { add(['Esc'], 'no, keep them'); add([keyLabel(journalCode)], 'close'); }
    else if (itemView) add(['Esc', 'or', keyLabel(journalCode)], close);
    else add(['Esc', 'or', keyLabel(journalCode)], 'close');
    return out;
  }

  var NOT_KEYS = { 'or': 1, 'or click': 1, 'or \u2606': 1, '/': 1 };  // plain words between the key caps
  function paintFooter() {
    if (panel.hidden || settingsOpen) return;
    var hints = keyHints();
    var now = JSON.stringify(hints);
    if (now !== footerShown || !footer.firstChild) {
      footerShown = now;
      while (footer.firstChild) footer.removeChild(footer.firstChild);
      hints.forEach(function (h) {
        var s = textEl('span', 'hint', '');
        h[0].forEach(function (k) {
          if (NOT_KEYS[k]) s.appendChild(document.createTextNode(k === '/' ? k : ' ' + k + ' '));
          else s.appendChild(textEl('kbd', '', k));
        });
        s.appendChild(document.createTextNode((h[0].length ? ' ' : '') + h[1]));
        footer.appendChild(s);
      });
    }
    // The hints change as you move: the footer grows when they need another line but never shrinks back, so the list
    // above it does not change its height at every step.
    var high = footer.offsetHeight;
    if (high > (parseFloat(footer.style.minHeight) || 0)) footer.style.minHeight = high + 'px';
    paintDetailHint();
  }

  // The same for the line under the details ("Enter or click the quest: track").
  var detailHint = null;  // {el, q} or {el, group}: set by renderDetail
  function paintDetailHint() {
    if (!detailHint) return;
    var q = detailHint.q;
    var typing = document.activeElement === search;
    var inList = (!ringOn() || padZone === 'list') && (!q || selIndex() >= 0);  // Enter / A acts on the row itself
    var parts = [];
    if (!q) {
      var what = folded[detailHint.group] ? 'to show them.' : 'to fold this group.';
      parts.push(padMode ? (inList ? 'Press A ' + what : '') : (inList ? 'Press Enter or click' : 'Click') + ' the heading ' + what);
      q = { oldRun: true, done: true };
    }
    if (!q.done || q.tracked) {
      var track = q.tracked ? 'stop tracking' : 'track';
      if (!padMode) parts.push((inList && !typing ? 'Enter or click' : 'Click') + ' the quest: ' + track);
      else if (inList) parts.push('A: ' + track);
    }
    if (!q.oldRun) {  // 1.4.0: an earlier run can't be pinned or hidden
      parts.push((padMode ? 'X: ' : typing ? 'Its star: ' : 'P or the star: ') + (q.pinned ? 'unpin' : 'pin'));
      if (padMode || !typing) parts.push((padMode ? 'R3: ' : 'H: ') + (q.hidden ? 'unhide' : 'hide'));
    }
    var text = parts.join(' \u00b7 ');
    if (detailHint.el.textContent !== text) detailHint.el.textContent = text;
  }
  // The text cursor into the search box. (A page that has not got the input yet sends no focus event.)
  function focusBox() { search.focus(); paintFooter(); }
  search.addEventListener('focus', function () { paintFooter(); });
  search.addEventListener('blur', function () { paintFooter(); });
  window.addEventListener('resize', function () { footer.style.minHeight = ''; paintFooter(); });

  // 1.7.0 (user 2026-12-11): Enter in the search box goes to the list. The same press, still held, must not track a quest
  // there: Enter is ignored until it is let go. (A repeat counts as the same press while it keeps coming.)
  var enterHeld = 0;  // when the held Enter was last seen; 0 = not held
  document.addEventListener('keyup', function (event) {
    if (event.key === 'Enter' || event.keyCode === 13) enterHeld = 0;
  }, true);
  function enterStillHeld(event) {
    if (!enterHeld) return false;
    if (event.repeat || Date.now() - enterHeld < 700) { enterHeld = Date.now(); return true; }
    enterHeld = 0;
    return false;
  }

  document.addEventListener('keydown', function (event) {
    if (panel.hidden) return;
    if (settingsOpen) {  // the Settings page: Esc goes back to the quests (an open preset list first), J closes
      if (binding) { bindKey(event); return; }  // 1.7.0-test3: press-to-bind takes the next key
      if (boundScan && eventScan(event) === boundScan && Date.now() - boundAt < 600) { event.preventDefault(); return; }  // test4
      var sk = event.keyCode;
      if (event.key === 'Escape' || sk === 27) {
        event.preventDefault();
        onEsc();
        return;
      }
      if (isJournalKey(event)) { event.preventDefault(); send('close:key'); return; }  // an open list's preview is dropped
      // 1.2.0: the arrow keys move the same ring as the D-pad, Enter = A; PgUp / PgDn / Home / End as LT / RT.
      var sa = { 37: 'left', 38: 'up', 39: 'right', 40: 'down', 13: 'accept', 33: 'pageUp', 34: 'pageDown', 36: 'home', 35: 'end' }[sk] ||
        { ArrowLeft: 'left', ArrowUp: 'up', ArrowRight: 'right', ArrowDown: 'down', Enter: 'accept', PageUp: 'pageUp',
          PageDown: 'pageDown', Home: 'home', End: 'end' }[event.key];
      sa = sa || wasdMove(event);
      if (sa) {
        event.preventDefault();
        if (!themeListOpen && !ringOn()) { keyNav = true; paintPadFocus(); if (sa !== 'accept') return; }  // first press: show the ring
        keyNav = keyNav || !padMode;
        if (sa === 'accept') enterHeld = Date.now();  // "Back to quests" puts the cursor in the search box
        padSettings(sa);
        return;
      }
      if (themeListOpen && event.key && event.key.length === 1 && /[a-z]/i.test(event.key)) {
        event.preventDefault();
        themeListLetter(event.key.toLowerCase());
      }
      return;
    }
    if (event.key === 'Escape' || event.keyCode === 27) {
      event.preventDefault();
      onEsc();
      return;
    }
    var k = event.keyCode;
    var inBox = document.activeElement === search;
    if (inBox) {
      if (event.key === 'ArrowUp' || k === 38) {  // 1.5.0 R2 (B9): up from the search box: the Settings button
        event.preventDefault();
        search.blur();
        keyNav = true;
        enterZone(shown(crashBanner) ? 'banner' : 'gear', 0);  // 1.6.0: the crash notice sits between them
      } else if (event.key === 'ArrowDown' || event.key === 'Tab' || k === 40 || k === 9) {
        event.preventDefault();
        leaveBox();
      } else if (event.key === 'Enter' || k === 13) {
        event.preventDefault();  // 1.7.0: Enter goes to the list (until 1.6.1 it tracked the top result)
        if (!event.repeat && !enterStillHeld(event)) { enterHeld = Date.now(); leaveBox(); }  // test9: also with nothing found
      }
      return;
    }
    if ((event.key === 'Enter' || k === 13) && enterStillHeld(event)) { event.preventDefault(); return; }
    if (isJournalKey(event)) {
      event.preventDefault();
      if (openKeyStillHeld(event)) return;  // 1.7.0-test9
      send('close:key');
      return;
    }
    // 1.1.1: the arrow keys move the ring like the D-pad (left: tabs, right: details, up from the top: Untrack all,
    // then the search box); Enter presses the ringed control (in the list: track, as before). Esc still closes.
    var arrow = { 37: 'left', 38: 'up', 39: 'right', 40: 'down' }[k] ||
      { ArrowLeft: 'left', ArrowUp: 'up', ArrowRight: 'right', ArrowDown: 'down' }[event.key];
    arrow = arrow || wasdMove(event);
    if (arrow) {
      event.preventDefault();
      keyNav = true;
      padAction(arrow);
      return;
    }
    if ((event.key === 'Enter' || k === 13) && keyNav && padZone !== 'list') {
      event.preventDefault();
      enterHeld = Date.now();  // Enter on the ringed search box goes into it: the same press must not leave it again
      padAction('accept');
      return;
    }
    if (keyNav && padZone !== 'list') {
      if (event.key === 'Tab' || k === 9) { event.preventDefault(); backToBox(); return; }
      if (event.key && event.key.length === 1 && !event.ctrlKey && !event.altKey &&
        !/^[pPhHmM ]$/.test(event.key)) { backToBox(); return; }  // typing: back into the search box
      if ([33, 34, 35, 36].indexOf(k) >= 0) enterList();  // PageUp / PageDown / Home / End act on the list
    }
    if (single === 'history') {  // 0.17.0: no rows to select; the arrows scroll the list
      var step = { 34: scroll.clientHeight, 33: -scroll.clientHeight }[k];
      if (step) { event.preventDefault(); scroll.scrollTop += step; return; }
      if (event.key === 'Home' || k === 36) { event.preventDefault(); scroll.scrollTop = 0; return; }
      if (event.key === 'End' || k === 35) { event.preventDefault(); scroll.scrollTop = scroll.scrollHeight; return; }  // 0.17.1
      if (event.key === 'Tab' || k === 9) { event.preventDefault(); backToBox(); return; }
      if (event.key && event.key.length === 1 && !event.ctrlKey && !event.altKey) backToBox();
      return;
    }
    var at = selIndex();
    var handled = true;
    var onHead = !!selGroup;  // 1.7.0: the ring is on a group heading
    if (event.key === 'PageDown' || k === 34) select(questAtRing() + PAGE);
    else if (event.key === 'PageUp' || k === 33) select(Math.max(0, questAtRing() - PAGE));
    else if (event.key === 'Home' || k === 36) selectNav(0);
    else if (event.key === 'End' || k === 35) select(visible.length - 1);
    else if (onHead && (event.key === 'Enter' || k === 13 || event.key === ' ' || k === 32)) toggleFold(selGroup);
    else if (onHead && /^[pPhHmM]$/.test(event.key || '') && !event.ctrlKey && !event.altKey) { /* nothing on a heading */ }
    else if (event.key === 'Enter' || k === 13 || event.key === ' ' || k === 32) { if (at >= 0) toggleTrack(visible[at]); }
    else if (event.key === 'Tab' || k === 9) backToBox();
    else if ((event.key === 'm' || event.key === 'M' || k === 77) && !event.ctrlKey && !event.altKey) showOnMap(at >= 0 ? visible[at] : focusedQuest());
    else if ((event.key === 'p' || event.key === 'P' || k === 80) && !event.ctrlKey && !event.altKey) togglePin(at >= 0 ? visible[at] : focusedQuest());
    else if ((event.key === 'h' || event.key === 'H' || k === 72) && !event.ctrlKey && !event.altKey) toggleHide(at >= 0 ? visible[at] : focusedQuest());
    else handled = false;
    if (handled) {
      event.preventDefault();
      return;
    }
    if (event.key && event.key.length === 1 && !event.ctrlKey && !event.altKey) {
      backToBox();  // typing anywhere else goes back into the search box
    }
  });

  // ======== 0.11.0 notification boxes: since 0.16.0 in boxes.js ========
  // The boxes pause (and new ones wait) while this panel is open.
  function applyPause() {
    if (typeof window.qsoBoxesPanel === 'function') window.qsoBoxesPanel(!panel.hidden);
  }

  // ======== 0.11.0 Settings page ========
  // Every change is sent at once (the plugin applies it and saves it in My Games); the INI stays as it is.
  var settingsEl = document.getElementById('settings');
  var gearButton = document.getElementById('gear');
  var titleEl = document.getElementById('title');
  var settingsOpen = false;
  var settingsValues = {};
  var captureHooked = false;  // 0.16.0: the game-notification hook went in at startup (it can only go in then)
  var b612Present = false;    // 0.16.1: B612 NotificationManager is installed (the plugin checks at startup)
  var savedTimer = 0;
  var POSITIONS = ['Top left', 'Top right', 'Middle left', 'Middle right', 'Bottom left', 'Bottom right'];
  var STEPS = {
    iBoxScale: { min: 50, max: 200, step: 10, unit: ' %' },
    iTextScale: { min: 70, max: 200, step: 10, unit: ' %' },  // 1.5.0; 1.6.0: from 70
    iBoxSeconds: { min: 1, max: 60, step: 1, unit: ' s' },
    iLineSeconds: { min: 1, max: 60, step: 1, unit: ' s' },
    iBountySeconds: { min: 1, max: 60, step: 1, unit: ' s' },  // 1.5.0 R2
    iMaxBoxes: { min: 1, max: 10, step: 1, unit: '' },
    iMinBoxSeconds: { min: 1, max: 30, step: 1, unit: ' s' },
    iNearbyRadius: { min: 50, max: 5000, step: 50, unit: ' m' },
    iNearbyCooldown: { min: 0, max: 3600, step: 15, unit: ' s' }
  };

  function sv(key, fallback) { var v = Number(settingsValues[key]); return isNaN(v) ? fallback : v; }

  function setSetting(key, value) {
    var all = {};
    all[key] = value;
    setSettings(all);
  }

  // 1.7.0-test3: several keys in one message (one save, one clash check): {key: value, ...}
  function setSettings(all) {
    if (binding) send('bind:off');  // 1.7.0-test4
    binding = '';  // any other change ends a press-to-bind
    bindNote = '';
    var parts = [];
    for (var k in all) {
      if (!Object.prototype.hasOwnProperty.call(all, k)) continue;
      settingsValues[k] = all[k];
      parts.push(k + '=' + all[k]);
    }
    if ('bKeyDismiss' in all) settingsValues.bKeyOffByCheck = 0;  // 1.7.0-test2: the player's own choice now
    if ('bInterceptJournalKey' in all || 'iHotkey' in all) followOpenKey();
    send('settings:' + parts.join(';'));
    var key = parts.length ? parts[0].split('=')[0] : '';
    var value = key ? all[key] : 0;
    if (key === 'bGroupHeadings') { sortQuests(); render(true); }
    if (key === 'iTextScale' || key === 'bFullscreen') applyDisplay();  // 1.5.0
    if (key === 'iLook' || key === 'bMovingLight') applySavedTheme();  // 1.8.0 (looks.js)
    if (key === 'bShowReady') {  // 1.4.0: on = the plugin reads READY afresh; off = tags and tab go at once
      if (value) send('refresh');
      else if (single === 'ready') single = '';
      sortQuests();
      render(true);
    }
    renderSettings();
    bindRingBack();
    var saved = document.getElementById('s-saved');
    if (saved) {
      saved.textContent = 'Saved.';
      if (savedTimer) clearTimeout(savedTimer);
      savedTimer = setTimeout(function () { saved.textContent = ''; }, 1600);
    }
  }

  function button(text, cls, onClick, title) {
    var b = textEl('button', 'chip ' + (cls || ''), text);
    b.type = 'button';
    if (title) b.title = title;
    b.addEventListener('mousedown', function (event) { event.preventDefault(); });
    b.addEventListener('click', onClick);
    return b;
  }

  // hint: a short text that always shows beside the control (a warning, why something is greyed out, "press a key").
  // tip (1.9.0): the longer explanation, shown only while the mouse or the ring is on the row.
  function row(label, control, hint, tip) {
    var r = textEl('div', 's-row', '');
    r.appendChild(textEl('span', 's-label', label));
    r.appendChild(control);
    if (hint) r.appendChild(textEl('span', 's-hint', hint));
    if (tip) addTip(r, tip);
    return r;
  }

  // ---- 1.9.0 (user): the long explanations are tips ----
  // A row that has one carries a small "?" after its label. The tip shows TIP_MS after the mouse came to rest on the row, and
  // at once on the row with the ring. It is a box of our own (Prisma UI draws no title tooltips), in the room right of the
  // row's control, where the explanations used to stand, so it covers no button; with big text it goes under the row. It
  // stays after a click and then says what the new choice does.
  var TIP_MS = 350;
  var tipEl = null, tipRow = null, tipBy = '';  // shown: its box, its row, 'mouse' | 'ring'
  var tipWait = null, tipTimer = 0;             // the row the mouse is on, waiting for TIP_MS
  var tipScroll = 0, tipX = -1, tipY = -1;
  function addTip(r, tip) {
    r.qsoTip = tip;
    r.firstChild.appendChild(textEl('span', 's-q', '?'));
  }
  function hideTip() {
    clearTimeout(tipTimer);
    tipWait = null;
    if (!tipRow) return;
    tipRow.classList.remove('tipped');
    if (tipEl.parentNode) tipEl.parentNode.removeChild(tipEl);
    tipRow = tipEl = null;
  }
  function showTip(r, by) {
    hideTip();
    if (!r || !r.qsoTip || themeListOpen || !settingsPage || !settingsPage.contains(r)) return;
    tipRow = r;
    tipBy = by;
    r.classList.add('tipped');
    tipEl = textEl('div', 's-tipbox', r.qsoTip);
    settingsPage.appendChild(tipEl);
    tipScroll = settingsPage.scrollTop;
    placeTip();
  }
  function placeTip() {
    if (!tipRow) return;
    var page = settingsPage.getBoundingClientRect(), at = tipRow.getBoundingClientRect();
    var ctrl = tipRow.children[1].getBoundingClientRect();
    var noteEl = tipRow.querySelector('.s-hint');
    var note = noteEl ? noteEl.getBoundingClientRect() : null;
    var rem = parseFloat(window.getComputedStyle(document.documentElement).fontSize) || 18;
    var gap = 0.8 * rem;
    var more = settingsEl.querySelector('.s-more');
    var top = page.top + 4, bottom = page.bottom - (more && !more.hidden ? more.offsetHeight : 4);
    var right = page.left + settingsPage.clientLeft + settingsPage.clientWidth - gap;
    var x = ctrl.right + gap, y = note ? note.bottom + 4 : at.top;
    var h = 0;
    function fit() {  // the box at x: its height, and its y inside the visible page
      tipEl.style.left = (x - page.left - settingsPage.clientLeft) + 'px';
      tipEl.style.maxWidth = Math.min(right - x, 36 * rem) + 'px';
      h = tipEl.offsetHeight;
    }
    var under = right - x < 15 * rem;  // no room beside the control
    var rows = settingsPage.querySelectorAll('.s-row');
    for (var moved = true; moved && !under;) {  // further right while a neighbour row's control would be covered
      moved = false;
      fit();
      y = note ? note.bottom + 4 : at.top;
      if (y + h > bottom) y = note ? note.top - h - 4 : bottom - h;
      y = Math.max(top, y);
      for (var i = 0; i < rows.length; i++) {
        var c = rows[i].children[1] ? rows[i].children[1].getBoundingClientRect() : null;
        if (c && c.top < y + h && c.bottom > y && c.right + gap / 2 > x) { x = c.right + gap; moved = true; }
      }
      under = right - x < 15 * rem;
    }
    if (under) {
      x = ctrl.left;
      fit();
      y = at.bottom + 2 + h > bottom ? Math.max(top, at.top - h - 2) : at.bottom + 2;
    }
    tipEl.style.top = (y - page.top - settingsPage.clientTop + settingsPage.scrollTop) + 'px';
    tipEl.style.visibility = at.bottom < page.top || at.top > page.bottom ? 'hidden' : '';  // scrolled away with the stick
  }
  function tipIndex(r) { return r && settingsPage ? Array.prototype.indexOf.call(settingsPage.querySelectorAll('.s-row'), r) : -1; }
  settingsEl.addEventListener('mousemove', function (event) {
    if (event.clientX === tipX && event.clientY === tipY) return;  // the page moved under a mouse that did not
    tipX = event.clientX; tipY = event.clientY;
    var r = event.target && event.target.closest ? event.target.closest('.s-row') : null;
    if (r && !r.qsoTip) r = null;
    if (r ? r === tipRow || r === tipWait : tipRow && tipBy === 'ring') return;
    hideTip();
    if (!r || themeListOpen) return;
    tipWait = r;
    tipTimer = setTimeout(function () { showTip(r, 'mouse'); }, TIP_MS);
  });
  settingsEl.addEventListener('mouseleave', function () { if (!tipRow || tipBy === 'mouse') hideTip(); });

  function stepper(key, fallback) {
    var c = STEPS[key];
    var v = sv(key, fallback);
    var box = textEl('span', 's-step', '');
    box.appendChild(ctl(button('−', 'action', function () { setSetting(key, Math.max(c.min, v - c.step)); }), KEY_CTL[key] + '-minus'));
    box.appendChild(textEl('span', 's-value', (key === 'iNearbyCooldown' && v === 0 ? 'off' : v + c.unit)));
    box.appendChild(ctl(button('+', 'action', function () { setSetting(key, Math.min(c.max, v + c.step)); }), KEY_CTL[key] + '-plus'));
    return box;
  }

  // 1.5.0 R2: a timer that Group timers overrides: greyed out, showing the time that applies; clicks do nothing.
  function greyStepper(key, fallback, id) {  // rc4: id = the row's own control id (key is the timer it shows)
    var c = STEPS[key];
    var box = textEl('span', 's-step', '');
    var why = 'Group timers is on: "Each quest box stays" sets this';
    box.appendChild(ctl(button('−', 'action off-limits', function () {}, why), id + '-minus'));
    box.appendChild(textEl('span', 's-value s-grey', sv(key, fallback) + c.unit));
    box.appendChild(ctl(button('+', 'action off-limits', function () {}, why), id + '-plus'));
    return box;
  }

  // 1.5.0 R2 Over menu style: what each button does (the tip beside them).
  var OVER_TITLES = { 1: 'Boxes wait for menus', 2: 'Boxes show over the gameplay menus', 3: 'Boxes show over everything except the loading screen' };
  var OVER_TIPS = {
    1: '#1: boxes wait until every menu is closed, then come out in order.',
    2: '#2: boxes show during conversations, crafting, the inventory, containers, barter, gifts, training, lockpicking, favourites, magic and the map. They still wait for loading screens, the console, message boxes, books, the journal, sleep/wait, level-up and other mods\' menus.',
    3: "#3: boxes show over everything except the loading screen: every menu, the console, books, the journal, other mods' windows. Only a loading screen (and the title menu) holds them. This quest overlay still pauses them while it is open."
  };

  function toggle(key, label, title, fallback) {
    var on = sv(key, fallback === undefined ? 1 : fallback) !== 0;
    return ctl(button(label, on ? 'on' : '', function () { setSetting(key, on ? 0 : 1); }, title), KEY_CTL[key]);
  }

  // rc4: every ring stop carries a stable control id (data-ctl, listed in the test docs). Ids never
  // follow the display text. A settings key's toggle or stepper uses the id here (a stepper adds -minus / -plus).
  var KEY_CTL = {
    iTextScale: 'text-size', bFullscreen: 'full-screen', bGroupHeadings: 'group-headings', bShowReady: 'show-ready',
    bOpenOnMap: 'open-on-map', iBoxScale: 'box-size', iMaxBoxes: 'max-boxes', bGroupTimers: 'group-timers',
    iBoxSeconds: 'quest-box-secs', iLineSeconds: 'game-line-secs', iBountySeconds: 'bounty-secs', iMinBoxSeconds: 'min-secs',
    bLongNoteTime: 'long-notes', bMergeSame: 'merge-same', bCaptureEnabled: 'game-notifications',
    bNotifyArrive: 'notify-arrive', bNotifyLeave: 'notify-leave', bNotifyNearby: 'notify-nearby',
    bNotifyUpdates: 'notify-updates', bNearbyIncludeMisc: 'nearby-misc', iNearbyRadius: 'nearby-radius',
    iNearbyCooldown: 'town-cooldown', bNotifyBountyArrive: 'bounty-arrive', bNotifyBountyChange: 'bounty-change',
    bEscClears: 'esc-clears', bRememberSearch: 'text-stays',  // 1.7.0
    iDismissPadHold: 'pad-hold', iDismissPadPress: 'pad-press',  // 1.7.0-test2
    bWasdMoves: 'wasd-moves',  // 1.7.0-test8 (iItemHighlight: MARK_CHOICES ids)
    bInterceptJournalKey: 'match-journal', bKeyDismiss: 'close-key-off'  // 1.7.0-test3 (the bind buttons: open-key, close-key)
  };

  var binding = '';        // '' | 'open' | 'close'
  var bindMatchOff = false;  // binding the Open key from the Match row: Match goes off only once a key is taken
  var bindNote = '';       // why the last key was refused (shown in the row's hint)
  var gameJournalScan = 0x24;
  var MOD_NAMES = ['', 'Shift', 'Ctrl', 'Alt'];
  var MOD_SCANS = [0x2A, 0x36, 0x1D, 0x9D, 0x38, 0xB8];
  var MENU_SCANS = [0x1C, 0x9C, 0x0F, 0x0E, 0xC8, 0xD0, 0xCB, 0xCD, 0xC9, 0xD1, 0xC7, 0xCF];

  function openScan() { return sv('bInterceptJournalKey', 1) !== 0 ? gameJournalScan : sv('iHotkey', 0); }
  function comboName(scan, mod) { return scan ? (mod ? MOD_NAMES[mod] + ' + ' : '') + scanName(scan) : 'Off'; }
  // the close key the player set: {scan, mod}; scan 0 = none (off, or the open key alone)
  function closeCombo() {
    var open = openScan();
    var scan = sv('iDismissKey', 0) || open;
    var mod = Math.max(0, Math.min(3, sv('iDismissMod', 1)));
    if (!scan || scan === 0x01 || (mod === 0 && scan === open)) return { scan: 0, mod: 0 };
    return { scan: scan, mod: mod };
  }
  // after the open key changed: the page's Journal key (closes this window, the key reminders) follows at once
  function followOpenKey() {
    var scan = openScan();
    if (SCAN_TO_CODE[scan]) { journalCode = SCAN_TO_CODE[scan]; }
  }

  function bindRefusal(target, scan, mod) {
    var name = scanName(scan);
    if (target === 'open') {
      if (MENU_SCANS.indexOf(scan) >= 0) return name + ' moves around in this window. Pick another key.';
      if (scan === gameJournalScan) return name + " is the game's Journal key. To use it, turn Match vanilla keybind for journal On.";
      if (sv('bKeyDismiss', 1) !== 0 && sv('iDismissKey', 0) === scan && sv('iDismissMod', 1) === 0) {
        return name + ' is the close key. Pick another key.';  // test6 (Q11): open and close key never the same
      }
      return '';
    }
    // test6 (Q11, user 2026-12-10): only the exact open key is refused; Shift / Ctrl / Alt + it is fine
    if (mod === 0 && scan === openScan()) return name + ' is the open key. Pick another key, or hold Shift, Ctrl or Alt with it.';
    return '';
  }

  function startBinding(target, matchOff) {
    if (!binding) send('bind:on');  // 1.7.0-test4: the plugin sends the next key too (Alt + key never reaches the page)
    binding = target;
    bindMatchOff = !!matchOff;
    bindNote = '';
    renderSettings();
    // 1.7.0: "Match vanilla" lights another button (Open key, "Press a key..."): the ring goes there while it waits
    if (bindMatchOff && ringOn() && ringTo('open-key')) { bindRing = KEY_CTL.bInterceptJournalKey; paintPadFocus(); }
  }

  var bindRing = '';  // the control the ring goes back to when the key picker ends ('' = it did not move)
  // The ring onto the Settings control with this id. False = it is not on this page.
  function ringTo(id) {
    var rows = padRows();
    for (var r = 0; r < rows.length; r++) {
      for (var c = 0; c < rows[r].length; c++) {
        if (rows[r][c].getAttribute('data-ctl') === id) { padRow = r; padCol = c; return true; }
      }
    }
    return false;
  }
  function bindRingBack() {  // after the picker ended (a key taken, Esc, a click, a controller button)
    if (!bindRing) return;
    var id = bindRing;
    bindRing = '';
    if (ringTo(id)) paintPadFocus();
  }

  function stopBinding() {
    if (binding) send('bind:off');  // 1.7.0-test4
    binding = '';
    bindMatchOff = false;
    bindNote = '';
    renderSettings();
    bindRingBack();
  }

  // a keydown while binding (the Settings page's keydown handler calls this first)
  function bindKey(event) {
    event.preventDefault();
    var scan = eventScan(event);
    if (scan === 0x01 || event.key === 'Escape' || event.keyCode === 27) { onEsc(); return; }  // Esc cancels (onEsc dedupes the plugin's Esc)
    if (!scan) { bindNote = 'QSNO cannot use that key. Pick another one.'; renderSettings(); return; }
    bindScan(scan, (event.shiftKey ? 1 : 0) | (event.ctrlKey ? 2 : 0) | (event.altKey ? 4 : 0));
  }

  // 1.7.0-test4: the plugin's copy of the same press ("<scan>,<mods>", mods Shift 1 / Ctrl 2 / Alt 4). Alt + key and
  // Ctrl + Shift + key reach only this way (Windows sends them as system keys, which the page never gets). Whichever of
  // the two copies comes first decides; the other finds the press-to-bind already ended and is ignored.
  window.qsoBindKey = function (text) {
    if (!binding || !settingsOpen || panel.hidden) return;
    var parts = String(text || '').split(',');
    var scan = parseInt(parts[0], 10) || 0, mask = parseInt(parts[1], 10) || 0;
    if (!scan || scan === 0x01) return;  // Esc comes through qsoEsc
    if (!SCAN_NAME[scan]) { bindNote = 'QSNO cannot use that key. Pick another one.'; renderSettings(); return; }
    bindScan(scan, mask);
  };

  var boundScan = 0, boundAt = 0;  // 1.7.0-test4: the key just taken; the page's own copy of that press is dropped
  function bindScan(scan, mask) {
    if (MOD_SCANS.indexOf(scan) >= 0) return;  // Shift / Ctrl / Alt alone: wait for the key
    var mods = (mask & 1 ? 1 : 0) + (mask & 2 ? 1 : 0) + (mask & 4 ? 1 : 0);
    var mod = binding === 'open' ? 0 : mask & 1 ? 1 : mask & 2 ? 2 : mask & 4 ? 3 : 0;
    if (binding === 'close' && mods > 1) { bindNote = 'One of Shift, Ctrl or Alt at a time. Try again.'; renderSettings(); return; }
    var why = bindRefusal(binding, scan, mod);
    if (why) { bindNote = why; renderSettings(); return; }
    boundScan = scan; boundAt = Date.now();
    if (binding === 'open') {
      var all = { iHotkey: scan };
      if (bindMatchOff) all.bInterceptJournalKey = 0;
      setSettings(all);
    } else {
      // the open key itself is stored as 0: the close key then follows the open key when it changes (the default)
      setSettings({ iDismissKey: scan === openScan() ? 0 : scan, iDismissMod: mod, bKeyDismiss: 1 });
    }
  }

  // a press-to-bind button: shows the key, or "Press a key..." while binding
  function bindButton(target, label, id, title) {
    var on = binding === target;
    return ctl(button(on ? 'Press a key\u2026' : label, 'action s-bind' + (on ? ' on' : ''), function () {
      if (binding === target) stopBinding(); else startBinding(target, false);
    }, title), id);
  }
  // 1.7.0-test2 iDismissPadHold / iDismissPadPress: the controller's "close oldest box" combo, two buttons the player
  // picks (like Shift + a key). Ids fixed for good (the plugin's kPadButtons); Start is left out (it opens this window).
  // No single-button choice: test1's single buttons took a game function away (user 2026-12-10).
  var PAD_BUTTONS = ['None', 'LS click', 'RS click', 'LB', 'RB', 'LT', 'RT', 'Back', 'A', 'B', 'X', 'Y',
    'D-pad Up', 'D-pad Down', 'D-pad Left', 'D-pad Right'];
  // A picker that steps through PAD_BUTTONS (wrapping), skipping the button the other picker holds (two different
  // buttons). Built like a stepper: ‹ value ›, control ids <id>-prev / <id>-next.
  function padPicker(key, otherKey) {
    var n = PAD_BUTTONS.length;
    var v = Math.max(0, Math.min(n - 1, sv(key, 0)));
    var other = sv(otherKey, 0);
    function step(dir) {
      var x = v;
      for (var i = 0; i < n; i++) {
        x = (x + dir + n) % n;
        if (x === 0 || x !== other) break;
      }
      setSetting(key, x);
    }
    var box = textEl('span', 's-step s-pick', '');
    box.appendChild(ctl(button('\u2039', 'action', function () { step(-1); }, 'Previous button'), KEY_CTL[key] + '-prev'));
    box.appendChild(textEl('span', 's-value' + (v === 0 ? ' s-grey' : ''), PAD_BUTTONS[v]));
    box.appendChild(ctl(button('\u203a', 'action', function () { step(1); }, 'Next button'), KEY_CTL[key] + '-next'));
    return box;
  }
  var POS_CTL = ['pos-top-left', 'pos-top-right', 'pos-middle-left', 'pos-middle-right', 'pos-bottom-left', 'pos-bottom-right'];
  var STAB_CTL = ['stab-display', 'stab-quest-list', 'stab-boxes', 'stab-messages', 'stab-help', 'stab-thank-you'];
  var STAB_ID = ['display', 'quest-list', 'boxes', 'messages', 'help', 'thank-you'];
  function ctl(el, id) { if (id) el.setAttribute('data-ctl', id); return el; }

  // 1.5.0: the Settings page has tabs along the top (user sketch design/settings-tabs-sketch-2026-12-04.png): the
  // selected tab joins the panel below like a folder tab. One entry per tab, a name and the function that fills its
  // page; a new tab is one more entry here. Arrow keys / the D-pad: on the tab row Left / Right switch tabs, Down goes
  // into the page; LB / RB switch tabs from anywhere (wrapping, like the quest tabs).
  var SETTINGS_TABS = [
    { name: 'Display', title: 'Colours, text size, full screen', fill: fillDisplay },  // 1.9.0: + UI mod, with both installed
    { name: 'Quest list', title: 'Headings, Ready to turn in, marked items, the search box, the Journal key', fill: fillQuestList },
    { name: 'Boxes', title: 'Where and how long boxes show, group timers, over menu style, merging repeats, game notifications', fill: fillBoxes },
    { name: 'Messages', title: 'Which town, nearby and bounty messages you get', fill: fillMessages },
    { name: 'Help', title: 'Bug report, where QSNO keeps its files, version', fill: fillHelp },  // 1.6.0
    { name: 'Thank You', title: 'The players who reported bugs and suggested features', fill: fillThanks }  // 1.7.0
  ];
  var HELP_TAB = 4;
  var THANKS_TAB = 5;
  // 1.6.0 bug report (MENU-STYLE-GUIDE section 16, as in NPC Builder): paths from the plugin, the yellow status line.
  var reportInfo = null;
  var reportBusy = false;
  var reportText = '';
  var buildVersion = '';
  var resetAsk = false;  // 1.6.0: "Reset to the INI" asks first (checklist item 10)
  var settingsTab = 0;
  var settingsPage = null;  // the page of the selected tab (it scrolls; the tabs, buttons and key reminders stay)

  function group(title) {
    var g = textEl('div', 's-group', '');
    g.appendChild(textEl('h2', '', title));
    settingsPage.appendChild(g);
    return g;
  }

  function setSettingsTab(i, keepRing) {
    var n = SETTINGS_TABS.length;
    settingsTab = ((i % n) + n) % n;
    if (themeListOpen) closeThemeList(false);
    if (binding) send('bind:off');  // 1.7.0-test4
    binding = ''; bindNote = ''; bindRing = '';  // 1.7.0-test3
    resetAsk = false;
    hideTip();
    if (!keepRing) { padRow = 0; padCol = settingsTab; }
    renderSettings();
    if (settingsPage) settingsPage.scrollTop = 0;
  }

  function fillDisplay() {
    settingsPage.appendChild(buildLookGroup());  // 1.2.0
    var size = group('Size');
    size.appendChild(row('Text size', stepper('iTextScale', 100), '',
      'The whole quest overlay grows or shrinks together. With big text the tab column scrolls on its own. The notification boxes have their own size (Boxes tab).'));
    var full = textEl('span', 's-chips', '');
    full.appendChild(toggle('bFullscreen', 'Fill the whole screen', 'The quest overlay covers the screen edge to edge instead of a centred panel', 0));
    size.appendChild(row('Full screen', full, sv('bFullscreen', 0) !== 0 ? 'On: the overlay fills the screen.' : 'Off: a centred panel.'));
    if (sv('bBothHosts', 0) !== 0) fillUiMod();
  }

  // 1.9.0: which mod draws this window and the boxes. Only there when both were found at this game start.
  var UI_MODS = [null,
    { id: 'ui-mod-prisma', name: 'Prisma UI', title: 'The mod QSNO has always run on, and the one it is tested with the most' },
    { id: 'ui-mod-magelight', name: 'Magelight UI', title: 'Right after loading a save, the game\'s own notifications may show for a few seconds' }];
  function fillUiMod() {
    var next = sv('iPageHost', 1) === 2 ? 2 : 1;
    var now = sv('iPageHostNow', 1) === 2 ? 2 : 1;
    var chips = textEl('span', 's-chips', '');
    [1, 2].forEach(function (n) {
      chips.appendChild(ctl(button(UI_MODS[n].name, n === next ? 'on' : '', function () { setSetting('iPageHost', n); }, UI_MODS[n].title), UI_MODS[n].id));
    });
    var r = row('UI mod', chips, next === now ? '' :
      'Restart the game to switch to ' + UI_MODS[next].name + '. Until then ' + UI_MODS[now].name + ' draws this window.',
      'You have both, and either one can draw QSNO\'s window and boxes. A change needs a restart of the game.');
    if (next !== now) r.lastChild.className = 's-hint s-note';
    group('UI mod').appendChild(r);
  }

  // 1.7.0 iItemHighlight 0 / 1 / 2: what each choice does (the tip beside them).
  var MARK_BAR = 'A coloured bar marks items your open quests ask for, in the inventory, container, barter and gift menus (needs SkyUI). ' +
    'It pulses while you still need more of the item (strongest for tracked and pinned quests) and is dim once you have enough. ' +
    'Press your open key on a marked item (not in the gift menu) to see only the quests that want it.';
  var MARK_CHOICES = [
    { id: 'item-highlight-off', name: 'Off', title: 'No item is marked', tip: 'Off: items look as always.' },
    { id: 'item-highlight-menus', name: 'Menus', title: 'A bar in the item menus', tip: MARK_BAR },
    { id: 'item-highlight-quickloot', name: 'Menus + QuickLoot', title: 'A bar in the item menus, a coloured name in QuickLoot IE',
      tip: MARK_BAR }
  ];
  // 1.7.0-test11: what the third choice can do with the QuickLoot IE that is installed (sQuickLoot, from the plugin).
  var QUICKLOOT_TIPS = {
    api: ' In QuickLoot IE the item\'s name is coloured.',
    window: ' In QuickLoot IE the item\'s name is coloured.',
    unsupported: ' QuickLoot IE: not possible with your version. Its window is not one QSNO knows, so only the menus are marked. Versions 3.4 and 4.1 or newer work.',
    none: ' QuickLoot IE is not installed, so this does the same as Menus.'
  };
  function markTip(n) {
    return n !== 2 || markNote(n) ? MARK_CHOICES[n].tip : MARK_BAR + QUICKLOOT_TIPS.api;
  }
  function markNote(n) {  // the third choice does not do all it says: that always shows
    var ql = String(settingsValues.sQuickLoot || '');
    return n === 2 && (ql === 'unsupported' || ql === 'none') ? QUICKLOOT_TIPS[ql].trim() : '';
  }

  function fillQuestList() {
    var listGroup = group('Quest list');
    var listChips = textEl('span', 's-chips', '');
    listChips.appendChild(toggle('bGroupHeadings', 'Group by quest type', 'Headings for Main, Civil War, Daedric, Side, Misc...; click one to fold it'));
    listGroup.appendChild(row('Headings', listChips, '', sv('bGroupHeadings', 1) !== 0 ?
      'Rows leave out their type badge: the heading says it. Pinned quests always come first.' :
      'One flat list; pinned quests still come first.'));
    var readyChips = textEl('span', 's-chips', '');
    readyChips.appendChild(toggle('bShowReady', 'Show ready to turn in', 'A READY tag and a Ready tab for quests you can hand in now'));
    listGroup.appendChild(row('Ready', readyChips, '', sv('bShowReady', 1) !== 0 ?
      'READY: you carry what the turn-in conversation asks for, or the next step hands something over after an earlier one was done. It goes away again while you carry too few. Never for gold or bounties.' :
      'No READY tags and no Ready tab.'));
    // 1.7.0: W A S D as arrow keys (user 2026-12-11, question 17), and the item highlight (ItemHighlight.cpp).
    var wasdChips = textEl('span', 's-chips', '');
    wasdChips.appendChild(toggle('bWasdMoves', 'W, A, S, D move too', 'W, A, S and D work like the arrow keys while the cursor is not in the search box'));
    listGroup.appendChild(row('Moving', wasdChips, '', wasdOn() ?
      'On: W, A, S and D move like the arrow keys. In the search box they are letters, as always.' :
      'Off: only the arrow keys move. Typing any letter goes to the search box.'));
    var mark = Math.max(0, Math.min(2, sv('iItemHighlight', 2)));
    var markChips = textEl('span', 's-chips s-oneline', '');
    MARK_CHOICES.forEach(function (m, n) {
      markChips.appendChild(ctl(button(m.name, n === mark ? 'on' : '', function () { setSetting('iItemHighlight', n); }, m.title), m.id));
    });
    listGroup.appendChild(row('Mark quest items', markChips, markNote(mark), markTip(mark)));

    // 1.7.0: the search box (MENU-STYLE-GUIDE 3.2, 4.3).
    var searchGroup = group('Search');
    var escChips = textEl('span', 's-chips', '');
    escChips.appendChild(toggle('bEscClears', 'Esc clears text', 'Esc (B on a controller) in the search box clears the text first'));
    searchGroup.appendChild(row('Esc', escChips, '', sv('bEscClears', 1) !== 0 ?
      'On: Esc in the search box clears the text first; the next Esc closes the window.' :
      'Off: Esc closes the window at once, even with text in the search box.'));
    var stayChips = textEl('span', 's-chips', '');
    stayChips.appendChild(toggle('bRememberSearch', 'Text stays in Search when window closes', 'The search text, tab and filters are still there when you open the window again', 0));
    searchGroup.appendChild(row('Closing', stayChips, '', sv('bRememberSearch', 0) !== 0 ?
      'On: your search text, tab and filters are still there the next time you open the window.' :
      'Off: the search box is empty and the tabs start fresh every time you open the window.'));

    var keyGroup = group('Journal key');
    // 1.7.0-test3 (user design 2026-12-10): On = QSNO follows the game's Journal key (as always); Off = the Open key row
    // (press-to-bind, iHotkey). Turning it off with no usable Open key yet asks for one first (nothing would open this).
    var matchOn = sv('bInterceptJournalKey', 1) !== 0;
    var gj = scanName(gameJournalScan);
    var matchChips = textEl('span', 's-chips', '');
    matchChips.appendChild(ctl(button('Match vanilla keybind for journal', matchOn ? 'on' : '', function () {
      if (!matchOn) { setSetting('bInterceptJournalKey', 1); return; }
      var hk = sv('iHotkey', 0);
      if (hk && !bindRefusal('open', hk, 0)) setSetting('bInterceptJournalKey', 0);
      else startBinding('open', true);
    }, "The game's Journal key opens this window"), KEY_CTL.bInterceptJournalKey));
    var asksKey = binding === 'open' && bindMatchOff;
    keyGroup.appendChild(row('Match vanilla', matchChips, !asksKey ? '' :
      'Press the key that should open this window instead. Esc cancels.' + (bindNote ? ' ' + bindNote : ''),
      asksKey ? '' : matchOn ? 'On: the game\'s Journal key (' + gj + ') opens this window, also after you change it in the game\'s vanilla Controls menu.' :
      'Off: the Open key below opens this window. ' + gj + ' and the controller\'s Journal button open the game\'s journal again.'));
    var openChips = textEl('span', 's-chips', '');
    if (matchOn && !(binding === 'open')) {
      openChips.appendChild(ctl(button(gj, 'action off-limits s-bind', function () {}, 'Match vanilla keybind for journal is on'), 'open-key'));
    } else {
      openChips.appendChild(bindButton('open', scanName(sv('iHotkey', 0)), 'open-key', 'Click, then press the key that opens this window'));
    }
    var openRow = row('Open key', openChips, binding === 'open' && !bindMatchOff ?
      'Press the new key. Esc cancels.' + (bindNote ? ' ' + bindNote : '') :
      matchOn ? 'Turn off Match vanilla keybind for journal to pick another key.' :
      'Click it, then press a key. The game still sees this key too: pick one the game does not use.');
    if (bindNote && binding === 'open') openRow.lastChild.className = 's-hint s-note';
    keyGroup.appendChild(openRow);
    var keyChips = textEl('span', 's-chips', '');
    keyChips.appendChild(toggle('bOpenOnMap', 'Open on the world map too', 'On the world map the Journal key opens this list instead of the game\'s journal; Show on map then moves the open map'));
    keyGroup.appendChild(row('World map', keyChips, sv('bOpenOnMap', 1) !== 0 ? 'Takes effect at the next key press.' : 'On the map the key opens the game\'s own journal.'));
  }

  function fillBoxes() {
    var captureOn = sv('bCaptureEnabled', 1) !== 0;
    // 0.16.0: with game notifications on, quest messages always use boxes (the game's own line would be caught anyway).
    var boxesOn = sv('iBoxStyle', 1) !== 0 || captureOn;

    var look = group('Boxes');
    var style = textEl('span', 's-chips', '');
    if (captureOn) {
      var why = 'Game notifications are on: quest messages always use boxes';
      style.appendChild(ctl(button('Quest boxes', 'on off-limits', function () {}, why), 'box-style-boxes'));
      style.appendChild(ctl(button("The game's own text (top left)", 'off-limits', function () {}, why), 'box-style-game'));
      look.appendChild(row('Style', style, 'Greyed out: game notifications are on (below), so quest messages always use boxes.'));
    } else {
      style.appendChild(ctl(button('Quest boxes', boxesOn ? 'on' : '', function () { setSetting('iBoxStyle', 1); }), 'box-style-boxes'));
      style.appendChild(ctl(button("The game's own text (top left)", boxesOn ? '' : 'on', function () { setSetting('iBoxStyle', 0); }), 'box-style-game'));
      look.appendChild(row('Style', style));
    }
    var screen = textEl('div', 's-screen', '');
    screen.appendChild(textEl('span', 's-mid', 'screen'));
    var pos = sv('iBoxPosition', 1);
    POSITIONS.forEach(function (name, i) {
      screen.appendChild(ctl(button(name, 'p' + i + (i === pos ? ' on' : ''), function () { setSetting('iBoxPosition', i); }), POS_CTL[i]));
    });
    look.appendChild(row('Position', screen, boxesOn ? '' : 'Only for the boxes.',
      boxesOn ? 'Boxes slide in from that side and read oldest to newest, top to bottom. Game notifications use the same spot.' : ''));
    look.appendChild(row('Size', stepper('iBoxScale', 100), 'The boxes only; the quest overlay\'s text size is on the Display tab.'));
    look.appendChild(row('Most boxes at once', stepper('iMaxBoxes', 5), '', 'More wait their turn: then the oldest leaves early, one a second. None is dropped.'));

    // 1.5.0 R2: every timer in one place (user: players may not know game lines have their own), and Group timers.
    var times = group('How long boxes stay');
    var grouped = sv('bGroupTimers', 1) !== 0;
    var groupChips = textEl('span', 's-chips', '');
    groupChips.appendChild(toggle('bGroupTimers', 'Group timers', 'One time for every kind of box: quest boxes, bounty boxes and game lines'));
    times.appendChild(row('Timers', groupChips, '', grouped ?
      'On: "Each quest box stays" sets every kind of box. The other two are greyed out.' :
      'Off: quest boxes, game lines and bounty boxes each have their own time.'));
    times.appendChild(row('Each quest box stays', stepper('iBoxSeconds', 8), '', grouped ?
      'Every box: quest boxes, game lines and bounty boxes. Its clock runs only while it is on screen.' :
      'Arriving, leaving, nearby and quest updates. Its clock runs only while it is on screen.'));
    times.appendChild(row('Each game line stays', grouped ? greyStepper('iBoxSeconds', 8, 'game-line-secs') : stepper('iLineSeconds', 6),
      grouped ? 'Greyed out: Group timers is on.' : '', grouped ? '' :
      "The game's own lines (items added, saving, other mods' messages)." +
      (b612Present ? " Lines that B612 handles (the Feeding Perk) stay the game's own text." : '')));
    times.appendChild(row('Each bounty box stays', grouped ? greyStepper('iBoxSeconds', 8, 'bounty-secs') : stepper('iBountySeconds', 8),
      grouped ? 'Greyed out: Group timers is on.' : 'Bounty changes and "Wanted" on arrival.'));
    times.appendChild(row('Min time on screen', stepper('iMinBoxSeconds', 3), '', 'How long a box stays before a waiting one may push it off.' +
      (sv('bLongNoteTime', 1) !== 0 ? ' Long boxes get a little more by themselves (at most 30 s).' : '') + ' Missed one? The Notifications tab lists them all.'));
    // 1.5.0 R3: the long-text extra time (and the game-line merge hold) can be switched off.
    var longChips = textEl('span', 's-chips', '');
    longChips.appendChild(toggle('bLongNoteTime', '+Time for long notes', 'Long boxes stay a little longer by themselves, so you can read them'));
    times.appendChild(row('Long notes', longChips, '', sv('bLongNoteTime', 1) !== 0 ?
      'On: a box with more than 8 words stays 0.3 s longer per extra word (at most 30 s), and a game line stays 3 s more when nothing waits, so a repeat can still merge into it.' :
      'Off: every box stays exactly its timer above. Repeats of a game line then merge only while its box is still up.'));

    var when = group('When boxes show');
    // 1.5.0 R2: "Over menu style" #1 #2 #3 replaces the 1.5.0 on/off (bBoxesOverMenus 0 = #1, 1 = #2).
    var style3 = Math.max(1, Math.min(3, sv('iOverMenuStyle', 1)));
    var overChips = textEl('span', 's-chips s-nums', '');
    [1, 2, 3].forEach(function (n) {
      overChips.appendChild(ctl(button('#' + n, 's-num' + (n === style3 ? ' on' : ''), function () { setSetting('iOverMenuStyle', n); }, OVER_TITLES[n]), 'over-menu-' + n));
    });
    when.appendChild(row('Over menu style', overChips, '', OVER_TIPS[style3]));
    var mergeChips = textEl('span', 's-chips', '');
    mergeChips.appendChild(toggle('bMergeSame', 'Merge identical boxes', 'A box with exactly the same text as one on screen gets a count instead of a new box'));
    when.appendChild(row('Repeats', mergeChips, '', sv('bMergeSame', 1) !== 0 ?
      'On: the same text again shows as one box with a count, like "(x3)", and its time starts over. Different text (another item, another quest) stays a separate box. Bounty boxes count up instead: a new bounty in a hold whose bounty box is still up updates that box.' :
      'Off: every notification gets its own box.'));

    // 1.7.0: a keyboard key closes the oldest box (test3: press-to-bind, default Shift + the open key, an Off choice;
    // test6: the clash check only warns, never turns it off); a controller combo the player picks does the same.
    var close = group('Closing boxes early');
    var keyOn = sv('bKeyDismiss', 1) !== 0;
    var cc = closeCombo();
    var cname = comboName(cc.scan, cc.mod);
    var clashWith = String(settingsValues.sClashWith || '');
    var checked = Number(settingsValues.iClashCombo);
    var checking = cc.scan && (keyOn || sv('bKeyOffByCheck', 0) !== 0) && checked !== cc.mod * 0x100 + cc.scan;
    var onOpenKey = cc.scan === openScan();
    var keyChips = textEl('span', 's-chips', '');
    keyChips.appendChild(bindButton('close', cc.scan ? cname : comboName(sv('iDismissKey', 0) || openScan(), sv('iDismissMod', 1)),
      'close-key', 'Click, then press the key (Shift+ / Alt+ / Ctrl+ key accepted)'));
    keyChips.appendChild(ctl(button('Off', keyOn ? '' : 'on', function () { setSetting('bKeyDismiss', keyOn ? 0 : 1); },
      keyOn ? 'The keyboard does not close boxes' : 'Turn the close key on again'), KEY_CTL.bKeyDismiss));
    keyChips.appendChild(textEl('span', 's-tip', 'Shift+ / Alt+ / Ctrl+ key accepted'));
    var keyHint = binding === 'close' ? 'Press the new key for closing boxes, with Shift, Ctrl or Alt if you like. Esc cancels.' +
        (bindNote ? ' ' + bindNote : '') :
      !keyOn ? 'Off: the keyboard does not close boxes.' :
      !cc.scan ? 'Pick a key: ' + scanName(openScan()) + ' alone opens this window.' :
      checking ? 'Checking whether another mod uses ' + cname + '\u2026' :
      clashWith ? 'Note: ' + clashWith + ' also uses ' + cname + ', so one press may do both.' : '';
    var keyTip = binding === 'close' || !keyOn || !cc.scan ? '' :
      'On: ' + cname + ' closes the oldest box on screen, one per press, while this window is closed. A little card on that box shows the key.' +
        (onOpenKey ? ' It never opens this window, also while you sprint.' : ' With no box on screen ' + cname + ' does what it always did.');
    var keyRow = row('Keyboard', keyChips, keyHint, keyTip);
    if (bindNote && binding === 'close') keyRow.lastChild.className = 's-hint s-note';
    close.appendChild(keyRow);
    var hold = sv('iDismissPadHold', 0), press = sv('iDismissPadPress', 0);
    var padOn = hold > 0 && press > 0 && hold !== press;
    var halfPad = !padOn && (hold > 0 || press > 0);
    close.appendChild(row('Controller: hold', padPicker('iDismissPadHold', 'iDismissPadPress'),
      halfPad ? 'Pick both buttons: until then the controller does not close boxes.' : '', halfPad ? '' : padOn ?
      'Hold ' + PAD_BUTTONS[hold] + ', then press ' + PAD_BUTTONS[press] + ': the oldest box closes. ' + PAD_BUTTONS[hold] +
        ' still does its own action; ' + PAD_BUTTONS[press] + ' does nothing else while ' + PAD_BUTTONS[hold] + ' is held.' :
      'Off. Pick a button to hold and a button to press, like Shift + a key. LS click + RS click is a good pair: pressing both sticks does nothing else in the game.'));
    close.appendChild(row('Controller: then press', padPicker('iDismissPadPress', 'iDismissPadHold'),
      'In menus both buttons work as before.'));

    var game = group('Game notifications');
    var gameChips = textEl('span', 's-chips', '');
    gameChips.appendChild(toggle('bCaptureEnabled', "Show the game's notifications as boxes",
      "The game's white top-left lines (items added, saving, other mods' messages) become boxes in the same stack", 1));
    var gameHint = captureOn && captureHooked ? "On: the game's lines are boxes, in the same stack as the quest boxes." :
      captureOn ? 'Takes effect after you restart the game.' :
      captureHooked ? 'Off: the game shows its own lines again, from now on. (The hook stays in, doing nothing, until you restart.)' :
      "Off: the game shows its own white lines.";
    var restart = captureOn && !captureHooked;
    var gameRow = row('Notifications', gameChips, restart ? gameHint : '', restart ? '' : gameHint);
    if (restart) gameRow.lastChild.className = 's-hint s-note';
    game.appendChild(gameRow);
  }

  function fillMessages() {
    var captureOn = sv('bCaptureEnabled', 1) !== 0;
    var which = group('Which messages');
    var chipsRow = textEl('span', 's-chips', '');
    chipsRow.appendChild(toggle('bNotifyArrive', 'Arriving in a town', 'Quests with work in the town, city or dungeon you walk into'));
    chipsRow.appendChild(toggle('bNotifyLeave', 'Leaving a town', 'Quests still open in the place you leave'));
    chipsRow.appendChild(toggle('bNotifyNearby', 'Nearby (distance)', 'Outdoors, an open objective within the distance below'));
    chipsRow.appendChild(toggle('bNotifyUpdates', 'Quest updates here', 'A quest updates and its new objective is in this town or within the distance'));
    chipsRow.appendChild(toggle('bNearbyIncludeMisc', 'Include Misc quests', 'Radiant favours and other Misc quests count too'));
    which.appendChild(row('Show', chipsRow));
    which.appendChild(row('Nearby means within', stepper('iNearbyRadius', 300), 'One map cell is about 58 m.'));
    which.appendChild(row('Same town message again after', stepper('iNearbyCooldown', 90), 'Stops repeats when you step out and back in.'));

    // 1.3.0: the bounty boxes ([Crime] in the INI).
    var crime = group('Crime');
    var crimeChips = textEl('span', 's-chips', '');
    crimeChips.appendChild(toggle('bNotifyBountyArrive', 'Arriving with a bounty', 'In a town of a hold where you have a bounty: "Wanted · The Rift, Bounty: 50 gold"'));
    crimeChips.appendChild(toggle('bNotifyBountyChange', 'Bounty changes', 'When a crime, a fine, jail or a quest changes your bounty (2 s after the last change)'));
    crime.appendChild(row('Show', crimeChips, '', sv('bNotifyBountyChange', 1) !== 0 ?
      (captureOn ? "The game's own bounty line is replaced by the box." : 'An arrival box shows at most once per town every ' + sv('iNearbyCooldown', 90) + ' s, like the town messages.') :
      'Bounty changes off: your bounty is not checked at all.'));
  }

  // 1.6.0: Settings > Help. The bug report box first (explanation, privacy, the window note, the four buttons, the
  // yellow status line, where to send it), then where the files are, then the version.
  function para(text, cls) { return textEl('p', 's-text' + (cls ? ' ' + cls : ''), text); }
  function pathOf(key) { return reportInfo && reportInfo[key] ? String(reportInfo[key]) : '(shown in the game)'; }
  var CRASH_LOGGER_HINT = 'No Crash Logger files found. Crash Logger is recommended: with it installed, QSNO can tell ' +
    'you when a crash involved QSNO, and bug reports include the crash logs.';
  function fillHelp() {
    var bug = group('Bug report');
    bug.appendChild(para('Something went wrong with QSNO, or the game crashed? Create bug report copies everything needed to look into it ' +
      'into a new dated folder: QSNO\'s own log of this and the previous game launch, the three newest Crash Logger files and a ' +
      'summary.txt (the versions of QSNO, Skyrim, SKSE and the UI mod that draws this window, your QSNO settings, and whether QSNO is in each crash\'s call ' +
      'stack). It also packs them into one .zip and shows it in Windows Explorer: that one file is all you need to send.'));
    bug.appendChild(para('Privacy: the files hold Windows paths; your Windows user name in them is replaced by <user>. Crash logs also ' +
      'list every loaded mod and DLL and your PC\'s CPU, GPU and memory. No save files and no other mods\' logs are collected.', 's-caution'));
    bug.appendChild(para('Heads up: Create bug report, Report on GitHub and the two Open folder buttons open a window outside the game ' +
      '(Windows Explorer or your web browser), and Windows may switch you to it. To get back, click the game or press Alt+Tab.', 's-caution'));
    var buttons = textEl('div', 's-chips s-report', '');
    var create = button('Create bug report', 'action', function () {
      if (reportBusy) return;
      reportBusy = true;
      create.disabled = true;
      setReportText('Writing the bug report\u2026');
      armClickGuard();
      send('bugreport');
    }, 'Copies the logs and crash files into a dated folder and one .zip, then shows the .zip in Windows Explorer');
    create.id = 's-report-create';
    ctl(create, 'bug-report-create');
    create.disabled = reportBusy;
    buttons.appendChild(create);
    buttons.appendChild(ctl(button('Report on GitHub', 'action', function () { armClickGuard(); send('openfolder:github'); },
      'Opens a new issue on QSNO\'s GitHub page in your web browser'), 'bug-report-github'));
    buttons.appendChild(ctl(button('Open reports folder', '', function () { armClickGuard(); send('openfolder:reports'); }, 'Opens the QSNO Reports folder in Windows Explorer'), 'open-reports-folder'));
    buttons.appendChild(ctl(button('Open log folder', '', function () { armClickGuard(); send('openfolder:logs'); }, 'Opens the folder with QSNO\'s log and the Crash Logger files'), 'open-log-folder'));
    bug.appendChild(buttons);
    var st = para(reportText, 's-caution s-status');
    st.id = 's-report-status';
    st.setAttribute('role', 'status');
    bug.appendChild(st);
    // 1.7.0: no crash-*.log in the SKSE log folder: say why the notice and the crash part of a report stay empty.
    if (reportInfo && reportInfo.crashCount === 0) {
      var hint = para(CRASH_LOGGER_HINT, 's-hint');
      hint.id = 's-crash-logger-hint';
      bug.appendChild(hint);
    }
    bug.appendChild(para('Where to send it: Report on GitHub opens a new issue on QSNO\'s GitHub page; drag the .zip into it. No GitHub ' +
      'account? Post on the bug / issue tab of the site you downloaded QSNO from, with a link to the .zip (Google Drive, Dropbox).', 's-hint'));

    var where = group('Where QSNO keeps its files');
    var ul = textEl('ul', 's-paths', '');
    [['QSNO\'s log (starts fresh at every game launch): ', 'log'], ['The previous launch\'s log: ', 'previousLog'],
      ['Crash Logger files (crash-<date>.log): ', 'crashes'], ['Bug reports: ', 'reports'], ['Your Settings page choices: ', 'settings']].forEach(function (p) {
      var li = textEl('li', '', p[0]);
      li.appendChild(textEl('span', 's-path', pathOf(p[1])));
      ul.appendChild(li);
    });
    where.appendChild(ul);

    var about = group('About');
    about.appendChild(para('Quest Search and Notification Overlay (QSNO)' + (buildVersion ? ', version ' + buildVersion : '') +
      '. Settings apply to every save and every character.'));
  }

  // 1.7.0 Thank You tab: two lists side by side, a line between them, each its own scroll window (a ring stop: Up /
  // Down scroll it, Left / Right switch lists). The words come from thanks.txt beside the page (the plugin reads it when
  // the tab opens: send('thanks') -> qsoThanks(text)), so a new name needs no DLL build.
  var thanks = null;  // {intro, lists: [{title, people: [{name, lines: []}]}]}; null = not read yet
  function parseThanks(text) {
    var out = { intro: '', lists: [] };
    var section = null;
    var byName = {};
    String(text || '').split(/\r?\n/).forEach(function (raw) {
      var line = raw.trim();
      if (!line || line.charAt(0) === '#') return;
      var head = /^\[(.+)\]$/.exec(line);
      if (head) {
        if (/^intro$/i.test(head[1].trim())) { section = 'intro'; return; }
        section = { title: head[1].trim(), people: [] };
        out.lists.push(section);
        byName = {};
        return;
      }
      if (section === 'intro') { out.intro += (out.intro ? ' ' : '') + line; return; }
      if (!section) return;
      var bar = line.indexOf('|');
      var name = (bar < 0 ? line : line.slice(0, bar)).trim();
      var what = bar < 0 ? '' : line.slice(bar + 1).trim();
      if (!name) return;
      var person = byName[name.toLowerCase()];
      if (!person) { person = { name: name, lines: [] }; byName[name.toLowerCase()] = person; section.people.push(person); }
      if (what) person.lines.push(what);
    });
    return out;
  }
  window.qsoThanks = function (json) {
    var text = '';
    try { text = JSON.parse(json); } catch (e) { text = String(json || ''); }
    thanks = parseThanks(text);
    if (settingsOpen && settingsTab === THANKS_TAB) renderSettings();
  };
  function paintThanksMore(box, more) {
    more.hidden = box.scrollHeight - box.clientHeight - box.scrollTop <= 4;
  }
  function fillThanks() {
    if (thanks === null) {
      settingsPage.appendChild(para('Loading the names\u2026', 's-hint'));
      thanks = { intro: '', lists: [], loading: true };
      send('thanks');
      return;
    }
    if (thanks.loading) { settingsPage.appendChild(para('Loading the names\u2026', 's-hint')); return; }
    if (thanks.intro) settingsPage.appendChild(para(thanks.intro, 's-thanks-intro'));
    if (!thanks.lists.length) {
      settingsPage.appendChild(para('The list of names could not be read (thanks.txt is missing next to the page).', 's-caution'));
      return;
    }
    var both = textEl('div', 's-row s-thanks', '');
    thanks.lists.slice(0, 2).forEach(function (list, i) {
      var col = textEl('div', 's-thanks-col' + (i ? ' s-thanks-right' : ''), '');
      col.appendChild(textEl('h2', 's-thanks-title', list.title));
      var box = ctl(textEl('div', 's-thanks-list', ''), i ? 'thanks-right' : 'thanks-left');
      box.setAttribute('tabindex', '-1');
      if (!list.people.length) box.appendChild(para('No names yet.', 's-hint'));
      list.people.forEach(function (p) {
        var who = textEl('div', 's-thanks-person', '');
        who.appendChild(textEl('div', 's-thanks-name', p.name));
        p.lines.forEach(function (l) { who.appendChild(textEl('div', 's-thanks-line', l)); });
        box.appendChild(who);
      });
      col.appendChild(box);
      var more = textEl('div', 's-thanks-more', '\u25BE more \u25BE');
      col.appendChild(more);
      box.addEventListener('scroll', function () { paintThanksMore(box, more); });
      setTimeout(function () { paintThanksMore(box, more); }, 0);
      both.appendChild(col);
    });
    settingsPage.appendChild(both);
  }
  // The ring is on a thanks list: Up / Down (and LT / RT, the right stick) scroll it; Up at its top leaves for the tabs.
  function thanksScroll(box, action) {
    var step = 60;
    if (action === 'up') { if (box.scrollTop <= 0) return false; box.scrollTop -= step; }
    else if (action === 'down') box.scrollTop += step;
    else if (action === 'pageUp') box.scrollTop -= box.clientHeight;
    else if (action === 'pageDown') box.scrollTop += box.clientHeight;
    else if (action === 'home') box.scrollTop = 0;
    else if (action === 'end') box.scrollTop = box.scrollHeight;
    else if (action.indexOf('scroll:') === 0) box.scrollTop += Number(action.slice(7)) || 0;
    else return false;
    return true;
  }

  function setReportText(text) {
    reportText = text;
    var st = document.getElementById('s-report-status');
    if (st) st.textContent = text;
  }

  window.qsoReport = function (json) {
    var r = {};
    try { r = JSON.parse(json || '{}'); } catch (e) { return; }
    reportBusy = !!r.busy;
    setReportText(String(r.text || ''));
    var b = document.getElementById('s-report-create');
    if (b) b.disabled = reportBusy;
  };

  // 1.6.0 Reset to the INI asks first, the safe answer ringed (MENU-STYLE-GUIDE 10.6).
  function askReset() {
    resetAsk = true;
    renderSettings();
    var rows = padRows();
    padRow = rows.length - 1;
    padCol = 0;  // "No, keep them"
    paintPadFocus();
  }
  function answerReset(yes) {
    resetAsk = false;
    if (yes) send('settings:reset');
    renderSettings();
    var rows = padRows();
    padRow = rows.length - 1;
    padCol = 1;  // back on Reset to the INI
    paintPadFocus();
  }

  function keyHint(cls, keys, text) {
    var s = textEl('span', cls, '');
    keys.forEach(function (k) { s.appendChild(textEl('kbd', '', k)); });
    s.appendChild(document.createTextNode(' ' + text));
    return s;
  }

  function renderSettings() {
    var keepScroll = settingsPage ? settingsPage.scrollTop : 0;
    var tipAgain = tipBy === 'ring' && tipRow ? -1 : tipIndex(tipRow || tipWait);  // the mouse's tip stays after a click
    hideTip();
    while (settingsEl.firstChild) settingsEl.removeChild(settingsEl.firstChild);
    themeListOpen = false;

    var bar = textEl('div', 's-tabbar', '');
    bar.setAttribute('role', 'tablist');
    SETTINGS_TABS.forEach(function (t, i) {
      var b = ctl(button(t.name, 's-tab' + (i === settingsTab ? ' on' : ''), function () { setSettingsTab(i); }, t.title), STAB_CTL[i]);
      b.setAttribute('role', 'tab');
      b.setAttribute('aria-selected', i === settingsTab ? 'true' : 'false');
      bar.appendChild(b);
    });
    settingsEl.appendChild(bar);

    settingsPage = textEl('div', 's-page', '');
    settingsPage.setAttribute('role', 'tabpanel');
    settingsEl.appendChild(settingsPage);
    SETTINGS_TABS[settingsTab].fill();
    if (settingsPage.querySelector('.s-theme')) paintPicker();

    var actions = textEl('div', 's-actions', '');
    if (resetAsk) {  // 1.6.0
      actions.appendChild(ctl(button('No, keep them', 'action', function () { answerReset(false); }), 'no-keep'));
      actions.appendChild(ctl(button('Yes, reset', 's-danger', function () { answerReset(true); }), 'yes-reset'));
      actions.appendChild(textEl('span', 's-confirm', 'Forget every choice made on these pages and use QuestSearchOverlay.ini again? There is no undo.'));
    } else {
      actions.appendChild(ctl(button('Show test notifications', 'action', function () { send('toasttest'); },
        'Closes this and shows three sample boxes in the game, as they will look'), 'test-notifications'));
      actions.appendChild(ctl(button('Reset to the INI', 'action', askReset,
        'Forget the choices made here and use QuestSearchOverlay.ini again (asks first)'), 'reset-ini'));
      actions.appendChild(ctl(button('Back to quests', 'action', function () { showSettings(false); focusBox(); }), 'back-to-quests'));
    }
    var saved = textEl('span', '', '');
    saved.id = 's-saved';
    actions.appendChild(saved);
    settingsEl.appendChild(actions);
    settingsPage.appendChild(textEl('p', 's-where', 'Saved in My Games\\Skyrim Special Edition\\SKSE\\QuestSearchOverlay_Settings.ini, for every profile and character.'));

    // Key reminders along the bottom, like the quest list's (keyboard or pad, whichever is in use).
    var keys = textEl('footer', 's-keys', '');
    var moveHint = keyHint('k-key', ['↑', '↓', '←', '→'], 'move');
    if (wasdOn()) {
      var also = textEl('span', '', ' or ');
      ['W', 'A', 'S', 'D'].forEach(function (key) { also.appendChild(textEl('kbd', '', key)); });
      moveHint.insertBefore(also, moveHint.lastChild);
    }
    keys.appendChild(moveHint);
    keys.appendChild(keyHint('k-key', ['←', '→'], 'on the tabs: switch tab'));
    keys.appendChild(keyHint('k-key', ['Enter'], 'or click: change'));
    keys.appendChild(keyHint('k-key', ['Esc'], 'back to the quests'));
    keys.appendChild(keyHint('k-key', [keyLabel(journalCode) || 'J'], 'close'));
    if (settingsTab === THANKS_TAB) {  // 1.7.0: the two lists scroll
      keys.appendChild(keyHint('k-key', ['↑', '↓'], 'on a list: scroll'));
      keys.appendChild(keyHint('k-pad', ['D-pad', 'RS'], 'on a list: scroll'));
    }
    keys.appendChild(keyHint('k-pad', ['D-pad', 'LS'], 'move'));
    keys.appendChild(keyHint('k-pad', ['LB', 'RB'], 'tabs'));
    keys.appendChild(keyHint('k-pad', ['A'], 'change'));
    keys.appendChild(keyHint('k-pad', ['B'], 'or'));
    keys.lastChild.appendChild(textEl('kbd', '', 'Back'));
    keys.lastChild.appendChild(document.createTextNode(' back to the quests'));
    settingsEl.appendChild(keys);

    // 1.5.0 R2: a tab whose page scrolls says so (the Boxes tab's last rows were missed below the fold): a bar along
    // the page's bottom edge, "More below", until the page is scrolled to its end.
    var more = textEl('div', 's-more', '\u25BE More below: scroll down \u25BE');
    more.hidden = true;
    settingsEl.insertBefore(more, actions);
    settingsPage.addEventListener('scroll', paintMoreBelow);

    settingsPage.scrollTop = keepScroll;
    paintMoreBelow();
    if (tipAgain >= 0) showTip(settingsPage.querySelectorAll('.s-row')[tipAgain], 'mouse');
    if (padMode || keyNav) paintPadFocus();  // 1.1.0: keep the pad focus ring after a re-render
  }

  window.addEventListener('resize', function () { if (settingsOpen) paintMoreBelow(); });
  function paintMoreBelow() {
    var more = settingsEl.querySelector('.s-more');
    if (!more || !settingsPage) return;
    var below = settingsPage.scrollHeight - settingsPage.clientHeight - settingsPage.scrollTop > 4;
    more.hidden = !below;
    settingsPage.classList.toggle('scrolls', settingsPage.scrollHeight > settingsPage.clientHeight + 4);
    if (tipRow && tipBy === 'mouse' && Math.abs(settingsPage.scrollTop - tipScroll) > 1) hideTip();  // another row is under the mouse
    else placeTip();
  }

  function showSettings(on) {
    untrackAskEnd();
    hideTip();
    if (!on && settingsOpen) {  // 1.2.0: an open preset list goes back to the preset from before; a flick is saved now
      if (binding) send('bind:off');  // 1.7.0-test4
      binding = ''; bindNote = ''; bindRing = '';  // 1.7.0-test3
      if (themeListOpen) closeThemeList(false);
      resetAsk = false;
      flushThemeSave();
    }
    if (on && !settingsOpen) { padRow = 0; padCol = settingsTab; }  // 1.5.0: the ring starts on the selected tab
    settingsOpen = !!on;
    settingsEl.hidden = !settingsOpen;
    panel.classList.toggle('settings-open', settingsOpen);
    titleEl.textContent = settingsOpen ? 'Settings' : 'Quests';
    gearButton.textContent = settingsOpen ? 'Quests' : 'Settings';
    if (settingsOpen) { search.blur(); renderSettings(); }
    else { footer.style.minHeight = ''; paintFooter(); }
  }

  window.qsoSettings = function (json) {
    if (!window.qsoSettingsUpdate(json)) return;
    var saved = document.getElementById('s-saved');
    if (saved) saved.textContent = 'Back to the INI values.';
  };
  // 1.7.0-test3: new values from the plugin without the "Back to the INI values." line (the clash check's result)
  window.qsoSettingsUpdate = function (json) {
    try { settingsValues = JSON.parse(json || '{}'); } catch (e) { return false; }
    applySavedTheme();  // 1.2.0: Reset to the INI changes the colours at once
    applyDisplay();  // 1.5.0
    if (!binding) followOpenKey();
    if (settingsOpen) renderSettings();
    return true;
  };

  // ======== 1.2.0 Look -> Colours: the colour presets (DESIGN-PRESETS.md section 3) ========
  // The presets, derive() and qsoTheme(id) live in boxes.js (both pages load it). Closed control: Left / Right (D-pad,
  // the arrow keys, the wheel, ‹ ›) flick to the previous / next preset live, wrapping; saved 0.4 s after the last flick.
  // A / Enter / a click on the name opens the grouped list: Up / Down (the wheel) move one preset live and stop at the
  // ends; LB / RB, LT / RT, PgUp / PgDn jump a group; Home / End the first / last; a letter the next name with it; A /
  // Enter / a click keeps it (saved at once); B / Esc goes back to the preset from before; a click outside keeps it.
  // Hovering a row only highlights it. Saved as settings:iTheme=<id> with the other Settings-page values.
  var themeListOpen = false;
  var themeHl = 0;          // the highlighted preset in the open list
  var themeBefore = 0;      // the preset when the list was opened
  var themeSaved = 0;       // the value the plugin has
  var themeSaveTimer = 0;
  var THEMES = window.qsoThemes || null;

  function themeCur() { return THEMES ? THEMES.current() : 0; }
  // 1.5.0 accessibility (player request, EliasMrDarkness: big text for a TV from a distance). iTextScale sizes the whole
  // overlay at once: every size in overlay.css is in rem, so the root size is the one knob (as in NPC Builder's Options ->
  // Text size). 100% = the old clamp(15px, 0.94vw, 30px). bFullscreen: the panel fills the screen. The notification
  // boxes keep their own size (boxes.js sizes them from the screen and iBoxScale, not from the root).
  function applyDisplay() {
    var scale = Math.max(70, Math.min(200, sv('iTextScale', 100)));  // 1.6.0: from 70 (MENU-STYLE-GUIDE 8.1)
    var base = typeof window.qsoBasePx === 'function' ? window.qsoBasePx() : 18;
    document.documentElement.style.fontSize = (base * scale / 100).toFixed(2) + 'px';
    // 1.6.0: below 100% only the text shrinks; the panel keeps its 100% size (74rem at 100%), no empty margins.
    panel.style.minWidth = scale < 100 ? Math.round(Math.min(base * 74, window.innerWidth * 0.94)) + 'px' : '';
    panel.classList.toggle('full', sv('bFullscreen', 0) !== 0);
    panel.classList.toggle('big-text', scale >= 150);
    window.qsoLooks.measure();  // 1.8.0: a look pins its line heights to the text size
  }
  window.addEventListener('resize', applyDisplay);

  function applySavedTheme() {
    window.qsoLooks.use(settingsValues);  // 1.8.0: first the look, then its colours or the preset
    themeSaved = window.qsoLooks.theme(settingsValues);
    if (typeof window.qsoTheme === 'function') window.qsoTheme(themeSaved);
  }
  function sendTheme(id) {
    if (themeSaveTimer) { clearTimeout(themeSaveTimer); themeSaveTimer = 0; }
    if (id === themeSaved) return;
    themeSaved = id;
    send('settings:' + window.qsoLooks.picked(settingsValues, id));  // iTheme=<id>; 1.8.0: or the look's own colours
    var saved = document.getElementById('s-saved');
    if (saved) {
      saved.textContent = 'Saved.';
      if (savedTimer) clearTimeout(savedTimer);
      savedTimer = setTimeout(function () { saved.textContent = ''; }, 1600);
    }
  }
  function flushThemeSave() { if (themeSaveTimer) sendTheme(themeCur()); }
  // how: 'later' = save after 400 ms of quiet (flicking), 'now', 'none' (a preview inside the open list)
  function setTheme(id, how) {
    if (typeof window.qsoTheme === 'function') window.qsoTheme(id);
    if (how === 'now') sendTheme(id);
    else if (how === 'later') {
      if (themeSaveTimer) clearTimeout(themeSaveTimer);
      themeSaveTimer = setTimeout(function () { themeSaveTimer = 0; sendTheme(themeCur()); }, 400);
    }
    paintPicker();
  }
  function themeStep(dir) {  // closed control: wraps round
    var ids = THEMES.order(), at = ids.indexOf(themeCur()) + dir;
    return ids[(at + ids.length) % ids.length];
  }
  function themeSwatch(p) {
    var sw = textEl('span', 's-th-swatch', '');
    sw.style.background = 'linear-gradient(90deg, ' + p.bg + ' 50%, ' + p.acc + ' 50%)';
    return sw;
  }
  function themeLabel(p) { return p.name + (p.id === 0 ? ' (default)' : ''); }

  function buildLookGroup() {
    var g = textEl('div', 's-group s-look', '');
    g.appendChild(textEl('h2', '', 'Look'));
    window.qsoLooks.rows(g, settingsValues, { row: row, button: button, ctl: ctl, set: setSetting });  // 1.8.0
    if (!THEMES) return g;
    var r = textEl('div', 's-row s-look-row', '');
    r.appendChild(textEl('span', 's-label', 'Colours'));
    var box = textEl('div', 's-theme', '');
    box.id = 's-theme';
    box.setAttribute('data-ctl', 'colours-picker');  // rc4: one ring stop (its three buttons count as it)
    var prev = textEl('button', 's-th-step', '\u2039');
    prev.type = 'button'; prev.title = 'Previous preset';
    var name = textEl('button', 's-th-name', '');
    name.type = 'button'; name.title = 'Open the list';
    name.appendChild(textEl('span', 's-th-sw', ''));
    name.appendChild(textEl('span', 's-th-label', ''));
    name.appendChild(textEl('span', 's-th-arrow', '\u25BC'));
    var next = textEl('button', 's-th-step', '\u203A');
    next.type = 'button'; next.title = 'Next preset';
    [prev, name, next].forEach(function (b) { b.addEventListener('mousedown', function (e) { e.preventDefault(); }); });
    prev.addEventListener('click', function () { setTheme(themeStep(-1), 'later'); });
    next.addEventListener('click', function () { setTheme(themeStep(1), 'later'); });
    name.addEventListener('click', function () { if (themeListOpen) closeThemeList(true); else openThemeList(); });
    box.appendChild(prev); box.appendChild(name); box.appendChild(next);
    box.addEventListener('wheel', function (e) {
      e.preventDefault(); e.stopPropagation();
      if (themeListOpen) return;
      setTheme(themeStep(e.deltaY > 0 ? 1 : -1), 'later');
    }, { passive: false });
    r.appendChild(box);
    addTip(r, 'Wheel, \u2039 \u203A or Left / Right flick through the presets; click or Enter (A) for the list. The notification boxes follow.');
    var list = textEl('div', 's-theme-list', '');
    list.id = 's-theme-list';
    list.hidden = true;
    list.addEventListener('wheel', function (e) { e.preventDefault(); e.stopPropagation(); themeListMove(e.deltaY > 0 ? 1 : -1); }, { passive: false });
    r.appendChild(list);
    g.appendChild(r);
    // A sample: a selected, tracked quest row with its tags, and a notification box, to judge a preset on this page.
    var sr = textEl('div', 's-row', '');
    sr.appendChild(textEl('span', 's-label', ''));
    var sample = textEl('div', 's-sample', '');
    var q = textEl('div', 'quest sel tracked', '');
    var head = textEl('div', 'head', '');
    head.appendChild(textEl('span', 'name', 'The Golden Claw'));
    var tags = textEl('span', 'tags', '');
    tags.appendChild(textEl('span', 'tag tag-new', 'New'));
    tags.appendChild(textEl('span', 'tag tag-tracked', 'Tracked'));
    head.appendChild(tags);
    q.appendChild(head);
    var obj = textEl('ul', 'objectives', '');
    var li = textEl('li', '', 'Talk to Lucan Valerius ');
    li.appendChild(textEl('span', 'where', 'Riverwood Trader'));
    obj.appendChild(li);
    q.appendChild(obj);
    sample.appendChild(q);
    var bx = textEl('div', 'box kind-near', '');
    bx.style.fontSize = '0.8rem';
    var bh = textEl('div', 'b-head', '');
    bh.appendChild(textEl('span', 'b-kind', 'Nearby \u00b7 150 m'));
    bh.appendChild(textEl('span', 'b-key', 'J'));
    bx.appendChild(bh);
    bx.appendChild(textEl('div', 'b-quest', 'Bleak Falls Barrow'));
    bx.appendChild(textEl('div', 'b-line', 'Retrieve the Dragonstone'));
    sample.appendChild(bx);
    sr.appendChild(sample);
    g.appendChild(sr);
    return g;
  }

  function paintPicker() {
    var box = document.getElementById('s-theme');
    if (!box || !THEMES) return;
    var p = THEMES.BY_ID[themeCur()];
    var sw = box.querySelector('.s-th-sw');
    while (sw.firstChild) sw.removeChild(sw.firstChild);
    sw.appendChild(themeSwatch(p));
    box.querySelector('.s-th-label').textContent = themeLabel(p);
  }

  function renderThemeList() {
    var list = document.getElementById('s-theme-list');
    if (!list) return;
    while (list.firstChild) list.removeChild(list.firstChild);
    THEMES.GROUPS.forEach(function (gname, gi) {
      list.appendChild(textEl('div', 's-tl-group', gname));
      THEMES.PRESETS.filter(function (p) { return p.g === gi; }).forEach(function (p) {
        var it = textEl('div', 's-tl-item' + (p.id === themeHl ? ' hl' : '') + (p.id === themeBefore ? ' cur' : ''), '');
        it.setAttribute('data-id', String(p.id));
        it.appendChild(themeSwatch(p));
        it.appendChild(textEl('span', '', themeLabel(p)));
        it.addEventListener('mousedown', function (e) { e.preventDefault(); });
        it.addEventListener('click', function () { themeHl = p.id; setTheme(p.id, 'none'); closeThemeList(true); });
        list.appendChild(it);
      });
    });
  }
  function keepThemeHlInView() {
    var list = document.getElementById('s-theme-list');
    var it = list && list.querySelector('.hl');
    if (!it) return;
    if (it.offsetTop < list.scrollTop + 4) {  // the first of a group: show its heading too
      var prevEl = it.previousElementSibling;
      list.scrollTop = (prevEl && prevEl.classList.contains('s-tl-group') ? prevEl.offsetTop : it.offsetTop) - 4;
    } else if (it.offsetTop + it.offsetHeight > list.scrollTop + list.clientHeight - 4) {
      list.scrollTop = it.offsetTop + it.offsetHeight - list.clientHeight + 4;
    }
  }
  function openThemeList() {
    var list = document.getElementById('s-theme-list');
    if (!list || !THEMES) return;
    if (themeSaveTimer) flushThemeSave();
    themeListOpen = true;
    hideTip();  // the list opens there
    themeBefore = themeCur();
    themeHl = themeBefore;
    list.hidden = false;
    document.getElementById('s-theme').classList.add('open');
    renderThemeList();
    var it = list.querySelector('.hl');  // the current one in the middle
    if (it) list.scrollTop = it.offsetTop - list.clientHeight / 2 + it.offsetHeight / 2;
  }
  function closeThemeList(keep) {
    if (!themeListOpen) return;
    themeListOpen = false;
    var list = document.getElementById('s-theme-list');
    if (list) list.hidden = true;
    var box = document.getElementById('s-theme');
    if (box) box.classList.remove('open');
    if (keep) setTheme(themeCur(), 'now'); else setTheme(themeBefore, 'none');
  }
  function themeListTo(id) { themeHl = id; setTheme(id, 'none'); renderThemeList(); keepThemeHlInView(); }
  function themeListMove(dir) {  // up / down / the wheel: one preset, live, stops at the ends
    var ids = THEMES.order(), at = ids.indexOf(themeHl) + dir;
    if (at < 0 || at >= ids.length) return;
    themeListTo(ids[at]);
  }
  function themeListGroup(dir) {  // the first preset of the previous / next group (inside a group, back to its first)
    var g = THEMES.BY_ID[themeHl].g;
    var firstOf = function (gi) { var p = THEMES.PRESETS.filter(function (q) { return q.g === gi; })[0]; return p ? p.id : null; };
    var target;
    if (dir < 0) target = firstOf(g) !== themeHl ? firstOf(g) : (g > 0 ? firstOf(g - 1) : null);
    else target = g < THEMES.GROUPS.length - 1 ? firstOf(g + 1) : null;
    if (target !== null) themeListTo(target);
  }
  function themeListEnd(last) { var ids = THEMES.order(); themeListTo(last ? ids[ids.length - 1] : ids[0]); }
  function themeListLetter(ch) {  // the next preset whose name starts with that letter
    var ids = THEMES.order(), at = ids.indexOf(themeHl);
    for (var i = 1; i <= ids.length; i++) {
      var p = THEMES.BY_ID[ids[(at + i) % ids.length]];
      if (p.name.charAt(0).toLowerCase() === ch) { themeListTo(p.id); return; }
    }
  }
  // One action while the list is open (pad or keys). The list is one column: Left / Right do nothing.
  function themeListAction(action) {
    if (action === 'up') themeListMove(-1);
    else if (action === 'down') themeListMove(1);
    else if (action === 'tabPrev' || action === 'pageUp') themeListGroup(-1);
    else if (action === 'tabNext' || action === 'pageDown') themeListGroup(1);
    else if (action === 'home' || action === 'end') themeListEnd(action === 'end');
    else if (action === 'accept') closeThemeList(true);
    else if (action === 'cancel' || action === 'settings') closeThemeList(false);
  }
  // A click outside the open list keeps what it shows (and saves it).
  document.addEventListener('mousedown', function (e) {
    if (!themeListOpen) return;
    var t = e.target;
    if (t.closest && (t.closest('.s-theme-list') || t.closest('.s-theme'))) return;
    closeThemeList(true);
  }, true);

  // 1.6.0 crash notice: Go to Settings opens Settings on the Help tab (the bug report); Dismiss hides it. rc3 (VTL B20):
  // the plugin sends the notice at every opening until one of the two is pressed (mouse, keys or pad: the ring presses
  // the button with click()), then 'crashseen' marks that crash as seen for good.
  function hideCrashBanner() {
    if (!crashBanner.hidden) send('crashseen');
    crashBanner.hidden = true;
    if (padZone === 'banner') { padZone = 'search'; padAt = 0; }
    paintPadFocus();
  }
  Array.prototype.forEach.call(crashBanner.querySelectorAll('button'), function (b) {
    b.addEventListener('mousedown', function (event) { event.preventDefault(); });
  });
  document.getElementById('crash-dismiss').addEventListener('click', hideCrashBanner);
  document.getElementById('crash-go').addEventListener('click', function () {
    hideCrashBanner();
    settingsTab = HELP_TAB;
    showSettings(true);
    if (settingsPage) settingsPage.scrollTop = 0;
    paintPadFocus();
  });

  // rc3 click-back guard (VTL B8/B11): the click that brings the game back to the front also reaches the page and
  // pressed the button under the cursor again (another report, another window, again and again). So: after Create bug
  // report, Report on GitHub or an Open folder button, and whenever another program comes to the front
  // (qsoFocus('away') from the plugin), the next mouse press on the page is swallowed whole (down, up and click). The
  // guard ends with that press, 0.7 s after the game is back in front without a click ('back': Alt+Tab), or when
  // nothing left the front within 3 s of the button press ('stay').
  var clickGuard = false, guardTimer = null, swallowing = false, swallowTimer = null;
  function armClickGuard() { clickGuard = true; clearTimeout(guardTimer); guardTimer = null; }
  function endClickGuard(ms) {
    clearTimeout(guardTimer);
    guardTimer = setTimeout(function () { clickGuard = false; guardTimer = null; }, ms);
  }
  window.qsoFocus = function (state) {
    state = String(state || '');
    if (state === 'away') armClickGuard();
    else if (state === 'back') { if (clickGuard) endClickGuard(700); }
    else if (state === 'stay') { clearTimeout(guardTimer); guardTimer = null; clickGuard = false; }
  };
  function swallow(event) { event.preventDefault(); event.stopImmediatePropagation(); }
  window.addEventListener('mousedown', function (event) {
    if (!clickGuard) return;
    clickGuard = false;
    clearTimeout(guardTimer); guardTimer = null;
    swallowing = true;
    clearTimeout(swallowTimer);
    swallowTimer = setTimeout(function () { swallowing = false; }, 1500);  // a press with no click event after it
    swallow(event);
  }, true);
  window.addEventListener('mouseup', function (event) { if (swallowing) swallow(event); }, true);
  window.addEventListener('click', function (event) {
    if (!swallowing) return;
    swallowing = false;
    clearTimeout(swallowTimer);
    swallow(event);
  }, true);

  gearButton.addEventListener('mousedown', function (event) { event.preventDefault(); });
  gearButton.addEventListener('click', function () {
    showSettings(!settingsOpen);
    if (!settingsOpen) focusBox();
  });

  // ======== 1.1.0 gamepad ========
  // The plugin reads the pad itself (so this works with every Prisma UI version) and calls qsoPad(action) with one of:
  // up, down, left, right, pageUp, pageDown, tabPrev, tabNext, accept, cancel, pin, hide, map, settings, scroll:<px>.
  // The pad's Journal button (close) is handled by the plugin. Pad hints show from the first pad action (or when the
  // pad opened the overlay) until the keyboard or the mouse is used again.
  // LB / RB (rc7): walk the tab column in its on-screen order, top to bottom (Pinned, Nearby, Main, Side, Misc, Completed,
  // Hidden, Notifications, System, General Stats), wrapping at the ends. The ring lands on the tab. A view tab (Pinned,
  // Nearby, Hidden, Notifications) also shows its view; Main / Side / Misc / Completed show the combined list (their
  // on / off state is not changed; A toggles it); System and General Stats are only ringed (A opens the game's menu).
  var padMode = false;
  var padRow = 0;  // Settings page: the focused row and the control in it
  var padCol = 0;
  // 1.1.0 pad focus. Zones: the quest list ('list': the gold row, and a gold frame round the list), the tab column
  // ('tabs'), the two buttons above the list ('top': Sort above the tab column, Untrack all above the list), the search
  // box above them ('search') and the details pane ('detail': Pin, Hide, Show on map as one row, then the notes and
  // the objectives' map buttons). Every arrow goes to what sits that way on screen; a move with nothing there does
  // nothing and the ring stays. A presses the ringed control (the search box: the cursor goes in for typing); B brings
  // the focus back to the list, and B on the list closes. X / Y / R3 / LB / RB / Back work from every zone.
  var padZone = 'list';
  var padAt = 0;
  // 1.1.1: the arrow keys move the same ring through the same zones (keyNav), but the hints stay the keyboard ones.
  // The mouse ends it, like it ends pad mode; typing (back into the search box) ends it too.
  var keyNav = false;
  function ringOn() { return padMode || keyNav; }
  var lastTop = 0;  // the top button the search box was reached from (down goes back to it)

  // a_later (rc9): rebuild the details pane later, through a_later(redo), so a mouse click that ended pad mode still
  // lands on the details button under it (rebuilding at mousedown removed that button before the click).
  function setPadMode(on, a_later) {
    var was = padMode;
    padMode = !!on;
    keyNav = false;  // 1.1.1: switching device starts the ring again from the list
    padZone = 'list';
    panel.classList.toggle('pad', padMode);
    if (itemView && was !== padMode && !panel.hidden && !visible.length) render();  // its empty text names the key to press
    paintPadFocus();
    if (!panel.hidden && !settingsOpen) {  // the details' button hints follow the device
      if (a_later) a_later(function () { if (!padMode && !panel.hidden && !settingsOpen) renderDetail(tokens()); });
      else renderDetail(tokens());
    }
  }

  // The Settings page's controls, one array per row (a row's buttons sit side by side; up/down change rows).
  function padRows() {
    var rows = [];
    var rowOf = [];
    Array.prototype.forEach.call(settingsEl.querySelectorAll('button, .s-theme, .s-thanks-list'), function (b) {  // 1.7.0: thanks lists
      if (!b.classList.contains('s-theme') && b.closest && b.closest('.s-theme')) return;  // 1.2.0: the picker is one stop
      var owner = b.closest ? (b.closest('.s-row') || b.parentNode) : b.parentNode;
      // 1.5.0: the box-position picture is 3 rows of 2 on screen (top, middle, bottom), so it is 3 ring rows.
      var spot = b.closest && b.closest('.s-screen') ? /\bp([0-5])\b/.exec(b.className) : null;
      if (spot) owner = 'screen-row-' + Math.floor(Number(spot[1]) / 2);
      var at = rowOf.indexOf(owner);
      if (at < 0) { rowOf.push(owner); rows.push([b]); } else rows[at].push(b);
    });
    return rows;
  }

  function shown(el) { return !!el && !el.hidden && el.offsetParent !== null; }

  function zoneItems(zone) {
    var els = [];
    if (zone === 'tabs') els = document.querySelectorAll('#tabs button');
    else if (zone === 'top') els = [sortButton, untrackButton];
    else if (zone === 'search') els = [search];
    else if (zone === 'gear') els = [gearButton];  // 1.5.0 R2 (B9): above the search box
    else if (zone === 'banner') els = crashBanner.querySelectorAll('button');  // 1.6.0: the crash notice
    else if (zone === 'detail') els = detail.querySelectorAll('button');
    return Array.prototype.filter.call(els, shown);
  }

  // Keeps a ringed control inside its scrolling box (manual, like the list selection).
  function keepInView(el, box) {
    if (!box) return;
    var r = el.getBoundingClientRect();
    var b = box.getBoundingClientRect();
    if (r.top < b.top) box.scrollTop -= b.top - r.top + 8;
    else if (r.bottom > b.bottom) box.scrollTop += r.bottom - b.bottom + 8;
  }

  function paintPadFocus() {
    paintRing();
    untrackAskCheck();
    paintFooter();  // 1.7.0-test10: the key reminders follow the ring
  }
  function paintRing() {
    // 1.7.0-test9: never a ring on an empty list: it goes to the lit tab (in an item's list, where there is none, nowhere).
    if (ringOn() && !settingsOpen && padZone === 'list' && listEmpty() && document.activeElement !== search) ringLitTab();
    Array.prototype.forEach.call(document.querySelectorAll('.pad-focus'), function (el) { el.classList.remove('pad-focus'); });
    scroll.classList.toggle('pad-list', ringOn() && !settingsOpen && padZone === 'list' && !listEmpty());
    if (!ringOn()) { if (tipRow && tipBy === 'ring') hideTip(); return; }
    if (settingsOpen) {
      var rows = padRows();
      if (!rows.length) return;
      padRow = Math.max(0, Math.min(rows.length - 1, padRow));
      padCol = Math.max(0, Math.min(rows[padRow].length - 1, padCol));
      var el = rows[padRow][padCol];
      el.classList.add('pad-focus');
      keepInView(el, settingsPage && settingsPage.contains(el) ? settingsPage : null);
      var ringRow = el.closest('.s-row');
      if (!tipRow || tipBy !== 'ring' || tipRow !== ringRow) showTip(ringRow, 'ring');
      return;
    }
    if (padZone === 'list') return;  // the gold frame and the gold row are the list's focus
    var items = zoneItems(padZone);
    if (!items.length) { padZone = 'list'; if (!listEmpty()) scroll.classList.add('pad-list'); return; }
    padAt = Math.max(0, Math.min(items.length - 1, padAt));
    items[padAt].classList.add('pad-focus');
    keepInView(items[padAt], padZone === 'tabs' ? document.getElementById('tabs') : padZone === 'detail' ? detail : null);
    if (padZone === 'detail' && padAt === 0) detail.scrollTop = 0;  // the first button: show the pane's top too
  }

  function litTab(items) {  // the single view's tab, else the first combined one
    return items.indexOf(single ? document.querySelector('#tabs [data-view="' + single + '"]') : document.querySelector('#tabs [data-filter]'));
  }
  function ringLitTab() {
    var items = zoneItems('tabs');
    if (!items.length) return;
    padZone = 'tabs';
    padAt = Math.max(0, litTab(items));
  }

  // a_at: the control to ring (-1: the lit tab for the column, else the first).
  function enterZone(zone, a_at) {
    var items = zoneItems(zone);
    if (!items.length) return false;
    padZone = zone;
    padAt = a_at === undefined || a_at < 0 ? 0 : a_at;
    if (zone === 'tabs' && (a_at === undefined || a_at < 0)) {  // the lit tab: the single view's, else the first combined tab
      var i = litTab(items);
      if (i >= 0) padAt = i;
    }
    paintPadFocus();
    return true;
  }

  // Focus back in the list: the gold frame, and a gold row (the first quest if none is selected yet).
  function enterList() {
    if (listEmpty() && padZone !== 'list' && zoneItems(padZone).length) {  // 1.7.0-test9: nothing there: the lit tab instead
      if (padZone !== 'tabs') ringLitTab();
      paintPadFocus();
      return;
    }
    padZone = 'list';
    if (single !== 'history' && navItems.length && !ringOnScreen()) pickOnScreen(1);  // test7: never a jump to the top
    paintPadFocus();
  }

  // The details pane: Pin, Hide and Show on map are one row (left / right), even when the pane is narrow enough to wrap
  // Show on map onto its own line. Below them, top to bottom, the notes and letters, then the objectives' map
  // buttons (up / down). Returns the index of the target in items, -1 for none, or -2 for "back to the list".
  function isActionButton(el) {
    return el.getAttribute('data-pin') !== null || el.getAttribute('data-hide') !== null || el.classList.contains('d-mapbutton');
  }

  function detailTarget(items, from, dir) {
    var actions = items.filter(isActionButton);
    var rest = items.filter(function (el) { return !isActionButton(el); });
    var el = items[from];
    var k = actions.indexOf(el);
    if (k >= 0) {
      if (dir === 'left') return k > 0 ? items.indexOf(actions[k - 1]) : -2;
      if (dir === 'right') return k < actions.length - 1 ? items.indexOf(actions[k + 1]) : -1;
      if (dir === 'down') return rest.length ? items.indexOf(rest[0]) : -1;
      return -1;  // up: nothing above the row
    }
    var j = rest.indexOf(el);
    if (dir === 'left') return -2;
    if (dir === 'right') return -1;
    if (dir === 'down') return j < rest.length - 1 ? items.indexOf(rest[j + 1]) : -1;
    if (j > 0) return items.indexOf(rest[j - 1]);
    return actions.length ? items.indexOf(actions[0]) : -1;  // up from the first note: back to Pin
  }

  // One pad action while a zone other than the list has the ring. Returns false to let the list handle it
  // (the shortcuts, LB / RB, Back, the right stick).
  function padZoneAction(action) {
    var items = zoneItems(padZone);
    if (!items.length) { enterList(); return false; }
    padAt = Math.max(0, Math.min(items.length - 1, padAt));
    if (action === 'cancel' && untrackAskAt) { untrackAskEnd(); paintPadFocus(); return true; }  // 1.9.0: B answers "no"
    if (action === 'cancel') {  // test9: with an empty list B goes to the lit tab first, then closes
      if (!listEmpty()) enterList();
      else if (padZone === 'tabs' || itemView) send('close:pad');
      else { ringLitTab(); paintPadFocus(); }
      return true;
    }
    var move = action === 'up' || action === 'down' || action === 'left' || action === 'right';
    if (padZone === 'gear') {                                        // 1.5.0 R2 (B9): Settings, top right
      if (action === 'down') { padZone = shown(crashBanner) ? 'banner' : 'search'; padAt = 0; }
      else if (action === 'accept') { padAction('settings'); return true; }
      else if (!move) return false;
    } else if (padZone === 'search') {                               // full width, above Sort and Untrack all
      if (action === 'down') { padZone = 'top'; padAt = lastTop; }   // back to the button it came from
      else if (action === 'up') { padZone = shown(crashBanner) ? 'banner' : 'gear'; padAt = 0; }  // 1.5.0 R2 (B9): up to Settings
      else if (action === 'accept') {  // type; nothing opens
        keyNav = false;
        if (listEmpty()) { padZone = 'list'; focusBox(); paintPadFocus(); } else { enterList(); focusBox(); }
        return true;
      }
      else if (!move) return false;
    } else if (padZone === 'banner') {                               // 1.6.0 crash notice: Go to Settings | Dismiss
      if (action === 'up') { padZone = 'gear'; padAt = 0; }
      else if (action === 'down') { padZone = 'search'; padAt = 0; }
      else if (action === 'left' && padAt > 0) padAt -= 1;
      else if (action === 'right' && padAt < items.length - 1) padAt += 1;
      else if (action === 'accept') { items[padAt].click(); return true; }  // both buttons move the ring themselves
      else if (!move) return false;
    } else if (padZone === 'top') {                                  // Sort (over the tabs) | Untrack all (over the list)
      if (action === 'down') { if (padAt === 0) enterZone('tabs', 0); else enterList(); return true; }
      if (action === 'up') { lastTop = padAt; padZone = 'search'; padAt = 0; }
      else if (action === 'left' && padAt > 0) padAt -= 1;
      else if (action === 'right' && padAt < items.length - 1) padAt += 1;
      else if (action === 'accept') return pressRinged();
      else if (!move) return false;
    } else if (padZone === 'tabs') {                                 // the column, top to bottom
      if (action === 'right') { enterList(); return true; }          // the list sits to its right
      if (action === 'up') { if (padAt === 0) { padZone = 'top'; padAt = 0; } else padAt -= 1; }
      else if (action === 'down') { if (padAt < items.length - 1) padAt += 1; }
      else if (action === 'pageUp') padAt = 0;
      else if (action === 'pageDown') padAt = items.length - 1;
      else if (action === 'accept') return pressRinged();
      else if (!move) return false;
    } else if (padZone === 'detail') {
      if (move) {
        var to = detailTarget(items, padAt, action);
        if (to >= 0) padAt = to;
        else if (to === -2) { enterList(); return true; }            // the list sits to its left
      } else if (action === 'pageUp') padAt = 0;
      else if (action === 'pageDown') padAt = items.length - 1;
      else if (action === 'accept') return pressRinged();
      else return false;
    } else return false;
    paintPadFocus();
    return true;
  }

  // A on the ringed control: click it, then keep the ring where it was (the page may have re-rendered).
  function pressRinged() {
    paintPadFocus();
    var el = document.querySelector('.pad-focus');
    var zone = padZone;
    var at = padAt;
    if (el) el.click();
    if (panel.hidden) return true;  // the control closed the overlay (show on map, a game-menu entry)
    if (zone === 'tabs' && single !== 'history' && selIndex() < 0 && !selGroup && visible.length) pickOnScreen(1);
    padZone = zone;
    padAt = at;
    paintPadFocus();
    return true;
  }

  function padSettings(action) {
    if (binding) { stopBinding(); return; }  // 1.7.0-test3: a controller button cancels a press-to-bind
    if (themeListOpen) { themeListAction(action); return; }  // 1.2.0: the open preset list takes every move
    if (action === 'cancel' && resetAsk) { answerReset(false); return; }  // 1.6.0
    if (action === 'cancel' || action === 'settings') { showSettings(false); paintPadFocus(); return; }
    // 1.5.0: LB / RB switch the Settings tab from anywhere; the ring goes to the tab row.
    if (action === 'tabPrev' || action === 'tabNext') { setSettingsTab(settingsTab + (action === 'tabPrev' ? -1 : 1)); return; }
    var rows = padRows();
    if (!rows.length) return;
    paintPadFocus();
    var ringedEl = settingsEl.querySelector('.pad-focus');
    var onPicker = !!ringedEl && ringedEl.classList.contains('s-theme');
    var onTabs = !!ringedEl && ringedEl.classList.contains('s-tab');
    if (ringedEl && ringedEl.classList.contains('s-thanks-list') && thanksScroll(ringedEl, action)) return;  // 1.7.0
    if (onTabs && (action === 'left' || action === 'right')) {  // 1.5.0: the tab row: Left / Right show the next tab
      var to = settingsTab + (action === 'left' ? -1 : 1);
      if (to >= 0 && to < SETTINGS_TABS.length) setSettingsTab(to);  // stops at the ends, as it looks
      return;
    }
    // 1.6.0: Down on a page's last control first scrolls the rest of the page into view (text below it, e.g. Help's file
    // list), then leaves the page; End / PgDn show the page's end too.
    var pageRest = settingsPage ? settingsPage.scrollHeight - settingsPage.clientHeight - settingsPage.scrollTop : 0;
    var nextOut = !rows[padRow + 1] || !settingsPage || !settingsPage.contains(rows[padRow + 1][0]);
    if (action === 'down' && !onTabs && ringedEl && settingsPage && settingsPage.contains(ringedEl) && nextOut && pageRest > 4) {
      settingsPage.scrollTop += Math.max(40, settingsPage.clientHeight * 0.6);
      return;
    }
    if ((action === 'pageDown' || action === 'end') && settingsPage) settingsPage.scrollTop = settingsPage.scrollHeight;
    if (action === 'up') { padRow -= 1; }
    else if (action === 'down') { padRow += 1; if (onTabs) padCol = 0; }
    else if (action === 'left') { if (onPicker) setTheme(themeStep(-1), 'later'); else padCol -= 1; }
    else if (action === 'right') { if (onPicker) setTheme(themeStep(1), 'later'); else padCol += 1; }
    else if (action === 'pageUp' || action === 'home') { padRow = 0; padCol = settingsTab; }
    else if (action === 'pageDown' || action === 'end') { padRow = rows.length - 1; padCol = 0; }
    else if (action === 'accept') {
      if (onPicker) openThemeList();
      else if (ringedEl) ringedEl.click();  // the page re-renders; the focus stays on the same row and column
    } else if (action.indexOf('scroll:') === 0) { if (settingsPage) settingsPage.scrollTop += Number(action.slice(7)) || 0; }
    if (padRow <= 0 && action === 'up') { padRow = 0; padCol = settingsTab; }  // up into the tab row: the selected tab
    paintPadFocus();
  }

  // Where LB / RB stand now: the ringed tab, else the lit view's tab, else the first combined tab (Main).
  function tabPos(items) {
    if (padZone === 'tabs' && items[padAt]) return padAt;
    var lit = single ? document.querySelector('#tabs [data-view="' + single + '"]') : document.querySelector('#tabs [data-filter]');
    var at = items.indexOf(lit);
    return at < 0 ? 0 : at;
  }

  function padTab(dir) {
    var items = zoneItems('tabs');
    if (!items.length) return;
    var el = items[(tabPos(items) + dir + items.length) % items.length];
    var view = el.getAttribute('data-view');
    var target = el.getAttribute('data-filter') !== null ? '' : view;  // null: a game-menu entry, the view stays
    if (target !== null && target !== single) {
      single = target;
      nearbyWanted = single === 'nearby';
      if (single === 'history') { history = null; send('history'); }
      selKey = ''; selGroup = '';
      render(true);
      if (single !== 'history' && visible.length) select(0);
    }
    var at = zoneItems('tabs').indexOf(el);  // the column can change while rendering (Nearby shows or hides)
    enterZone('tabs', at < 0 ? 0 : at);
  }

  window.qsoPad = function (raw) {
    if (panel.hidden) return;
    var action = String(raw || '');
    if (!padMode) setPadMode(true);
    padAction(action);
  };

  // One ring action, from the pad (qsoPad) or the arrow keys / Enter (1.1.1).
  function padAction(action) {
    if (document.activeElement === search) {
      if (action === 'cancel') {  // 1.6.0 (MENU-STYLE-GUIDE 3.2): B while typing clears the text first, then leaves the box
        // 1.7.0: "Esc clears text" off: B with text in the box closes at once, like Esc.
        if (search.value) { if (escClearsOn()) clearSearch(); else send('close:pad'); return; }
        search.blur();
        enterZone('search', 0);
        return;
      }
      search.blur();
    }
    if (settingsOpen) { padSettings(action); return; }
    if (action.indexOf('scroll:') === 0) { detail.scrollTop += Number(action.slice(7)) || 0; return; }
    if (action === 'tabPrev' || action === 'tabNext') { padTab(action === 'tabPrev' ? -1 : 1); return; }
    if (padZone !== 'list' && padZoneAction(action)) return;
    var hist = single === 'history';
    var at = selIndex();
    var quest = at >= 0 ? visible[at] : focusedQuest();
    var pos = navPos();  // 1.7.0: quest rows and group headings, in screen order
    var onHead = !!selGroup;
    if (onHead && (action === 'pin' || action === 'hide' || action === 'map' || action === 'right')) { paintPadFocus(); return; }  // nothing for a heading
    if ((action === 'up' || action === 'down') && !hist && navItems.length && !ringOnScreen()) {  // test7: pick, do not jump
      pickOnScreen(action === 'up' ? -1 : 1);
      paintPadFocus();
      return;
    }
    switch (action) {
      case 'up':  // above the list: Untrack all
        if (hist) { if (scroll.scrollTop <= 0) enterZone('top', 1); else scroll.scrollTop -= 60; }
        else if (pos <= 0) enterZone('top', 1);
        else selectNav(pos - 1);
        break;
      case 'down': if (hist) scroll.scrollTop += 60; else if (navItems.length) selectNav(pos + 1); break;
      case 'left': enterZone('tabs'); break;
      case 'right': if (!hist) enterZone('detail'); break;
      case 'pageUp': if (hist) scroll.scrollTop -= scroll.clientHeight; else if (visible.length) select(Math.max(0, questAtRing() - PAGE)); break;
      case 'pageDown': if (hist) scroll.scrollTop += scroll.clientHeight; else if (visible.length) { var qa = questAtRing(); select(qa < 0 ? 0 : qa + PAGE); } break;
      case 'accept':
        if (hist) break;
        if (onHead) toggleFold(selGroup);  // 1.7.0: A on a heading folds / unfolds it
        else if (visible.length) { if (at >= 0) toggleTrack(visible[at]); else pickOnScreen(1); }
        break;
      case 'pin': if (!hist) togglePin(quest); break;
      case 'hide': if (!hist) toggleHide(quest); break;
      case 'map': if (!hist) showOnMap(quest); break;
      case 'settings': if (itemView) break; padRow = 0; padCol = settingsTab; showSettings(true); if (settingsPage) settingsPage.scrollTop = 0; paintPadFocus(); break;
      case 'cancel': send('close:pad'); break;
      default: break;
    }
    paintPadFocus();
  }

  // 1.1.0: General Stats / System at the bottom of the tab column: the plugin closes the overlay and opens the game's
  // own journal (its pause menu) on that tab. Shown for the keyboard too.
  Array.prototype.forEach.call(document.querySelectorAll('#tabs [data-game]'), function (b) {
    b.addEventListener('mousedown', function (event) { event.preventDefault(); });
    b.addEventListener('click', function () { send('gamemenu:' + b.getAttribute('data-game')); });
  });

  // The keyboard or the mouse takes over again: key hints.
  document.addEventListener('keydown', function () { if (padMode) setPadMode(false); }, true);
  document.addEventListener('mousedown', function () {
    if (keyNav) { keyNav = false; padZone = 'list'; paintPadFocus(); }  // 1.1.1
    if (padMode) setPadMode(false, function (redo) {  // after this press's click: wait for its mouseup, then one tick
      var up = function () { document.removeEventListener('mouseup', up, true); setTimeout(redo, 0); };
      document.addEventListener('mouseup', up, true);
    });
  }, true);
  document.addEventListener('wheel', function () {
    if (keyNav) { keyNav = false; padZone = 'list'; paintPadFocus(); }  // 1.1.1
    if (padMode) setPadMode(false, function (redo) { setTimeout(redo, 0); });
  }, true);

})();
