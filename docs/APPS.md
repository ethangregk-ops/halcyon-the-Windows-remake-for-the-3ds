# Making apps for the Halcyon Store

A Store app is one JavaScript file. It runs on both screens of a New 3DS (Halcyon 1.6.0 or later). The six apps in [`store/apps`](../store/apps) are good examples to start from.

## A first app
Save this as `hello.js`:

```js
/* halcyon-app
name: Hello
by: Your name
version: 1.0
kind: Fun
needs: 1
about: Says hello, and draws where you touch.
icon:
................
.kkkkkkkkkkkkkk.
.kyyyyyyyyyyyyk.
.kyyyyyyyyyyyyk.
.kyykkyyyykkyyk.
.kyykkyyyykkyyk.
.kyyyyyyyyyyyyk.
.kyyyyyyyyyyyyk.
.kykyyyyyyyykyk.
.kykkyyyyyykkyk.
.kyykkkkkkkkyyk.
.kyyyykkkkyyyyk.
.kyyyyyyyyyyyyk.
.kkkkkkkkkkkkkk.
................
................
*/
bottom.clear('#203040');

function frame(dt) {
  top.clear('#4080c0');
  top.text('Hello, 3DS!', 200, 100, '#ffffff', 4, 0);
  if (touch.on) bottom.disc(touch.x, touch.y, 4, '#ffd040');
  if (pressed('x')) bottom.clear('#203040');
}
```

To try it, put it in `/halcyon/apps` on the SD card and open **Start > Accessories > Apps**. If something is wrong, Halcyon shows the error and its line.

The code outside functions runs once. Then `frame(dt)` runs again and again, up to 60 times a second; `dt` is the time since the last one in milliseconds (100 at most). What you draw stays until you draw over it.

## The top of the file
| Line | |
|---|---|
| `name` | up to 22 letters |
| `by` | you, up to 26 letters |
| `version` | change it with every update |
| `kind` | one word: Game, Tool, Music, Fun... |
| `needs` | `1`; or `2` (Halcyon 1.7.0) for `piano`, `claude` or `plain` |
| `uses` | only if it talks to Claude: `claude` |
| `about` | one line, up to 250 letters |
| `icon` | 16 rows of 16 letters |

Icon letters: `.` see-through, `k` black, `w` white, `e` grey, `r` red, `o` orange, `y` yellow, `g` green, `b` blue, `c` light blue, `p` purple, `n` brown, `t` teal, `h` sand, `u` dark yellow, `v` navy. (`f s d l` are the colours of the user's theme.)

## Drawing
`top` is 400 x 240 and `bottom` is 320 x 240 (`top.w`, `top.h`). Colours are `'#rrggbb'`, `'#rgb'` or `0xrrggbb`.

| | |
|---|---|
| `clear(colour)` | the whole screen |
| `fill(x, y, w, h, colour, colour2)` | a filled box; with `colour2` it fades from one to the other, downwards |
| `box(x, y, w, h, colour)` | its outline |
| `round(x, y, w, h, colour, radius, colour2)` | a filled box with round corners |
| `line(x1, y1, x2, y2, colour)` | |
| `disc(x, y, r, colour)`, `circle(x, y, r, colour)` | filled, outline |
| `dot(x, y, colour)` | one pixel |
| `fade(x, y, w, h, colour, amount)` | lays a colour over what is there, 0 to 32 |
| `text(words, x, y, colour, size, align)` | size 0 to 4 (1 is normal, 3 is double); align -1 left, 0 middle, 1 right |
| `put(sprite, x, y, scale, flip)` | flip: 1 across, 2 upside down, 3 both |

`sprite(rows, colours)` makes a picture from rows of letters, like the icon: `sprite(['.r.', 'rrr'], { r: '#ff8080' })`. It has `w` and `h`. `textWidth(words, size)` measures.

## Buttons and stylus
- `held('a')`, `pressed('a')` (only in the frame it goes down), `repeated('a')` (again and again while held). Names: `a b x y l r up down left right select`.
- `touch.on`, `touch.start`, `touch.end`, `touch.x`, `touch.y`
- `pad.x`, `pad.y`: the Circle Pad, -1 to 1 (up and right are positive)
- START and HOME belong to Halcyon: they open the menu that closes the app.

## Sound
- `tone(hertz, ms, loudness, shape)`: up to 1000 ms; loudness 0 to 100; shape 0 square, 1 soft, 2 flute, 3 noise
- `tune('C4 E4 G4:2 - C5', ms, loudness, shape)`: notes one after another; `:2` lasts two steps, `-` is a rest, `F#4` and `Bb3` work
- `hush()` stops the tune

A real piano (`needs: 2`), 88 keys, up to 40 notes at once:
- `piano.ready()` works out one string and says how far it is, 0 to 1: call it every frame until it gives 1 (a few seconds, the first time)
- `piano.on(key, loud)`, `piano.off(key)`: key 0 is the lowest A, 39 middle C, 87 the highest C; loud is 1 to 127
- `piano.song(text, from)` plays a piece from that many ms on; `piano.at()` says where it is (-1: over); `piano.hush()` stops everything. `tools/mksong.py FILE.mid` makes the text from a MIDI file: use only ones you may share

## The rest
- `save(anything)` keeps one value (up to 64 KB as JSON) for next time; `load()` gives it back, or `{}` the first time
- `ask(title, text, words => ..., longest)` opens the keyboard; `words` is `null` after Cancel; `longest` is up to 400 letters (100 if left out)
- `plain(words)` gives the words as the font can show them, one letter a column, for breaking lines (`needs: 2`)
- `random(n)`: a whole number from 0 to n - 1. `Math`, `Date`, `JSON`, arrays, classes and the rest of modern JavaScript work too
- `exit()` closes the app; `log(words)` shows a line at the bottom of the top screen for a few seconds
- `app.name`, `app.version`, `app.halcyon`

An app has 14 MB of memory, and one frame may take 5 seconds at most before Halcyon stops it. It can't use the internet or see other files.

## Talking to Claude
With `uses: claude` and `needs: 2`, an app has `claude`. The person needs an API key of their own from Anthropic; Halcyon asks for it, asks whether your app may use it, keeps it, and makes the connection. Your app never sees it, and can reach nothing else. They pay for every request, so say what it costs and never ask without a press of a button.

- `claude.send(body, event => ..., beta)` posts `body` to Anthropic's [Messages API](https://platform.claude.com/docs/en/api/messages). Use `stream: true`: the function gets every event of the answer (`message_start`, `content_block_delta`, `message_stop`...). If it fails it gets `{ type: 'error', error: { type, message } }`, where the type can also be `not_allowed` or `connection`. `beta` is for an `anthropic-beta` header.
- `claude.stop()` ends an answer; `claude.hasKey()`; `claude.setKey()` lets the person change the key.

[`claude-chat.js`](../store/apps/claude-chat.js) shows all of it.

## Putting it in the Store
1. Name the file with small letters, digits and `-` (up to 20), such as `my-game.js`.
2. Add it to `store/apps` in a pull request. Leave `store/index.txt` alone: it is made automatically.
3. After it's looked at and merged, it's in the Store within a few minutes.

Only send what you made yourself or may share: no art, music or names from other people's games, and nothing that is meant to upset or trick people.
