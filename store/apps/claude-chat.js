/* halcyon-app
name: Claude Chat
by: Halcyon
version: 1.0
kind: Tool
needs: 2
uses: claude
about: Talk to Claude, Anthropic's AI. It needs your own API key, and your Claude account pays for what you ask: the cost is always on the screen. Keeps your last chats. Claude can be wrong, so check what matters. Unofficial: not made by Anthropic.
icon:
................
..kkkkkkkkkkk...
.koooooooooook..
.koooooooooook..
.kowwoooowwook..
.koooooooooook..
.kowwwwwwoooook.
.koooooooooook..
.koooooooooook..
..kkkkooookkk...
.....kooook.....
.....koook......
.....kook.......
.....kkk........
................
................
*/
// Prices are dollars for a million tokens: read, written, read again from the cache, put in the cache.
const MODELS = [
  { id: 'claude-opus-5-6', name: 'Opus', note: 'the best answers', p: [4, 20, 0.2, 5], fall: 1 },
  { id: 'claude-sonnet-5-6', name: 'Sonnet', note: 'very good, half the price', p: [2, 10, 0.1, 2.5], fall: 1 },
  { id: 'claude-haiku-5-5', name: 'Haiku', note: 'quick and very cheap', p: [0.1, 0.5, 0.01, 0.125] }];
const DEPTH = [['low', 'Quick'], ['medium', 'Normal'], ['high', 'Deep']];
const FULL = 40000, KEEP = 55000, COLS = [64, 42], ROWS = [21, 15], STEP = [11, 15];
const kept = load();
let chats = kept.chats || [], cur = kept.cur || 0, model = kept.model || 0, depth = kept.depth ?? 1, big = kept.big || 0, spent = kept.spent || 0;
let busy = '', got = '', note = '', usage = null, stop = '', scroll = 0, stick = true, lines = [], drawn = null, view = 'chat', t = 0, last = 0;
if (!chats.length) chats.push({ m: [], c: 0 });
if (cur >= chats.length) cur = 0;
const chat = () => chats[cur];

