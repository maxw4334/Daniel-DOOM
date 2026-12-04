// Daniel DOOM touch controls.
//
// Play mode: a floating analog stick on the left (move and strafe), swipes
// on the right half turn, plus FIRE, USE, weapon, map and run buttons.
// Menu mode (menu open, title, intermission, finale): a d-pad, OK and Y/N.
// The engine says which mode applies (daniel_web_menumode).
'use strict';

(function () {
  const KEY = {
    up: 0xad, down: 0xaf, left: 0xac, right: 0xae, enter: 13,
    y: 121, n: 110,
  };
  const STICK_RADIUS = 60;

  let started = false;
  let stick = null;          // {id, x0, y0, dx, dy}
  let turnTouches = {};      // id -> last x
  let turnAccum = 0;
  let running = false;
  let lastMenuMode = -1;
  let lastTyping = false;

  function $(id) { return document.getElementById(id); }
  // In-game buttons send actions (the engine looks up the current key
  // binding); menu buttons send fixed menu keys.
  const ACTION = { fire: 0, use: 1, prevweapon: 2, nextweapon: 3, map: 4,
                   menu: 5, run: 6, console: 7 };
  function action(code, down) {
    if (window.Module && Module._daniel_web_action) Module._daniel_web_action(code, down ? 1 : 0);
  }
  function key(code, down) {
    if (window.Module && Module._daniel_web_key) Module._daniel_web_key(code, down ? 1 : 0);
  }
  function isTouchDevice() {
    return ('ontouchstart' in window) || navigator.maxTouchPoints > 0;
  }

  function holdButton(id, code, send = key) {
    const el = $(id);
    const press = (e) => { e.preventDefault(); el.classList.add('down'); send(code, true); };
    const release = (e) => { e.preventDefault(); el.classList.remove('down'); send(code, false); };
    el.addEventListener('touchstart', press, { passive: false });
    el.addEventListener('touchend', release, { passive: false });
    el.addEventListener('touchcancel', release, { passive: false });
    el.addEventListener('mousedown', press);
    el.addEventListener('mouseup', release);
    el.addEventListener('mouseleave', (e) => { if (el.classList.contains('down')) release(e); });
  }

  function setupStick() {
    const zone = $('stickzone');
    const base = $('stickbase');
    const knob = $('stickknob');
    const place = (x, y) => {
      const r = zone.getBoundingClientRect();
      base.style.left = (x - r.left - 65) + 'px';
      base.style.top = (y - r.top - 65) + 'px';
      base.style.bottom = 'auto';
    };
    const knobAt = (dx, dy) => {
      knob.style.left = (37 + dx) + 'px';
      knob.style.top = (37 + dy) + 'px';
    };
    zone.addEventListener('touchstart', (e) => {
      e.preventDefault();
      if (stick) return;
      const t = e.changedTouches[0];
      stick = { id: t.identifier, x0: t.clientX, y0: t.clientY, dx: 0, dy: 0 };
      place(t.clientX, t.clientY);
      knobAt(0, 0);
    }, { passive: false });
    zone.addEventListener('touchmove', (e) => {
      e.preventDefault();
      for (const t of e.changedTouches) {
        if (!stick || t.identifier !== stick.id) continue;
        let dx = t.clientX - stick.x0, dy = t.clientY - stick.y0;
        const len = Math.hypot(dx, dy);
        if (len > STICK_RADIUS) { dx *= STICK_RADIUS / len; dy *= STICK_RADIUS / len; }
        stick.dx = dx; stick.dy = dy;
        knobAt(dx, dy);
      }
    }, { passive: false });
    const end = (e) => {
      for (const t of e.changedTouches) {
        if (stick && t.identifier === stick.id) {
          stick = null;
          knobAt(0, 0);
        }
      }
    };
    zone.addEventListener('touchend', end);
    zone.addEventListener('touchcancel', end);
  }

  function setupTurn() {
    const zone = $('turnzone');
    zone.addEventListener('touchstart', (e) => {
      e.preventDefault();
      for (const t of e.changedTouches) turnTouches[t.identifier] = t.clientX;
    }, { passive: false });
    zone.addEventListener('touchmove', (e) => {
      e.preventDefault();
      for (const t of e.changedTouches) {
        if (!(t.identifier in turnTouches)) continue;
        turnAccum += t.clientX - turnTouches[t.identifier];
        turnTouches[t.identifier] = t.clientX;
      }
    }, { passive: false });
    const end = (e) => { for (const t of e.changedTouches) delete turnTouches[t.identifier]; };
    zone.addEventListener('touchend', end);
    zone.addEventListener('touchcancel', end);
  }

  function frame() {
    if (window.Module && Module._daniel_web_menumode) {
      const menu = Module._daniel_web_menumode() ? 1 : 0;
      if (menu !== lastMenuMode) {
        $('play').hidden = !!menu;
        $('menu').hidden = !menu;
        lastMenuMode = menu;
        if (menu && stick) { stick = null; }
      }
      // The console wants text: on a touch screen, bring up the phone's
      // keyboard with a hidden text field and pass what is typed on.
      const typing = !!(Module._daniel_web_typing && Module._daniel_web_typing());
      if (typing !== lastTyping) {
        lastTyping = typing;
        if (!$('touch').hidden) {
          if (typing) $('conin').focus(); else $('conin').blur();
        }
      }
      if (!menu && Module._daniel_web_move) {
        const sens = Number($('sens').value) / 8;
        const fwd = stick ? Math.round(-stick.dy / STICK_RADIUS * 100) : 0;
        const side = stick ? Math.round(stick.dx / STICK_RADIUS * 100) : 0;
        // Device pixels to engine mouse units: a swipe across the turn
        // zone is roughly half a turn at the default speed.
        const turn = Math.round(turnAccum * sens * 4 * (window.devicePixelRatio || 1));
        turnAccum = 0;
        Module._daniel_web_move(fwd, side, turn);
      }
    }
    requestAnimationFrame(frame);
  }

  function tap(code) { key(code, true); key(code, false); }

  function setupConsoleInput() {
    const el = $('conin');
    el.addEventListener('beforeinput', (e) => {
      e.preventDefault();
      if (e.inputType === 'deleteContentBackward') tap(127);
      else if (e.inputType === 'insertLineBreak') tap(KEY.enter);
      else if (e.data) for (const c of e.data) {
        const code = c.charCodeAt(0);
        if (code >= 32 && code < 127) tap(code);
      }
    });
    el.addEventListener('keydown', (e) => {
      if (e.key === 'Enter') { e.preventDefault(); tap(KEY.enter); }
      else if (e.key === 'Backspace') { e.preventDefault(); tap(127); }
      else if (e.key === 'Escape') { e.preventDefault(); tap(27); }
      else if (e.key === 'ArrowUp') { e.preventDefault(); tap(KEY.up); }
      else if (e.key === 'ArrowDown') { e.preventDefault(); tap(KEY.down); }
    });
    // A tap on the game brings the keyboard back while the console is open.
    $('game').addEventListener('touchend', () => { if (lastTyping) el.focus(); });
  }

  function start() {
    if (started) return;
    started = true;
    const lefty = $('lefty').checked;
    document.body.classList.toggle('lefty', lefty);
    if (isTouchDevice() || $('forcetouch').checked) $('touch').hidden = false;

    setupStick();
    setupTurn();
    holdButton('b-fire', ACTION.fire, action);
    holdButton('b-use', ACTION.use, action);
    holdButton('b-prev', ACTION.prevweapon, action);
    holdButton('b-next', ACTION.nextweapon, action);
    holdButton('b-map', ACTION.map, action);
    holdButton('b-esc', ACTION.menu, action);
    holdButton('b-con', ACTION.console, action);
    setupConsoleInput();
    holdButton('m-up', KEY.up);
    holdButton('m-down', KEY.down);
    holdButton('m-left', KEY.left);
    holdButton('m-right', KEY.right);
    holdButton('m-ok', KEY.enter);
    holdButton('m-yes', KEY.y);
    holdButton('m-no', KEY.n);

    const run = $('b-run');
    run.addEventListener('click', (e) => {
      e.preventDefault();
      running = !running;
      run.classList.toggle('on', running);
      action(ACTION.run, running);
    });

    // Keep settings between visits.
    for (const id of ['sens', 'lefty', 'forcetouch']) {
      const el = $(id);
      localStorage.setItem('dd-' + id, el.type === 'checkbox' ? el.checked : el.value);
    }
    requestAnimationFrame(frame);
  }

  for (const id of ['sens', 'lefty', 'forcetouch']) {
    const el = $(id), v = localStorage.getItem('dd-' + id);
    if (v === null) continue;
    if (el.type === 'checkbox') el.checked = v === 'true'; else el.value = v;
  }

  window.DanielTouch = { start };
})();
