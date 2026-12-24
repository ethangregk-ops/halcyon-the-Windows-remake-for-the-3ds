/* halcyon-app
name: Pocket Piano
by: Halcyon
version: 1.0
kind: Music
needs: 1
about: A little piano for the stylus. L and R change the octave, X changes the sound. Press A to record what you play, A again to stop, and B to hear it back.
icon:
................
.kkkkkkkkkkkkkk.
.kwkkwkkwwkkwwk.
.kwkkwkkwwkkwwk.
.kwkkwkkwwkkwwk.
.kwkkwkkwwkkwwk.
.kwkkwkkwwkkwwk.
.kwkkwkkwwkkwwk.
.kwwkwwkwwwkwwk.
.kwwkwwkwwwkwwk.
.kwwkwwkwwwkwwk.
.kwwkwwkwwwkwwk.
.kwwkwwkwwwkwwk.
.kkkkkkkkkkkkkk.
................
................
*/
const white = [0, 2, 4, 5, 7, 9, 11, 12, 14, 16], black = [[0, 1], [1, 3], [3, 6], [4, 8], [5, 10], [7, 13], [8, 15]];
const names = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'], shapes = ['Square', 'Soft', 'Flute'], KW = 32, KY = 70;
let oct = 4, shape = 1, on = -1, rec = null, kept = load().song || [], play = null, clock = 0, trail = [];
function hz(k) { return 440 * Math.pow(2, (k + (oct - 4) * 12 - 9) / 12); }
function sound(k, o, s) { const was = [oct, shape]; oct = o; shape = s; tone(hz(k), 600, 60, [0, 1, 2][s]); [oct, shape] = was; trail.push({ k: k + (o - 2) * 12, t: 0 }); if (trail.length > 40) trail.shift(); }
function key(x, y) { if (y < KY) return -1; if (y < KY + 100) for (const [w, k] of black) { const bx = (w + 1) * KW - 10; if (x >= bx && x < bx + 20) return k; } return white[Math.min(9, x / KW | 0)]; }
function hit(k) { on = k; if (k < 0) return; sound(k, oct, shape); if (rec && rec.length < 2000) rec.push([Math.round(clock), k, oct, shape]); }
function frame(dt) {
  clock += dt;
  if (touch.on) { const k = key(touch.x, touch.y); if (touch.start || k != on) hit(k); } else on = -1;
  if (pressed('l') && oct > 2) oct--; if (pressed('r') && oct < 6) oct++; if (pressed('x')) shape = (shape + 1) % 3;
  if (pressed('a')) { if (rec) { if (rec.length) { kept = rec; save({ song: kept }); } rec = null; } else { rec = []; play = null; clock = 0; } }
  if (pressed('b')) { if (play !== null) play = null; else if (kept.length) { rec = null; play = 0; clock = kept[0][0] - 200; } }
  if (play !== null) { while (play < kept.length && kept[play][0] <= clock) { const n = kept[play++]; sound(n[1], n[2], n[3]); } if (play >= kept.length) play = null; }
  bottom.clear('#302820'); bottom.text('Octave ' + oct + ' (L, R)    ' + shapes[shape] + ' (X)', 160, 14, '#ffffff', 1, 0);
  bottom.text(rec ? 'Recording: A to stop' : play !== null ? 'Playing: B to stop' : 'A: record' + (kept.length ? '    B: play it back' : ''), 160, 38, rec ? '#ff7060' : '#c0b8a0', 1, 0);
  white.forEach((k, i) => { bottom.round(i * KW + 1, KY, KW - 2, 166, on == k ? '#ffd890' : '#fffcf4', 4, on == k ? '#f0b850' : '#e4ded0'); bottom.text(names[k % 12], i * KW + 16, 218, '#908878', 1, 0); });
  for (const [w, k] of black) bottom.round((w + 1) * KW - 10, KY, 20, 100, on == k ? '#d08030' : '#383430', 4, on == k ? '#a05818' : '#181410');
  top.fill(0, 0, 400, 240, '#201838', '#503058');
  for (const n of trail) { n.t += dt; const x = 12 + n.k * 5.6, y = 210 - n.t / 9; if (y > -10) top.disc(x, y, Math.max(2, 8 - n.t / 300), ['#ff8080', '#ffb060', '#ffe070', '#90e080', '#70d0e0', '#80a0ff', '#d090ff'][n.k % 7]); }
  trail = trail.filter(n => n.t < 2000); top.fill(0, 214, 400, 26, '#180f28'); top.text('Pocket Piano', 200, 223, '#d0c0e8', 1, 0);
}
