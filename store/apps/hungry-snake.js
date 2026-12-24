/* halcyon-app
name: Hungry Snake
by: Halcyon
version: 1.0
kind: Game
needs: 1
about: Eat the berries and grow, but don't bite yourself. The edges are open: go out on one side and you come in on the other. It gets faster as you grow, and golden berries don't wait. Your best score is kept.
icon:
................
..gggggg........
.gggggggg.......
.gggwkggg.......
.gggkkggg...rr..
.gggggggg..rrrr.
..gggggg...rrrr.
....ggg.....rr..
....ggg.........
....gggggggggg..
.....gggggggggg.
...........gggg.
..ggggggggggggg.
.ggggggggggggg..
.ggg............
................
*/
const S = 10, W = top.w / S, H = 23, OY = 10;
let best = load().best || 0, snake, dir, next, berry, gold, score = 0, wait, state = 'ready', t = 0;
const ways = { up: [0, -1], down: [0, 1], left: [-1, 0], right: [1, 0] };

function free() { let p; do p = [random(W), random(H)]; while (snake.some(s => s[0] == p[0] && s[1] == p[1])); return p; }
function reset() { snake = [[12, 11], [11, 11], [10, 11], [9, 11]]; dir = ways.right; next = []; score = 0; wait = 0; gold = null; berry = free(); state = 'play'; }

function step() {
  if (next.length) dir = next.shift();
  const h = [(snake[0][0] + dir[0] + W) % W, (snake[0][1] + dir[1] + H) % H];
  if (snake.some((s, i) => i < snake.length - 1 && s[0] == h[0] && s[1] == h[1])) {
    state = 'over'; tune('A3 F3 D3 A2:3', 110, 60, 0);
    if (score > best) { best = score; save({ best }); }
    return;
  }
  snake.unshift(h);
  if (h[0] == berry[0] && h[1] == berry[1]) { score += 10; berry = free(); tone(660, 60, 50); if (score % 50 == 0) gold = { at: free(), left: 45 }; }
  else if (gold && h[0] == gold.at[0] && h[1] == gold.at[1]) { score += 50; gold = null; tune('E5 G5 C6:2', 60, 50); }
  else snake.pop();
  if (gold && --gold.left <= 0) gold = null;
}
function turn(w) {
  const d = ways[w], last = next.length ? next[next.length - 1] : dir;
  if (d[0] != -last[0] || d[1] != -last[1]) if (d != last && next.length < 3) next.push(d);
}
function drawTop() {
  top.clear('#182818');
  for (let y = 0; y < H; y++) for (let x = y & 1; x < W; x += 2) top.fill(x * S, OY + y * S, S, S, '#1d301d');
  top.text('Score ' + score, 4, 1, '#ffffff', 1); top.text('Best ' + best, 396, 1, '#ffe070', 1, 1);
  if (!snake) return;
  top.disc(berry[0] * S + 5, OY + berry[1] * S + 5, 4, '#e04050'); top.dot(berry[0] * S + 4, OY + berry[1] * S + 3, '#ffffff');
  if (gold && (gold.left > 12 || gold.left & 1)) top.disc(gold.at[0] * S + 5, OY + gold.at[1] * S + 5, 5, '#ffd040');
  snake.forEach((s, i) => top.round(s[0] * S, OY + s[1] * S, S, S, i ? '#60c060' : '#a0f080', i ? 3 : 4, i ? '#409848' : '#60c860'));
  const h = snake[0]; top.dot(h[0] * S + 3, OY + h[1] * S + 4, 0); top.dot(h[0] * S + 6, OY + h[1] * S + 4, 0);
}
const pads = { up: [130, 60], down: [130, 160], left: [70, 110], right: [190, 110] };
function drawBottom() {
  bottom.clear('#203020');
  for (const k in pads) { const [x, y] = pads[k], on = ways[k] == dir; bottom.round(x, y, 60, 46, on ? '#70c070' : '#407048', 10, on ? '#409048' : '#284830'); }
  bottom.text(state == 'play' ? 'D-pad, Circle Pad or tap' : state == 'over' ? 'Ouch! Press A to play again' : 'Press A or tap to start', 160, 20, '#ffffff', 1, 0);
}
function frame(dt) {
  t += dt;
  if (state != 'play') { if (pressed('a') || (touch.start && t > 400)) reset(); }
  else {
    for (const k in ways) if (pressed(k)) turn(k);
    if (Math.abs(pad.x) > 0.6 || Math.abs(pad.y) > 0.6) turn(Math.abs(pad.x) > Math.abs(pad.y) ? (pad.x > 0 ? 'right' : 'left') : (pad.y > 0 ? 'up' : 'down'));
    if (touch.start) for (const k in pads) { const [x, y] = pads[k]; if (touch.x >= x && touch.x < x + 60 && touch.y >= y && touch.y < y + 46) turn(k); }
    wait += dt; const every = Math.max(60, 150 - snake.length * 2);
    if (wait >= every) { wait = Math.min(wait - every, every); step(); if (state == 'over') t = 0; }
  }
  drawTop(); drawBottom();
  if (state == 'ready') top.text('Hungry Snake', 200, 90, '#a0f080', 4, 0);
  if (state == 'over') { top.fade(0, 80, 400, 70, 0, 18); top.text('Game over', 200, 92, '#ffffff', 4, 0); top.text(score + ' points', 200, 124, '#ffe070', 3, 0); }
}
