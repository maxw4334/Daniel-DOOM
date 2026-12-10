// Daniel DOOM web launcher: keeps the player's WADs in IndexedDB (via
// Emscripten's IDBFS) and starts the engine with the chosen IWAD.
'use strict';

const WADDIR = '/wads';
const HOMEDIR = '/home/web_user';
const PREFDIR = '/libsdl';
const IWADS = [
  // file name, label, extra arguments
  ['doompres.wad', 'Press Release Beta (1993)', 'beta'],
  ['doom.wad', 'Doom / Ultimate Doom', ''],
  ['doom2.wad', 'Doom II', ''],
  ['doom1.wad', 'Doom (shareware)', ''],
  ['tnt.wad', 'TNT: Evilution', ''],
  ['plutonia.wad', 'The Plutonia Experiment', ''],
  ['freedoom1.wad', 'Freedoom: Phase 1', ''],
  ['freedoom2.wad', 'Freedoom: Phase 2', ''],
];

// Console versions, played from the player's own disc image or cartridge
// ROM over a PC IWAD: [file pattern, label, switch, IWAD needed].
const CONSOLES = [
  [/\.(bin|iso)$/i, 'PlayStation Doom', '-psx', 'doom2.wad'],
  [/\.(sfc|smc)$/i, 'SNES Doom', '-snes', 'doom.wad'],
  [/\.j64$/i, 'Jaguar Doom', '-jaguar', 'doom2.wad'],
  [/\.32x$/i, '32X Doom', '-32x', 'doom2.wad'],
  [/\.gba$/i, 'Game Boy Advance Doom', '-gba', 'doom2.wad'],
];

let persistent = false;
let running = false;

function $(id) { return document.getElementById(id); }
function status(msg) { $('status').textContent = msg || ''; }

function syncfs(populate) {
  if (!persistent) return Promise.resolve();
  return new Promise((resolve) => {
    try {
      FS.syncfs(populate, (err) => {
        if (err) console.warn('syncfs', err);
        resolve();
      });
    } catch (e) {
      resolve();
    }
  });
}

function listWads() {
  try {
    return FS.readdir(WADDIR).filter((n) => n !== '.' && n !== '..').sort();
  } catch (e) {
    return [];
  }
}

function findWad(name) {
  return listWads().find((n) => n.toLowerCase() === name) || null;
}

function sizeText(bytes) {
  return bytes > 1048576 ? (bytes / 1048576).toFixed(1) + ' MB'
                         : Math.ceil(bytes / 1024) + ' KB';
}

function refresh() {
  const files = listWads();
  const ul = $('wadlist');
  ul.innerHTML = '';
  if (files.length === 0) {
    ul.innerHTML = '<li class="empty">None yet.</li>';
  }
  for (const f of files) {
    const li = document.createElement('li');
    const size = FS.stat(WADDIR + '/' + f).size;
    li.innerHTML = '<span></span><button title="Remove">remove</button>';
    li.firstChild.textContent = f + '  (' + sizeText(size) + ')';
    li.lastChild.onclick = async () => {
      FS.unlink(WADDIR + '/' + f);
      await syncfs(false);
      refresh();
    };
    ul.appendChild(li);
  }

  const games = $('games');
  games.innerHTML = '';
  const releaseWad = ['doom.wad', 'doom2.wad', 'freedoom1.wad', 'freedoom2.wad',
                      'doomu.wad', 'tnt.wad', 'plutonia.wad'].map(findWad).find((x) => x);
  const pwads = files.filter((f) => !IWADS.some(([n]) => n === f.toLowerCase())
                                   && /\.wad$/i.test(f));
  for (const [name, label, kind] of IWADS) {
    const file = findWad(name);
    if (!file) continue;
    const b = document.createElement('button');
    b.textContent = label;
    if (kind === 'beta') {
      b.className = 'beta';
      if (!releaseWad) {
        b.disabled = true;
        b.title = 'Also needs DOOM.WAD, DOOM2.WAD or freedoom1.wad';
        b.textContent += ' (needs DOOM.WAD/DOOM2.WAD/Freedoom)';
      }
    }
    b.onclick = () => start(file, kind === 'beta' ? releaseWad : null);
    games.appendChild(b);
  }
  for (const f of files) {
    const c = CONSOLES.find(([re]) => re.test(f));
    if (!c) continue;
    // A disc's audio tracks (Track 2 onwards) are not playable on their own.
    if (/track[\s_]*0*([2-9]|\d\d)\b/i.test(f)) continue;
    const [, label, sw, needs] = c;
    const iwad = findWad(needs);
    const b = document.createElement('button');
    b.textContent = label + '  (' + f + ')';
    if (!iwad) {
      b.disabled = true;
      b.textContent += ' (needs ' + needs.toUpperCase() + ')';
    }
    b.onclick = () => start(iwad, null, [sw, WADDIR + '/' + f]);
    games.appendChild(b);
  }
  if (!games.children.length) {
    games.innerHTML = '<p class="hint">Add an IWAD to play.</p>';
  }

  // Other WADs (mods) can be ticked to load on top of the game.
  const box = $('pwads');
  box.innerHTML = '';
  for (const f of pwads) {
    const l = document.createElement('label');
    l.className = 'row';
    l.innerHTML = '<input type="checkbox"> ';
    l.firstChild.value = f;
    l.appendChild(document.createTextNode(f));
    box.appendChild(l);
  }
  $('pwadsection').hidden = pwads.length === 0;
}