function keep() {
  for (;;) {
    const all = { chats, cur, model, depth, big, spent };
    try { if (JSON.stringify(all).length < KEEP || chats.length < 2) { save(all); return; } } catch (e) { if (chats.length < 2) return; }
    let old = chats.length - 1; if (old == cur) old--; chats.splice(old, 1); if (cur > old) cur--;       // the oldest one makes room
  }
}
function wrap(words, w) {
  const out = [];
  for (let l of plain(words).split('\n')) {
    l = l.replace(/\s+$/, ''); const ind = Math.min((/^ */.exec(l) || [''])[0].length, 12);
    if (!l) { out.push(''); continue; }
    for (let first = true; l; first = false) {
      const room = first ? w : w - ind; if (l.length <= room) { out.push((first ? '' : ' '.repeat(ind)) + l); break; }
      let k = l.lastIndexOf(' ', room); if (k < room / 3) k = room; out.push((first ? '' : ' '.repeat(ind)) + l.slice(0, k)); l = l.slice(k).replace(/^ /, '');
    }
  }
  return out;
}
const tidy = s => s.replace(/ ?[\u{1F000}-\u{1FAFF}\u2600-\u27BF\uFE0F\u200D]+/gu, '').replace(/\*\*(.+?)\*\*/g, '$1').replace(/^#+ +/gm, '').replace(/^```.*$/gm, '').replace(/`([^`\n]+)`/g, '$1');
let done = [], doneOf = null, doneN = -1, doneBig = -1;
function layout() {
  const c = chat(), w = COLS[big];
  if (doneOf != c || doneN != c.m.length || doneBig != big) {                     // finished messages are only broken into lines once
    done = []; doneOf = c; doneN = c.m.length; doneBig = big;
    for (const m of c.m) { for (const l of wrap(m.u ? m.t : tidy(m.t), w)) done.push([l, m.u ? 1 : 0]); if (m.n) for (const l of wrap(m.n, w)) done.push([l, 2]); done.push(['', 0]); }
  }
  lines = got ? done.concat(wrap(tidy(got), w).map(l => [l, 0])) : done;
  if (note) lines = lines.concat([['', 0]], wrap(note, w).map(l => [l, 2]));
}
function send(words) {
  const c = chat(); note = ''; if (words) { c.m.push({ u: 1, t: words }); if (!c.name) c.name = words.slice(0, 40); }
  const ms = c.m.map(m => ({ role: m.u ? 'user' : 'assistant', content: m.t })); if (!ms.length || ms[ms.length - 1].role != 'user') return;
  const M = MODELS[model], d = new Date();
  const body = { model: M.id, max_tokens: 16000, stream: true, output_config: { effort: DEPTH[depth][0] }, cache_control: { type: 'ephemeral' },
    system: 'You are talking with someone through Claude Chat, an app on a Nintendo 3DS running the homebrew system Halcyon. The screen shows about 20 short lines of plain text and they type with a stylus, so keep answers short unless they ask for more, and write plain text: no tables, headings, bold or other Markdown. Short lists with "-" are fine. You only see this chat: you can\'t browse the web, see pictures or control the 3DS. The date is ' + d.toDateString() + '.',
    messages: ms };
  if (M.fall) body.fallbacks = 'default';
  busy = 'Asking Claude'; got = ''; usage = { in: 0, out: 0, read: 0, put: 0 }; stop = ''; stick = true; last = 0;
  claude.send(body, event, M.fall ? 'server-side-fallback-2026-07-01' : undefined);
}
function count(u) { if (!u) return; usage.in = u.input_tokens ?? usage.in; usage.out = u.output_tokens ?? usage.out; usage.read = u.cache_read_input_tokens ?? usage.read; usage.put = u.cache_creation_input_tokens ?? usage.put; }
function pay() { const p = MODELS[model].p, c = (usage.in * p[0] + usage.out * p[1] + usage.read * p[2] + usage.put * p[3]) / 1e6; chat().c = (chat().c || 0) + c; spent += c; usage = { in: 0, out: 0, read: 0, put: 0 }; }
function finish(extra) {
  const c = chat(); pay(); if (got.trim()) c.m.push({ t: got.trim(), n: extra || undefined }); else { note = extra || 'Claude sent nothing back. A: try again'; }
  got = ''; busy = ''; keep(); tone(880, 60, 25, 1);
}
const WHY = {
  authentication_error: 'Claude didn\'t accept the key. Tap Setup, then Change the key.', billing_error: 'The Claude account needs credit: add some at platform.claude.com.', permission_error: 'This key isn\'t allowed to do that.', not_found_error: 'This account can\'t use that model: choose another in Setup.',
  rate_limit_error: 'Too many questions at once, or a spending limit was reached. Wait a little, then press A.', overloaded_error: 'Claude is very busy right now. Wait a little, then press A.', api_error: 'Something went wrong at Claude\'s end. Press A to try again.', timeout_error: 'That took too long. Press A to try again.', request_too_large: 'This chat is too long: start a new one.' };
function event(e) {
  if (e.type == 'error') {
    const k = e.error && e.error.type, why = k == 'not_allowed' ? 'Not sent.' : WHY[k] || (e.error && e.error.message) || 'It didn\'t work.';
    if (got) finish('(Cut off: ' + why + ')'); else { busy = ''; note = why + (k == 'connection' ? ' A: try again' : ''); pay(); keep(); tone(200, 150, 30, 0); } return;
  }
  if (e.type == 'message_start') { count(e.message && e.message.usage); busy = 'Thinking'; }
  else if (e.type == 'content_block_start') { if (e.content_block && e.content_block.type == 'text') { busy = 'Answering'; if (got) got += '\n\n'; } else if (!got) busy = 'Thinking'; }
  else if (e.type == 'content_block_delta') { if (e.delta && e.delta.type == 'text_delta') got += e.delta.text; }
  else if (e.type == 'message_delta') { count(e.usage); if (e.delta && e.delta.stop_reason) stop = e.delta.stop_reason; }
  else if (e.type == 'message_stop') {
    if (stop == 'refusal') { const c = chat(); got = ''; pay(); busy = ''; if (c.m.length && c.m[c.m.length - 1].u) { c.m.pop(); if (!c.m.length) c.name = ''; } note = 'Claude can\'t help with that one. It was taken out of the chat: try asking something else.'; keep(); }
    else finish(stop == 'max_tokens' ? '(That\'s as long as one answer can be. Ask it to go on.)' : '');
  }
}
function write() {
  if (busy) return; if (JSON.stringify(chat().m).length > FULL) { note = 'This chat is full. Tap New to start another; this one stays under Chats.'; stick = true; return; }
  const w = chat().m, again = w.length && w[w.length - 1].u;
  ask('Say something to Claude', again ? w[w.length - 1].t : '', s => { if (!s || !s.trim()) return; if (again) w.pop(); send(s.trim()); }, 400);
}
function halt() { claude.stop(); if (got) finish('(Stopped)'); else { busy = ''; note = 'Stopped. A: ask again'; pay(); keep(); } }
function fresh() { if (busy) return; if (chat().m.length) { chats.unshift({ m: [], c: 0 }); cur = 0; chats.length = Math.min(chats.length, 8); } note = ''; stick = true; keep(); view = 'chat'; }
const money = v => v < 0.005 && v > 0 ? 'under 1 cent' : v < 1 ? Math.round(v * 100) + ' cents' : '$' + v.toFixed(2);
const spots = [];
function button(x, y, w, h, words, on, f) { bottom.round(x, y, w, h, on ? '#d88848' : '#5a5468', 8, on ? '#b86830' : '#454052'); bottom.text(words, x + w / 2, y + h / 2 - 4, '#ffffff', 1, 0); spots.push([x, y, w, h, f]); }
function drawTop() {
  const c = chat(); layout(); const R = ROWS[big], most = Math.max(0, lines.length - R); if (stick) scroll = most; scroll = Math.max(0, Math.min(scroll, most));
  top.clear('#fbf6ec');
  if (!lines.length) { top.text('Claude Chat', 200, 70, '#a05020', 4, 0); top.text('Press A and ask anything.', 200, 110, '#605848', 1, 0); top.text('Your messages go to Anthropic, the company that makes', 200, 150, '#908470', 1, 0); top.text('Claude. Leave out passwords and private details.', 200, 162, '#908470', 1, 0); top.text('It can make mistakes: check what matters.', 200, 174, '#908470', 1, 0); return; }
  for (let i = 0; i < R && scroll + i < lines.length; i++) { const [l, k] = lines[scroll + i], y = 5 + i * STEP[big]; if (k == 1) top.fill(0, y - 2, 400, STEP[big], '#f0dfc4'); if (l) top.text(l, 6, y, k == 1 ? '#803c10' : k == 2 ? '#a08c70' : '#28241c', big ? 2 : 1); }
  if (most) { const h = Math.max(12, 240 * R / lines.length); top.fill(396, 0, 4, 240, '#eadfcb'); top.fill(396, (240 - h) * scroll / most, 4, h, '#c89868'); }
}
function drawBottom() {
  spots.length = 0; bottom.fill(0, 0, 320, 240, '#38334a', '#262232'); const c = chat();
  if (view == 'chat') {
    bottom.text(MODELS[model].name + ', ' + DEPTH[depth][1].toLowerCase() + '    This chat: ' + money(c.c || 0), 160, 14, '#c8c0d8', 1, 0);
    if (busy) { bottom.text(busy + '.'.repeat(1 + (t / 400 | 0) % 3), 160, 56, '#ffffff', 3, 0); button(90, 96, 140, 40, 'Stop (B)', 1, halt); }
    else { const again = c.m.length && c.m[c.m.length - 1].u; if (again) { button(20, 40, 180, 70, 'Try again (A)', 1, () => send()); button(208, 40, 92, 70, 'Change it', 0, write); } else button(20, 40, 280, 70, c.m.length ? 'Answer (A)' : 'Ask something (A)', 1, write); }
    if (!busy) { button(20, 160, 88, 34, 'New', 0, fresh); button(116, 160, 88, 34, 'Chats', 0, () => view = 'list'); button(212, 160, 88, 34, 'Setup', 0, () => view = 'setup'); }
    bottom.text('D-pad or Circle Pad: scroll    X: letters', 160, 214, '#9890a8', 1, 0);
  } else if (view == 'list') {
    bottom.text('Your chats', 160, 10, '#ffffff', 1, 0);
    chats.forEach((x, i) => { const y = 26 + i * 22; bottom.fill(10, y, 262, 20, i == cur ? '#d88848' : '#4c465c'); bottom.text(plain(x.name || '(new)').slice(0, 32), 16, y + 6, '#ffffff', 1); spots.push([10, y, 262, 20, () => { cur = i; note = ''; stick = true; view = 'chat'; keep(); }]);
      bottom.fill(276, y, 34, 20, '#6c4450'); bottom.text('Del', 293, y + 6, '#ffffff', 1, 0); spots.push([276, y, 34, 20, () => { chats.splice(i, 1); if (!chats.length) chats.push({ m: [], c: 0 }); if (cur > i) cur--; cur = Math.min(cur, chats.length - 1); keep(); }]); });
    button(110, 208, 100, 28, 'Back (B)', 0, () => view = 'chat');
  } else {
    bottom.text('Which Claude: ' + MODELS[model].note, 160, 8, '#c8c0d8', 1, 0); MODELS.forEach((x, i) => button(10 + i * 102, 22, 96, 30, x.name, i == model, () => { model = i; keep(); }));
    bottom.text('How long it thinks (longer costs more)', 160, 62, '#c8c0d8', 1, 0); DEPTH.forEach((x, i) => button(10 + i * 102, 76, 96, 30, x[1], i == depth, () => { depth = i; keep(); }));
    const p = MODELS[model].p; bottom.text('$' + p[0] + ' for a million tokens in, $' + p[1] + ' out', 160, 118, '#9890a8', 1, 0); bottom.text('Spent in this app so far: about ' + money(spent), 160, 132, '#ffffff', 1, 0);
    button(10, 152, 146, 30, 'Change the key', 0, () => claude.setKey()); button(164, 152, 146, 30, big ? 'Letters: large' : 'Letters: small', 0, () => { big = big ? 0 : 1; keep(); });
    button(110, 200, 100, 30, 'Back (B)', 0, () => view = 'chat');
  }
}
function frame(dt) {
  t += dt; if (busy) last += dt;
  if (touch.start) for (const [x, y, w, h, f] of spots) if (touch.x >= x && touch.x < x + w && touch.y >= y && touch.y < y + h) { tone(600, 20, 25, 1); f(); break; }
  if (pressed('b')) { if (busy) halt(); else view = 'chat'; }
  if (pressed('a') && !busy && view == 'chat') { const m = chat().m; m.length && m[m.length - 1].u ? send() : write(); }
  if (pressed('x')) { big = big ? 0 : 1; stick = true; keep(); }
  let d = 0; if (repeated('down')) d = 1; if (repeated('up')) d = -1; if (repeated('right') || repeated('r')) d = ROWS[big] - 2; if (repeated('left') || repeated('l')) d = 2 - ROWS[big]; if (Math.abs(pad.y) > 0.3) { frame.acc = (frame.acc || 0) - pad.y * dt / 25; d += Math.trunc(frame.acc); frame.acc -= Math.trunc(frame.acc); }
  if (d) { scroll += d; stick = scroll >= lines.length - ROWS[big]; }
  drawTop(); drawBottom();
}
