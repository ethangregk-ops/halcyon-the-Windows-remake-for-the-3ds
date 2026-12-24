/* halcyon-app
name: Dice and Coins
by: Halcyon
version: 1.0
kind: Tool
needs: 1
about: For board games without dice, and for making up your mind. One to six dice with 4 to 20 sides, or a coin. Tap or press A to throw.
icon:
................
..kkkkkkkkkkkk..
.kwwwwwwwwwwwwk.
.kwwkkwwwwkkwwk.
.kwwkkwwwwkkwwk.
.kwwwwwwwwwwwwk.
.kwwwwwwwwwwwwk.
.kwwwwwkkwwwwwk.
.kwwwwwkkwwwwwk.
.kwwwwwwwwwwwwk.
.kwwwwwwwwwwwwk.
.kwwkkwwwwkkwwk.
.kwwkkwwwwkkwwk.
.kwwwwwwwwwwwwk.
..kkkkkkkkkkkk..
................
*/
const kinds = [4, 6, 8, 10, 12, 20]; const k0 = load(); let n = k0.n || 2, sides = k0.sides || 6, coin = !!k0.coin, v = [], roll = 0, last = [], beat = 0;
const pips = { 1: [4], 2: [0, 8], 3: [0, 4, 8], 4: [0, 2, 6, 8], 5: [0, 2, 4, 6, 8], 6: [0, 2, 3, 5, 6, 8] };
function any() { v = Array.from({ length: coin ? 1 : n }, () => random(coin ? 2 : sides) + 1); }
function go() { roll = 700; beat = 0; }
function sum() { return v.reduce((a, b) => a + b, 0); }
function die(x, y, q) {
  top.round(x, y, 80, 80, '#fffdf4', 14, '#d8d2c0');
  if (sides == 6) for (const p of pips[q]) top.disc(x + 18 + p % 3 * 22, y + 18 + (p / 3 | 0) * 22, 7, '#282420'); else { top.text(q, x + 40, y + 28, '#a03028', 4, 0); top.text('d' + sides, x + 40, y + 60, '#989080', 1, 0); }
}
function frame(dt) {
  if (!v.length) any();
  if (roll > 0) { roll -= dt; beat -= dt; if (beat <= 0) { any(); tone(random(200) + 200, 20, 35, 3); beat = 60 + (700 - roll) / 6; } if (roll <= 0) { tone(coin ? 1200 : 500, 90, 45, 1); last.unshift(coin ? (v[0] == 1 ? 'Heads' : 'Tails') : String(sum())); last.length = Math.min(last.length, 12); } }
  else {
    let ch = false; if (pressed('a')) go(); if (pressed('up') && n < 6) { n++; ch = 1; } if (pressed('down') && n > 1) { n--; ch = 1; }
    if (touch.start) { const { x, y } = touch; if (y >= 180) go(); else if (y >= 34 && y < 74) { const i = x / 46 | 0; if (i < 6) { sides = kinds[i]; coin = false; } else coin = true; ch = 1; } else if (y >= 106 && y < 146) { const i = (x - 22) / 46 | 0; if (i >= 0 && i < 6) { n = i + 1; coin = false; ch = 1; } } }
    if (ch) { any(); save({ n, sides, coin }); tone(600, 25, 30, 1); }
  }
  top.fill(0, 0, 400, 240, '#206848', '#103828');
  if (coin) { const s = roll > 0 ? Math.abs(Math.cos(roll / 40)) : 1, h = v[0] == 1; for (let i = -60; i <= 60; i++) { const w = Math.sqrt(3600 - i * i) * s; top.line(200 - w, 100 + i, 200 + w, 100 + i, h ? '#e8c050' : '#c8ccd4'); } if (s > 0.7) top.text(h ? 'HEADS' : 'TAILS', 200, 90, '#403010', 4, 0); }
  else { const row = n > 3 ? 3 : n, two = n > 3; v.forEach((q, i) => { const r = i / 3 | 0, c = r ? n - 3 : row; die(200 - c * 48 + 8 + (i % 3) * 96, two ? 12 + r * 94 : 56, q); }); if (n > 1 && roll <= 0) top.text('Total ' + sum(), 200, 210, '#ffffff', 3, 0); }
  bottom.clear('#203830'); bottom.text('Sides', 160, 18, '#c0d8cc', 1, 0);
  for (let i = 0; i < 7; i++) { const on = i < 6 ? !coin && sides == kinds[i] : coin; bottom.round(i * 46 + 1, 34, 42, 38, on ? '#f0d070' : '#48705c', 8); bottom.text(i < 6 ? kinds[i] : 'Coin', i * 46 + 22, 49, on ? '#302808' : '#ffffff', 1, 0); }
  bottom.text('How many', 160, 90, '#c0d8cc', 1, 0); for (let i = 0; i < 6; i++) { const on = !coin && n == i + 1; bottom.round(22 + i * 46, 106, 42, 38, on ? '#f0d070' : '#48705c', 8); bottom.text(i + 1, 43 + i * 46, 121, on ? '#302808' : '#ffffff', 1, 0); }
  bottom.text(last.length ? 'Before: ' + last.join(' ') : '', 160, 158, '#90b0a0', 0, 0); bottom.round(40, 182, 240, 46, '#e06848', 12, '#b84830'); bottom.text(coin ? 'Flip' : 'Throw', 160, 197, '#ffffff', 3, 0);
}
any();