async function addFiles(fileList) {
  for (const f of fileList) {
    status('Storing ' + f.name + '…');
    const data = new Uint8Array(await f.arrayBuffer());
    // The engine's command line is split on spaces.
    FS.writeFile(WADDIR + '/' + f.name.replace(/\s+/g, '_'), data);
  }
  await syncfs(false);
  status('');
  refresh();
}

function start(iwad, betaSource, consoleArgs) {
  if (running) return;
  running = true;
  let args = ['-iwad', WADDIR + '/' + iwad];
  if (betaSource) args.push('-betasounds', WADDIR + '/' + betaSource);
  if (consoleArgs) args.push(...consoleArgs);
  const ver = $('version').value;
  if (ver && !betaSource && !consoleArgs) args.push('-gameversion', ver);
  try { localStorage.setItem('dd-version', ver); } catch (e) {}
  const extra = Array.from(document.querySelectorAll('#pwads input:checked'))
    .map((c) => WADDIR + '/' + c.value);
  if (extra.length) args.push('-file', ...extra);

  $('launcher').hidden = true;
  $('game').hidden = false;
  const el = document.documentElement;
  if (el.requestFullscreen) el.requestFullscreen().catch(() => {});
  if (screen.orientation && screen.orientation.lock) {
    screen.orientation.lock('landscape').catch(() => {});
  }
  window.DanielTouch && window.DanielTouch.start();

  // Save settings and savegames back to IndexedDB now and then.
  setInterval(() => syncfs(false), 15000);
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) syncfs(false);
  });

  Module.ccall('daniel_web_main', 'number', ['string'], [args.join(' ')],
               { async: true });
}

var Module = {
  canvas: document.getElementById('canvas'),
  // SDL 2.32's audio code calls dynCall("vp", ...), which this Emscripten
  // (3.1.6) only resolves through Module.dynCall_vp.
  dynCall_vp: (ptr, arg) => wasmTable.get(ptr)(arg),
  print: (t) => console.log(t),
  printErr: (t) => console.warn(t),
  preRun: [() => {
    // Files that ship with the page (served as text, the only kind of
    // file the artifact host serves besides scripts and media).
    FS.mkdir('/data');
    ENV.DOOMWADPATH = '/data';
    addRunDependency('doom12');
    fetch('doom12.deh.txt').then((r) => r.ok ? r.text() : Promise.reject(r.status))
      .then((t) => FS.writeFile('/data/doom12.deh', t))
      .catch((e) => console.warn('doom12.deh:', e))
      .finally(() => removeRunDependency('doom12'));
    FS.mkdir(WADDIR);
    try { FS.mkdir(HOMEDIR); } catch (e) {}
    ENV.HOME = HOMEDIR;
    // Keep WADs, settings and saves in IndexedDB.  Where the browser has
    // none (some private modes and embedded frames) everything still works
    // for this visit, but nothing is kept.
    try {
      if (!window.indexedDB) throw new Error('no IndexedDB');
      FS.mount(IDBFS, {}, WADDIR);
      FS.mount(IDBFS, {}, HOMEDIR);
      // SDL's preference path: settings, saves and the converted
      // PlayStation WAD.
      try { FS.mkdir(PREFDIR); } catch (e) {}
      FS.mount(IDBFS, {}, PREFDIR);
      persistent = true;
    } catch (e) {
      console.warn('No persistent storage:', e);
      return;
    }
    addRunDependency('idbfs');
    let done = false;
    const finish = (err) => {
      if (done) return;
      done = true;
      if (err) { console.warn('IndexedDB:', err); persistent = false; }
      removeRunDependency('idbfs');
    };
    setTimeout(() => finish('timed out'), 5000);
    try { FS.syncfs(true, finish); } catch (e) { finish(e); }
  }],
  onRuntimeInitialized: () => {
    try { $('version').value = localStorage.getItem('dd-version') || ''; } catch (e) {}
    refresh();
    status(persistent ? '' : 'This browser is not keeping files here: '
                           + 'add your WADs again on each visit.');
  },
  onAbort: (what) => status('The engine stopped: ' + what),
  setStatus: (t) => { if (!running) status(t); },
};

// Browsers keep audio suspended until a user gesture, and iOS only counts
// touchend/click (SDL's own unlock listens for touchstart).  iOS also mutes
// Web Audio when the ring/silent switch is on silent unless the page asks
// for a "playback" audio session.
function unlockAudio() {
  try {
    if (navigator.audioSession) navigator.audioSession.type = 'playback';
  } catch (e) {}
  const ctx = Module.SDL2 && Module.SDL2.audioContext;
  if (ctx && ctx.state !== 'running') ctx.resume().catch(() => {});
}
for (const ev of ['touchend', 'click', 'keydown', 'pointerup'])
  window.addEventListener(ev, unlockAudio, { capture: true, passive: true });

window.addEventListener('error', (e) => status('Error: ' + e.message));
$('wadfile').addEventListener('change', (e) => addFiles(e.target.files));
status('Loading engine…');
