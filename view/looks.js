// Quest Search and Notification Overlay: the looks (1.8.0). A look is a folder beside this page, looks/<folder>/: look.txt
// (number, name, colours; read by the plugin, src/core/Look.cpp) and look.css with its fonts and drawings. Plain = none of
// it: no extra style, no extra class, so the page is drawn exactly as before 1.8.0.
// Loaded after boxes.js (it adds "The look's own colours" to the presets there) and before overlay.js (the Settings rows).
//
// What a look.css can build on:
//   html.look          a look is drawn (every rule of a look.css starts with .look)
//   html.look-own      its own colours are used; else the player picked a preset, and the usual tokens hold that
//   html.look-still    "Moving light" is off: nothing may move
//   --mark             the second accent, for "active" things (look.txt mark=); with a preset: that preset's accent
//   --lh-106 ...       one line of Plain text at 1.06rem, in px, for every size named in look.txt pin=. Another font with
//                      line-height: var(--lh-106) takes exactly the room Plain takes, so nothing moves when the look changes.
//                      84m in pin= gives --lh-84m: the same line with one of the page's marks in it (the diamonds, the fold arrow), which come from
//                      another font and make the line a little higher. 100i: in a text field. 155h: a title with a button
//                      beside it (the window's top line). 106t: a quest's name with a tag beside it.
// From the plugin: window.qsoLook(json) once the page has loaded: the Settings values with "looks": [{folder, id, name, ...}].
(function () {
  'use strict';

  var OWN = -1;  // the "preset" number of a look's own colours (Look::kOwnColours in the plugin)
  var PLAIN_FONT = '"Futura Condensed", "Futura", "Segoe UI", sans-serif';  // as in overlay.css
  var root = document.documentElement;
  var themes = window.qsoThemes;
  var looks = [];
  var now = null;       // the look being drawn, null = Plain
  var link = null;
  var offered = null;   // the look whose own colours stand in the Colours list
  var last = {};        // the Settings values seen last
  var shown = 0;        // the preset number on screen
  var failed = {};      // folders whose look.css could not be read in this session: not tried again, not offered

  function num(v, fallback) { var n = Number(v); return v === undefined || v === null || v === '' || isNaN(n) ? fallback : n; }
  function byId(id) { return looks.filter(function (l) { return num(l.id, 0) === id; })[0] || null; }
  function hasColours(l) { return !!(l && l.bg && l.accent); }

  // The Colours list gets a first group with one entry while the look has colours of its own.
  function offer(look) {
    if (!hasColours(look)) look = null;
    if (look === offered) return;
    if (offered) {
      themes.GROUPS.shift();
      themes.PRESETS.shift();
      delete themes.BY_ID[OWN];
      themes.PRESETS.forEach(function (p) { p.g -= 1; });
    }
    offered = look;
    if (!look) return;
    themes.PRESETS.forEach(function (p) { p.g += 1; });
    var own = { id: OWN, g: 0, name: 'The look\'s own colours', bg: look.bg, acc: look.accent, k: {} };
    ['ink', 'muted', 'warn'].forEach(function (n) { if (look[n]) own[n] = look[n]; });
    Object.keys(look).forEach(function (n) { if (n.indexOf('strength.') === 0) own.k[n.slice(9)] = num(look[n], 0); });
    themes.GROUPS.unshift('This look');
    themes.PRESETS.unshift(own);
    themes.BY_ID[OWN] = own;
  }

  // Every colour change goes through window.qsoTheme (a box, the Colours picker, the plugin): the class and the second
  // accent follow it.
  var plainTheme = window.qsoTheme;
  window.qsoTheme = function (id) {
    // The plugin cannot know that a look.css failed and still sends -1 with every box: then it is the player's preset.
    if (Number(id) === OWN && !hasColours(now)) id = num(last.iTheme, 0);
    var got = plainTheme(id);
    shown = got;
    var own = got === OWN && !!now;
    root.classList.toggle('look-own', own);
    if (own && now.mark) root.style.setProperty('--mark', now.mark); else root.style.removeProperty('--mark');
    return got;
  };
  themes.current = function () { return shown; };  // boxes.js's own one knows no -1

  // How high one line of Plain text is, for the sizes the look asks for. Whole pixels that depend on the font and the size,
  // so they are measured, again after every change of the text size or the window.
  function measure() {
    if (!now || !now.pin || !document.body) return;
    var box = document.createElement('div');
    box.style.cssText = 'position:absolute;left:-9999px;top:0;visibility:hidden;white-space:nowrap;line-height:normal';
    box.style.fontFamily = PLAIN_FONT;
    var sizes = now.pin.split(/[\s,]+/).filter(function (s) { return /^\d+[miht]?$/.test(s); });
    var lines = sizes.map(function (s) {
      var field = /i$/.test(s);
      var line = document.createElement(field ? 'input' : 'div');
      line.style.fontSize = parseInt(s, 10) / 100 + 'rem';
      if (field) line.style.cssText += ';display:block;border:0;padding:0;margin:0;font-family:inherit';
      else line.textContent = /m$/.test(s) ? 'Ag\u25C7\u25C6\u25BE' : 'Ag';
      if (/[ht]$/.test(s)) {  // as h1 + .chip, as .name + .tag in overlay.css
        var text = line.textContent;
        line.textContent = '';
        line.style.cssText += ';display:flex;align-items:baseline';
        ['', /t$/.test(s) ? ';font-size:0.66rem;padding:0.05rem 0;border:1px solid' : ';font-size:0.78rem;padding:0.15rem 0;border:1px solid'].forEach(function (css) {
          var part = document.createElement('span');
          part.style.cssText = 'display:block' + css;
          part.textContent = text;
          line.appendChild(part);
        });
      }
      box.appendChild(line);
      return line;
    });
    document.body.appendChild(box);
    var heights = lines.map(function (line) { return line.getBoundingClientRect().height; });
    document.body.removeChild(box);
    sizes.forEach(function (s, i) { root.style.setProperty('--lh-' + s, heights[i] + 'px'); });
  }

  function draw(look) {
    if (look === now || (look && now && look.folder === now.folder)) { now = look; return; }
    if (link) { link.parentNode.removeChild(link); link = null; }
    now = look;
    offer(look);
    plainTheme(0);  // so that the next qsoTheme() works the colours out again, also from one look's own to another's
    root.classList.toggle('look', !!look);
    if (!look) return;
    measure();
    link = document.createElement('link');
    link.rel = 'stylesheet';
    link.href = 'looks/' + encodeURIComponent(look.folder) + '/look.css';
    link.addEventListener('load', function () {
      // Fonts load only once a text needs them, which would show the first opening in another font for a moment.
      if (document.fonts && document.fonts.forEach) document.fonts.forEach(function (f) { if (f.load) f.load().catch(function () {}); });
      window.dispatchEvent(new Event('resize'));  // the page measures what it measures (the "More below" bar)
    });
    var mine = link;
    link.addEventListener('error', function () {  // the folder has gone since the game started
      failed[look.folder] = true;
      if (link !== mine) return;  // another look was picked meanwhile
      draw(null);
      root.classList.remove('look-still');
      window.qsoTheme(theme(last));
    });
    document.head.appendChild(link);
  }

  // The Settings values (from the plugin or just changed on the page).
  function use(values) {
    var v = last = values || {};
    if (Array.isArray(v.looks)) {
      var known = JSON.stringify(v.looks) === JSON.stringify(looks);
      if (!known) looks = v.looks;
    }
    var look = byId(num(v.iLook, 0));
    draw(look && !failed[look.folder] ? look : null);
    root.classList.toggle('look-still', !!now && num(v.bMovingLight, 1) === 0);
  }

  // The preset number to show: the look's own colours, or iTheme.
  function theme(values) {
    return hasColours(now) && num(values.bLookColours, 1) !== 0 ? OWN : num(values.iTheme, 0);
  }

  // The player picked a colour preset: puts it into the values and returns the "key=value;..." for the plugin.
  function picked(values, id) {
    if (id === OWN) { values.bLookColours = 1; return 'bLookColours=1'; }
    values.iTheme = id;
    if (!hasColours(now)) return 'iTheme=' + id;
    values.bLookColours = 0;
    return 'iTheme=' + id + ';bLookColours=0';
  }

  // The rows on Settings > Display > Look, above Colours. ui = overlay.js's own helpers. No look installed and none
  // picked: no row, there is nothing to choose.
  function rows(group, values, ui) {
    var id = num(values.iLook, 0);
    var here = looks.filter(function (l) { return !failed[l.folder]; });
    if (!here.length && !id) return;
    var chips = document.createElement('span');
    chips.className = 's-chips';
    var pick = function (n) { return function () { ui.set('iLook', n); }; };
    chips.appendChild(ui.ctl(ui.button('Plain', now ? '' : 'on', pick(0), 'QSNO as it has always looked'), 'look-plain'));
    here.forEach(function (l) {
      chips.appendChild(ui.ctl(ui.button(l.name, now && now.folder === l.folder ? 'on' : '', pick(num(l.id, 0)), l.tip || 'Draws the window and the boxes in this look'),
        'look-' + l.folder));
    });
    group.appendChild(ui.row('Look', chips, now ? (now.tip || 'The window and the notification boxes are drawn in this look.') :
      id ? 'The look you picked is not installed, so this is Plain.' : 'Plain: QSNO as it has always looked.'));
    if (!here.some(function (l) { return num(l.moving, 0) === 1; })) return;
    var can = !!now && num(now.moving, 0) === 1;
    var on = num(values.bMovingLight, 1) !== 0;
    var light = document.createElement('span');
    light.className = 's-chips';
    light.appendChild(ui.ctl(ui.button('Moving light', (on && can ? 'on' : '') + (can ? '' : ' off-limits'),
      function () { if (can) ui.set('bMovingLight', on ? 0 : 1); }, 'A light slides over the selected row, and the window fades in'), 'moving-light'));
    group.appendChild(ui.row('Movement', light, !can ? 'Nothing moves in this look.' : '', !can ? '' :
      on ? 'On: a light slides over the selected row, and the window fades in when it opens. Turn it off if the window feels slow.' :
      'Off: nothing moves.'));
  }

  window.addEventListener('resize', measure);
  window.qsoLook = function (json) {
    var values = {};
    try { values = JSON.parse(json || '{}'); } catch (e) { return; }
    use(values);
    window.qsoTheme(theme(values));
  };
  window.qsoLooks = { use: use, theme: theme, picked: picked, measure: measure, rows: rows, current: function () { return now; } };
})();
