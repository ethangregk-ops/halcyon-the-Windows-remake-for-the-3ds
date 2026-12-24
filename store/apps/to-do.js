/* halcyon-app
name: To-Do
by: Halcyon
version: 1.0
kind: Tool
needs: 1
about: A list of things to do. Tap Add and type; tap the box when it's done. Up to 200 things, kept on your SD card. The top screen shows how the day is going.
icon:
................
..kkkkkkkkkkkk..
..kwwwwwwwwwwk..
..kwkkkwwwwwwk..
..kwkgkweeeewk..
..kwkkkwwwwwwk..
..kwwwwwwwwwwk..
..kwkkkwwwwwwk..
..kwkgkweeeewk..
..kwkkkwwwwwwk..
..kwwwwwwwwwwk..
..kwkkkwwwwwwk..
..kwkwkweeeewk..
..kwkkkwwwwwwk..
..kkkkkkkkkkkk..
................
*/
let list = load().list || [], at = 0, first = 0;
const ROWS = 7, RH = 26;
function keep() { save({ list }); }
function add() { if (list.length < 200) ask('What is there to do?', '', s => { if (s && s.trim()) { list.push({ t: s.trim(), d: 0 }); at = list.length - 1; keep(); tone(700, 50, 40, 1); } }); }
function tick(i) { list[i].d = list[i].d ? 0 : 1; keep(); if (list[i].d) tune('E5 A5', 70, 45); else tone(300, 40, 30, 1); }
function drop(i) { list.splice(i, 1); keep(); tone(220, 60, 40, 1); }
function edit(i) { ask('Change it', list[i].t, s => { if (s && s.trim()) { list[i].t = s.trim(); keep(); } }); }
function button(x, w, words, on) { bottom.round(x, 208, w, 26, on ? '#4070b0' : '#b0b6c0', 6, on ? '#305890' : '#98a0ac'); bottom.text(words, x + w / 2, 217, on ? '#ffffff' : '#303030', 1, 0); }
function frame() {
  if (repeated('up') && at > 0) at--; if (repeated('down') && at < list.length - 1) at++;
  if (list.length) { if (pressed('a')) tick(at); if (pressed('y')) edit(at); }
  if (pressed('x')) add();
  if (touch.start) {
    if (touch.y < 200) { const i = first + ((touch.y - 14) / RH | 0); if (touch.y >= 14 && i < list.length) { if (touch.x < 36 && at < list.length) tick(i); at = i; } }
    else if (touch.x < 80) add(); else if (list.length && touch.x < 158) edit(at); else if (list.length && touch.x < 236) drop(at); else if (touch.x >= 236) { list = list.filter(x => !x.d); keep(); }
  }
  at = Math.max(0, Math.min(at, list.length - 1)); if (at < first) first = at; if (at >= first + ROWS) first = at - ROWS + 1; first = Math.max(0, Math.min(first, list.length - ROWS));
  bottom.clear('#f4f1e8');
  for (let r = 0; r < ROWS && first + r < list.length; r++) {
    const i = first + r, y = 14 + r * RH, x = list[i]; if (i == at) bottom.fill(0, y, 320, RH, '#dce6f4');
    bottom.box(12, y + 6, 14, 14, '#404850'); if (x.d) { bottom.line(14, y + 13, 18, y + 17, '#209040'); bottom.line(18, y + 17, 25, y + 7, '#209040'); bottom.line(14, y + 14, 18, y + 18, '#209040'); bottom.line(18, y + 18, 25, y + 8, '#209040'); }
    const s = x.t.length > 46 ? x.t.slice(0, 44) + '..' : x.t; bottom.text(s, 36, y + 9, x.d ? '#9098a0' : '#202428', 1); if (x.d) bottom.line(36, y + 13, 36 + textWidth(s), y + 13, '#9098a0');
    bottom.line(8, y + RH - 1, 312, y + RH - 1, '#ddd8cc');
  }
  if (!list.length) bottom.text('Nothing to do. Tap Add.', 160, 90, '#909088', 1, 0);
  button(4, 74, 'Add', 1); button(82, 74, 'Change'); button(160, 74, 'Remove'); button(238, 78, 'Clear done');
  const done = list.filter(x => x.d).length, n = list.length, d = new Date();
  top.fill(0, 0, 400, 240, '#5088b8', '#a8d0d8'); const days = ['Sunday', 'Monday', 'Tuesday', 'Wednesday', 'Thursday', 'Friday', 'Saturday'], mon = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October', 'November', 'December'];
  top.text(days[d.getDay()], 200, 40, '#ffffff', 4, 0); top.text(mon[d.getMonth()] + ' ' + d.getDate(), 200, 72, '#ffffff', 3, 0);
  top.round(60, 120, 280, 20, '#407090', 10); if (n && done) top.round(60, 120, Math.max(20, 280 * done / n), 20, '#ffffff', 10, '#c0f0c0');
  top.text(n ? done == n ? 'All done. Well done!' : done + ' of ' + n + ' done' : 'A free day', 200, 156, '#ffffff', 3, 0);
}
