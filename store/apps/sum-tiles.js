/* halcyon-app
name: Sum Tiles
by: Halcyon
version: 1.0
kind: Game
needs: 1
about: Slide the stones with the D-pad or the stylus. Two alike join into the next stone up. How far can you get before the board fills? Your game is kept when you close it, and Y takes a move back.
icon:
................
.bbbbbb.gggggg..
.bbbbbb.gggggg..
.bbwwbb.gwggwg..
.bbwwbb.ggwwgg..
.bbbbbb.gggggg..
.bbbbbb.gggggg..
................
.oooooo.pppppp..
.oooooo.pppppp..
.owwwwo.pwppwp..
.owwwwo.pwppwp..
.oooooo.pppppp..
.oooooo.pppppp..
................
................
*/
const N = 4, Z = 52, GX = (320 - N * Z) / 2, GY = 16;
const cols = ['#2c3448', '#4878b0', '#3f9890', '#48a050', '#90a838', '#c89830', '#d07030', '#c84848', '#b04080', '#8050b8', '#5858d0', '#e0c050', '#f0f0f0'];
const kept = load();
let b = kept.b || null, score = kept.score || 0, best = kept.best || 0, undo = null, over = false, slide = [], anim = 1, from = null, won = kept.won || false;

function empty() { const e = []; b.forEach((v, i) => v || e.push(i)); return e; }
function drop() { const e = empty(); if (e.length) b[e[random(e.length)]] = random(10) ? 1 : 2; }
function start() { b = Array(N * N).fill(0); score = 0; undo = null; over = false; won = false; drop(); drop(); keep(); }
function keep() { save({ b, score, best, won }); }
function stuck() { return b.every((v, i) => v && (i % N == N - 1 || b[i + 1] != v) && (i >= N * (N - 1) || b[i + N] != v)); }
function move(dx, dy) {
  if (over) return;
  const was = b.slice(), out = Array(N * N).fill(0); let gain = 0, hop = [], top_ = 0;
  for (let l = 0; l < N; l++) {
    let k = 0, last = -1;
    for (let q = 0; q < N; q++) {
      const at = dx ? l * N + (dx > 0 ? N - 1 - q : q) : (dy > 0 ? N - 1 - q : q) * N + l, v = b[at];
      if (!v) continue;
      const put = i => dx ? l * N + (dx > 0 ? N - 1 - i : i) : (dy > 0 ? N - 1 - i : i) * N + l;
      if (last == v) { out[put(k - 1)] = v + 1; gain += 1 << (v + 1); top_ = Math.max(top_, v + 1); hop.push([at, put(k - 1), v]); last = -1; }
      else { out[put(k)] = v; hop.push([at, put(k), v]); last = v; k++; }
    }
  }
  if (out.every((v, i) => v == was[i])) return;
  undo = { b: was, score }; b = out; score += gain; if (score > best) best = score; slide = hop; anim = 0; drop();
  tone(gain ? 300 + top_ * 60 : 200, gain ? 70 : 30, 40, 1);
  if (top_ == 11 && !won) { won = true; tune('C5 E5 G5 C6:3', 110, 60); }
  if (stuck()) { over = true; tune('E4 C4 A3:3', 180, 50); }
  keep();
}
function stone(x, y, v) {
  bottom.round(x + 2, y + 2, Z - 4, Z - 4, cols[Math.min(v, 12)], 8); if (!v) return;
  const s = String(1 << v), z = s.length < 3 ? 4 : s.length < 4 ? 3 : 2;
  bottom.text(s, x + Z / 2, y + Z / 2 - [0, 0, 6, 8, 10][z], v == 12 || v == 11 ? '#202020' : '#ffffff', z, 0);
}
let sx, sy, down = false;
function frame(dt) {
  if (!b) start();
  if (repeated('left')) move(-1, 0); else if (repeated('right')) move(1, 0); else if (repeated('up')) move(0, -1); else if (repeated('down')) move(0, 1);
  if (pressed('y') && undo) { b = undo.b; score = undo.score; undo = null; over = false; anim = 1; keep(); }
  if (pressed('x') || (over && pressed('a'))) start();
  if (touch.start) { sx = touch.x; sy = touch.y; down = true; if (over) { start(); down = false; } }
  if (down && touch.on) { const dx = touch.x - sx, dy = touch.y - sy; if (Math.max(Math.abs(dx), Math.abs(dy)) > 24) { down = false; Math.abs(dx) > Math.abs(dy) ? move(Math.sign(dx), 0) : move(0, Math.sign(dy)); } }
  anim = Math.min(1, anim + dt / 90);
  bottom.clear('#1c2130'); bottom.round(GX - 6, GY - 6, N * Z + 12, N * Z + 12, '#252c3e', 10);
  for (let i = 0; i < N * N; i++) stone(GX + i % N * Z, GY + (i / N | 0) * Z, 0);
  if (anim < 1) for (const [f, t, v] of slide) stone(GX + (f % N + (t % N - f % N) * anim) * Z, GY + ((f / N | 0) + ((t / N | 0) - (f / N | 0)) * anim) * Z, v);
  else b.forEach((v, i) => v && stone(GX + i % N * Z, GY + (i / N | 0) * Z, v));
  top.fill(0, 0, 400, 240, '#303a58', '#141824'); top.text('Sum Tiles', 200, 30, '#ffffff', 4, 0);
  top.text('Score', 110, 90, '#a0b0d0', 1, 0); top.text(score, 110, 106, '#ffffff', 4, 0); top.text('Best', 290, 90, '#a0b0d0', 1, 0); top.text(best, 290, 106, '#ffe070', 4, 0);
  top.text(over ? 'No moves left. A: new game   Y: one back' : won ? '2048! Keep going?' : 'Join two alike to make the next', 200, 160, '#ffffff', 1, 0);
  top.text('Y: take back    X: new game    START: menu', 200, 200, '#a0b0d0', 1, 0);
}
